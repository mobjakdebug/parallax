"""Compare two builds' rating mode with fixed limits and independently replayed PVs."""

import argparse
from contextlib import ExitStack, contextmanager
from pathlib import Path
from queue import Queue
import random
import shlex
import subprocess
from threading import Thread

import chess


FIXTURES = (
    ('startpos', ''),
    ('startpos', 'e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6'),
    ('startpos', 'g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1'),
    ('r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1', ''),
    ('3k4/8/8/6Pp/K7/8/8/8 w - h6 0 2', ''),
    ('K7/1P6/k7/8/8/1N6/8/8 w - - 99 1', ''),
    ('k7/8/1KP5/8/8/8/8/8 w - - 95 90', ''),
    ('7k/8/1Q6/8/4K3/8/8/r7 b - - 82 1', ''),
    ('8/6Q1/8/8/7k/8/8/5K2 w - - 60 1',
     'g7h7 h4g4 h7g7 g4h4 g7h7 h4g4 h7g7'),
    ('8/8/8/8/8/8/8/BNK1k3 w - - 0 1', ''),
    ('r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10', ''),
    ('2r3k1/5p1p/4p1p1/3pP3/1p1P4/3R1P2/1P4PP/6K1 b - - 0 29', ''),
)
RATINGS = (400, 875, 1500, 2175, 2800)
SEEDS = (0, 1, 2147483647)


@contextmanager
def connect(command):
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        inbox = Queue()

        def collect():
            for row in proc.stdout:
                inbox.put(row.strip())
            inbox.put(None)

        def send(*rows):
            print(*rows, sep='\n', file=proc.stdin, flush=True)

        def receive():
            # Cold on-demand two-minor tables can take longer on a loaded
            # build host. All comparisons below use search limits, not time.
            row = inbox.get(timeout=120)
            if row is None or row.startswith(('info string error:', 'info string search failed:')):
                raise RuntimeError((command, row, proc.poll()))
            return row

        thread = Thread(target=collect, daemon=True)
        thread.start()
        try:
            send('setoption name Threads value 1', 'setoption name Hash value 4',
                 'setoption name Explain value true', 'setoption name Ponder value true', 'isready')
            assert receive() == 'readyok'
            yield send, receive
            send('quit')
            assert proc.wait(timeout=5) == 0, command
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)
            thread.join(timeout=5)


def positions(count, include_histories=False, sample_seed=679557):
    rng = random.Random(sample_seed)
    fixtures = list(FIXTURES)
    if include_histories:
        from mate_history import (EP_RESET, MINORS_LONGER, MINORS_RECOVERED, MINORS_RESET,
                                  PAWN_PROMOTION, QUEEN_LONGER, QUEEN_RECOVERED, QUEEN_RESET,
                                  ROOK_LONGER, ROOK_PAWN)
        fixtures.extend((QUEEN_LONGER, QUEEN_RECOVERED, MINORS_LONGER, MINORS_RECOVERED,
                         ROOK_LONGER, ROOK_PAWN, PAWN_PROMOTION, EP_RESET, QUEEN_RESET, MINORS_RESET))
    for n in range(count):
        target = (14, 30, 62, 102)[n % 4] + rng.randrange(8)
        b = chess.Board()
        while len(b.move_stack) < target:
            if b.is_game_over(claim_draw=True):
                b.reset()
            b.push(rng.choice(list(b.legal_moves)))
        fixtures.append(('startpos', ' '.join(m.uci() for m in b.move_stack)))
    for fen, moves in fixtures:
        b = chess.Board() if fen == 'startpos' else chess.Board(fen)
        for m in moves.split():
            b.push_uci(m)
        assert b.is_valid() and not b.is_game_over(), (fen, moves)
        yield 'position ' + (fen if fen == 'startpos' else f'fen {fen}') + (' moves '+moves if moves else ''), b


def play(engine, pos, board, go, elo, seed, multipv, neural, book, perspective, *, full=False, reset=False,
         allowed=None):
    send, receive = engine
    if reset:
        send('ucinewgame')
    opts = {'UCI_LimitStrength': not full, 'UCI_Elo': elo, 'Seed': seed, 'MultiPV': multipv,
            'Neural': neural, 'OwnBook': book, 'Perspective': perspective}
    send(*(f'setoption name {k} value {str(v).lower()}' for k, v in opts.items()), pos, go)
    pv_rows, choices = [], []
    infinite = 'infinite' in go.split()
    analysis = full or infinite or 'mate' in go.split()
    for _ in range(4096):
        row = receive()
        if row.startswith('bestmove '):
            best = row.split()[1:]
            break
        if row.startswith('info string choice '):
            choices.append(row)
        elif row.startswith('info depth '):
            fields, _, pv = row.partition(' pv ')
            fields = fields.split()
            # Wall-clock measurements vary across otherwise identical searches.
            for name in ('nps', 'time'):
                i = fields.index(name)
                del fields[i:i+2]
            assert pv, row
            b = board.copy(stack=False)
            steps = pv.split()
            if allowed is not None:
                assert steps[0] in allowed, (go, row)
            for m in steps:
                b.push_uci(m)
            pv_rows.append((tuple(fields), tuple(steps)))
            if infinite and int(fields[2]) == 4:
                send('stop')
        else:
            raise AssertionError(row)
    else:
        raise AssertionError(f'missing bestmove for {pos}, {go}')

    assert len(best) in (1, 3), best
    playable = set(allowed or [m.uci() for m in board.legal_moves])
    assert best[0] in playable and pv_rows, (pos, go, best, pv_rows)
    if multipv == 1:
        assert pv_rows[-1][1][0] == best[0], (pos, go, best, pv_rows)
    if len(best) == 3:
        assert best[1] == 'ponder' and any(pv[:2] == (best[0], best[2]) for _, pv in pv_rows), best
        board.copy(stack=False).variation_san([chess.Move.from_uci(best[0]), chess.Move.from_uci(best[2])])
    if analysis:
        assert not choices, (pos, go, choices)
    else:
        replies = {}
        for row in choices:
            _, _, _, root, *data = row.split()
            assert len(data) % 2 == 0 and root not in replies and root in playable, row
            entry = dict(zip(data[::2], data[1::2]))
            replies[root] = entry
            if entry['reply'] != '0000':
                b = board.copy(stack=False)
                b.push_uci(root)
                b.push_uci(entry['reply'])
        assert replies.keys() == playable, (pos, go, replies.keys(), playable)
        assert len({entry['scanned'] for entry in replies.values()}) == 1, choices
        for field in ('prior', 'probability'):
            values = [float(entry[field]) for entry in replies.values()]
            assert all(0 <= p <= 1 for p in values) and abs(sum(values) - 1) < len(values)*1e-6, choices
    return pv_rows, choices, best


def check_minor_cache(engine):
    board = chess.Board('8/8/8/8/3p4/8/8/BNK1k3 w - - 0 1')
    end = board.copy()
    end.push_uci('a1d4')
    config = ('position fen '+board.fen(), board, 'go depth 5', 2800, 11, 1, True, False, True)
    before = play(engine, *config, reset=True)
    for full in (True, False):
        play(engine, 'position fen '+end.fen(), end, 'go mate 3 nodes 5600', 2800, 11, 1, True, False, True, full=full)
        after = play(engine, *config)
        assert before == after, ('two-minor solver changed rating transcript', full, before, after)


def run(args, *, sample_seed=679557, seeds=SEEDS, trip_seed=11, start=0, progress=None, skip_minor=False):
    count = changes = moved = 0
    categories = set()

    def compare(a, b, context):
        nonlocal count, changes, moved
        count += 1
        if a == b:
            return
        changes += 1
        moved += a[2][0] != b[2][0]
        if not args.report_only:
            for key, x, y in zip(('PV, score or nodes', 'explanation', 'bestmove'), a, b):
                if x != y:
                    raise AssertionError((context, key, x, y))

    with ExitStack() as stack:
        engines = [stack.enter_context(connect((shlex.split(args.prefix) if i else []) + [str(path.resolve())]))
                   for i, path in enumerate(args.engines)]
        if args.analysis_round_trips and not skip_minor:
            check_minor_cache(engines[1])
        round_trips = 0
        for i, (pos, board) in enumerate(positions(args.random_positions, args.history_positions, sample_seed)):
            if i < start:
                continue
            round_trips += 1
            for j, elo in enumerate(RATINGS):
                picks = []
                for k, seed in enumerate(seeds):
                    cap = ('go depth 5', 'go depth 5', 'go nodes 91', 'go nodes 6400')[(i+j+k//2) % 4]
                    subset = sorted(m.uci() for m in board.legal_moves)[::3] if i % 7 == 5 else None
                    if subset:
                        cap += ' searchmoves ' + ' '.join(subset)
                    config = (pos, board, cap, elo, seed, 1 + 2*(i % 3 == 2), i % 7 != 6,
                              i % 2 == 0, i % 5 != 4)
                    a, b = [play(engine, *config, reset=True, allowed=subset) for engine in engines]
                    compare(a, b, (pos, cap, elo, seed))
                    picks.append(a[2][0])
                    categories.add('scanned' if ' scanned 1 ' in a[1][0] else 'unscanned')
                    if int(a[0][-1][0][2]) >= 4:
                        categories.add('depth >= 4')
                if picks[0] != picks[1]:
                    categories.add('seed changed the move')

            # Repeat an identical rating search on both sides of a full-strength
            # search without ucinewgame or Clear Hash. Both TT and histories
            # must be reset by the strength change itself.
            config = (pos, board, 'go depth 5', 2800, trip_seed, 1, True, False, True)
            returned = []
            for engine in engines:
                before = play(engine, *config, reset=True)
                full = (pos, board, 'go nodes 5600', 2800, trip_seed, 1, True, False, True)
                play(engine, *full, full=True)
                after = play(engine, *config)
                assert before == after, ('mode transition', pos, before, after)
                returned.append(after)
            compare(*returned, (pos, 'rating → full strength → rating'))
            if args.analysis_round_trips:
                # Older controls shared their TT and histories between the
                # rating reply scan and analysis. Test the candidate against
                # its own clean transcript, leaving the control untouched.
                for go, full in (('go mate 3 nodes 5600', True), ('go mate 3 nodes 5600', False),
                                 ('go infinite depth 4', False)):
                    play(engines[1], pos, board, go, 2800, trip_seed, 1, True, False, True, full=full)
                    after = play(engines[1], *config)
                    assert after == returned[1], (pos, go, full, 'analysis changed rating transcript', returned[1], after)
            if progress:
                progress(i, pos, categories)
    if not start:
        assert categories == {'scanned', 'unscanned', 'depth >= 4', 'seed changed the move'}, categories
    print(f'{count} searches: {changes} changed output, {moved} changed best moves; '
          f'{round_trips} strength-mode round trips checked per engine')
    if args.analysis_round_trips:
        print(f'{3*round_trips} mate/infinite and {0 if skip_minor else 2} two-minor round trips checked on candidate')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('engines', nargs=2, type=Path)
    p.add_argument('--random-positions', type=int, default=24)
    p.add_argument('--history-positions', action='store_true', help='include reversible endgames and clock resets')
    p.add_argument('--prefix', default='', help='e.g. qemu command for the second engine')
    p.add_argument('--report-only', action='store_true', help='count differences instead of failing on a different transcript')
    p.add_argument('--analysis-round-trips', action='store_true',
                   help='also check rating isolation across mate and infinite analysis on the second engine')
    run(p.parse_args())
