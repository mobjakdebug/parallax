"""Cross-check independent move generation, notation, UCI search and endgames."""

import argparse
import itertools
import json
from pathlib import Path
from queue import Empty, Queue
import random
import subprocess
import threading

import chess
import chess.engine
import chess.syzygy

from mate_history import check_draw, check_mate

ROOT = Path(__file__).resolve().parents[1]


def crosscheck(exe, n):
    rng = random.Random(1683)
    with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as engine:
        b = chess.Board()
        for i in range(n):
            fen = b.fen(en_passant="fen")
            print(f"position fen {fen}\nstate", file=engine.stdin, flush=True)
            actual = json.loads(engine.stdout.readline())
            expected = {m.uci(): b.san(m) for m in b.legal_moves}
            if actual["fen"] != fen or actual["check"] != b.is_check() or actual["moves"] != expected:
                raise AssertionError((fen, expected, actual))
            if not expected or b.ply() >= 180:
                b.reset()
            else:
                b.push_uci(rng.choice(list(expected)))
        print("quit", file=engine.stdin, flush=True)
        engine.wait(timeout=5)
    print(n, "positions: legal sets, FEN, check and SAN match python-chess")


def engine_tests(exe):
    with chess.engine.SimpleEngine.popen_uci(str(exe), timeout=10) as e:
        board = chess.Board()
        for ply in range(100):
            if board.is_game_over(claim_draw=True):
                board.reset()
            lines = e.analyse(board, chess.engine.Limit(depth=5), multipv=3)
            scores = [line["score"].relative for line in lines]
            assert scores == sorted(scores, reverse=True), (board, scores)
            assert len(lines) == min(board.legal_moves.count(), 3)
            for line in lines:
                p = board.copy()
                for m in line["pv"]:
                    assert m in p.legal_moves, (board, line)
                    p.push(m)
            board.push(lines[0]["pv"][0])
        e.configure({"Threads": 2})
        with e.analysis(chess.Board()) as analysis:
            for line in analysis:
                if line.get("depth", 0) >= 5:
                    break
            analysis.stop()
            assert analysis.wait().move in chess.Board().legal_moves
        e.ping()
        for nodes in (1, 173, 20000):
            b = chess.Board()
            allowed = [b.parse_uci('a2a3'), b.parse_uci('h2h3')]
            move = e.play(b, chess.engine.Limit(nodes=nodes), root_moves=allowed,
                          info=chess.engine.INFO_ALL)
            assert move.move in allowed
            assert move.info['nodes'] == nodes and move.info['pv'][0] == move.move
        for fen in ('7k/5Q2/6K1/8/8/8/8/8 b - - 0 1', '7k/6Q1/6K1/8/8/8/8/8 b - - 0 1'):
            assert not e.play(chess.Board(fen), chess.engine.Limit(depth=1)).move
        e.configure({'OwnBook': False})
        clock = chess.engine.Limit(white_clock=.4, black_clock=.4, white_inc=.005, black_inc=.005)
        move = e.play(chess.Board(), clock, info=chess.engine.INFO_BASIC)
        assert move.move in chess.Board().legal_moves and move.info.get('time', 0) < .4
        e.ping()
        for rating in (400, 1200, 1900, 2800):
            e.configure({"UCI_LimitStrength": True, "UCI_Elo": rating})
            result = e.play(chess.Board(), chess.engine.Limit(time=.10), info=chess.engine.INFO_ALL)
            assert result.move in chess.Board().legal_moves
            assert result.info['pv'][0] == result.move
    print("UCI: legal PVs, MultiPV, stop/restart, move restrictions, clocks, terminal positions and ratings passed")


def interruption_tests(exe):
    board = chess.Board('8/8/p3k3/P1p1P1pp/4K3/6PP/8/8 b - - 0 36')
    with chess.engine.SimpleEngine.popen_uci(str(exe)) as e:
        e.configure({'Neural': False, 'Hash': 1})
        for nodes in (9, 10, 11):
            result = e.play(board, chess.engine.Limit(nodes=nodes), game=nodes, info=chess.engine.INFO_ALL)
            info = result.info
            assert info['nodes'] == nodes and info['pv'][0] == result.move
            assert info.get('lowerbound', False) == (nodes == 10), info
            if nodes == 10:
                assert result.move == board.parse_uci('c5c4') and info['score'].relative.score() == 33
                assert info['pv'] == [result.move] and not result.ponder
    print('UCI: interrupted full-depth probe, lower bound and exact replacement passed')


def ponder_tests(exe):
    # Use the raw protocol to ensure completed searches withhold bestmove
    # until released and that the input loop remains responsive throughout.
    with subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        lines = Queue()
        def collect():
            for line in proc.stdout:
                lines.put(line.strip())
        def send(command):
            print(command, file=proc.stdin, flush=True)
        reader = threading.Thread(target=collect, daemon=True)
        reader.start()
        try:
            send('setoption name Ponder value true')
            for end in ('ponderhit', 'stop'):
                send('position startpos')
                send('go ponder depth 4')
                while not (line := lines.get(timeout=5)).startswith('info depth 4 '):
                    assert line.startswith('info depth '), line
                send('isready')
                assert lines.get(timeout=5) == 'readyok'
                send(end)
                tag, first, ponder, reply = lines.get(timeout=5).split()
                assert tag == 'bestmove' and ponder == 'ponder'
                board = chess.Board()
                board.push_uci(first)
                board.push_uci(reply)
            # An exact root finishes without searching, but must also wait
            # for ponderhit and supply a legal reply from the proven line.
            board = chess.Board('8/6Q1/8/8/6k1/8/8/5K2 b - - 67 4')
            send(f'position fen {board.fen()}')
            send('go ponder nodes 1')
            info = lines.get(timeout=5)
            assert 'score mate -7 ' in info and 'nodes 0 ' in info and 'tbhits 1 ' in info, info
            pv = info.split(' pv ')[1].split()
            send('isready')
            assert lines.get(timeout=5) == 'readyok'
            try:
                early = lines.get(timeout=.05)
            except Empty:
                pass
            else:
                raise AssertionError(f'premature ponder output: {early}')
            send('ponderhit')
            assert lines.get(timeout=5) == f'bestmove {pv[0]} ponder {pv[1]}'
            for move in pv:
                board.push_uci(move)
            assert board.is_checkmate()
            send('go ponder infinite')
            send('quit')
            proc.wait(timeout=5)
            reader.join(timeout=2)
        finally:
            if proc.poll() is None:
                proc.kill()
    print('UCI ponder, ponderhit, stop, isready and shutdown passed')


def external_tables(exe, directory):
    with chess.engine.SimpleEngine.popen_uci(str(exe)) as e:
        if 'SyzygyPath' not in e.options:
            return
        if 'NativeFive' in e.options:
            e.configure({'NativeFive': False})
        e.configure({'SyzygyPath': str(directory.resolve()), 'NativeFour': False})
        with chess.syzygy.open_tablebase(str(directory)) as tb:
            for fen in ('7k/8/1Q6/8/4K3/8/8/r7 w - - 0 1', '7k/8/1Q6/8/4K3/8/8/r7 b - - 0 1',
                        'k7/4P3/8/8/8/1p6/8/3K4 w - - 0 1', 'K7/8/1p6/8/P7/8/8/5k2 w - - 0 1'):
                b = chess.Board(fen)
                expected = tb.probe_wdl(b)
                lines = e.analyse(b, chess.engine.Limit(depth=2), multipv=b.legal_moves.count())
                assert {l['pv'][0] for l in lines} == set(b.legal_moves)
                assert lines[0]['tbhits'] and not lines[0]['nodes']
                b.push(lines[0]['pv'][0])
                assert expected == -tb.probe_wdl(b)
                b.pop()
                for line in (lines[0],lines[-1]):
                    m = line['pv'][0]
                    restricted = e.play(b,chess.engine.Limit(nodes=10),root_moves=[m])
                    assert restricted.move == m
            b = chess.Board('7k/8/1Q6/8/4K3/8/8/r7 w - - 99 1')
            assert e.analyse(b,chess.engine.Limit(depth=3))['score'].relative.score() == 0
        # Cross into the largest available family on a capture. At depth one
        # this is a quiescence leaf; at depth two it is an ordinary child.
        pawn = '4P3' if (directory / 'KRPvKR.rtbw').exists() else '8'
        transition = chess.Board(f'7k/8/1r6/1Q6/4K3/{pawn}/8/r7 w - - 0 1')
        capture = transition.parse_uci('b5b6')
        for depth in (1, 2):
            line = e.analyse(transition, chess.engine.Limit(depth=depth), root_moves=[capture])
            assert line['nodes'] == depth and line['tbhits'] == depth, line
            assert line['score'].relative.score() == 25999 and line['pv'] == [capture], line
        for cap, options in ((chess.engine.Limit(nodes=1, mate=2), {}),
                             (chess.engine.Limit(nodes=1), {'UCI_LimitStrength': True})):
            info = e.analyse(transition, cap, root_moves=[capture], options=options)
            assert not info['tbhits'], info
        e.configure({'SyzygyPath':'<empty>'})
        assert not e.analyse(b,chess.engine.Limit(depth=3))['tbhits']
        info = e.analyse(transition, chess.engine.Limit(nodes=1), root_moves=[capture])
        assert not info['tbhits'], info
        e.configure({'NativeFour': True})
        # The same root has a clock-dependent native mate and a distinct
        # Fathom DTZ score. The lightweight build has no opposing-major table.
        queen = chess.Board('7k/8/1Q6/8/4K3/8/8/r7 b - - 82 1')
        limit = chess.engine.Limit(nodes=1)
        native = e.analyse(queen, limit)
        embedded = native['nodes'] == 0
        e.configure({'SyzygyPath': str(directory.resolve())})
        info = e.analyse(queen, limit)
        if embedded:
            assert native['tbhits'] == info['tbhits'] == 1 and not info['nodes'], info
            assert native['score'] == info['score'] and native['pv'] == info['pv'], (native, info)
            assert info['pv'][0].uci() == 'a1h1', info
            check_mate(queen, info, -28)
            # The capture removes the last castling right. This forces an
            # interior probe even when the external five-piece family exists.
            b = chess.Board('r3k3/7r/Q7/8/4K3/8/8/8 w q - 0 1')
            m = b.parse_uci('a6a8')
            for mate in (None, 20):
                capture_info = e.analyse(b, chess.engine.Limit(nodes=1, mate=mate), root_moves=[m])
                assert capture_info['tbhits'] == capture_info['nodes'] == 1, capture_info
                assert capture_info['pv'][0] == m, capture_info
                check_mate(b, capture_info, 39)
        for native_four in ((False,) if embedded else (True, False)):
            info = e.analyse(queen, limit, options={'NativeFour': native_four})
            assert info['tbhits'] == 1 and not info['nodes'], info
            assert info['score'].relative.score() == -25982 and len(info['pv']) == 1, info
        for opt in ({'UCI_LimitStrength': True}, {'NativeFour': False}):
            info = e.analyse(queen, chess.engine.Limit(nodes=1, mate=15), options=opt)
            assert not info['tbhits'] and info['nodes'] == 1, info
    print('Syzygy: WDL, DTZ, MultiPV, restrictions, capture transitions, mode exclusions and disabling passed')


def three_roots(exe, directory, count, mates=None, *, start=0, progress=None):
    """The defender may take an unprotected piece. Check every root move."""
    rng = random.Random(941654)
    positions = moves = 0
    with chess.engine.SimpleEngine.popen_uci(str(exe)) as engine, \
            chess.syzygy.open_tablebase(str(directory)) as tb:
        while positions < start + count:
            kind = (chess.PAWN, chess.ROOK, chess.QUEEN)[positions % 3]
            board = chess.Board.empty()
            for sq, piece, side in zip(rng.sample(range(64), 3), (kind, chess.KING, chess.KING),
                                       (True, True, False)):
                board.set_piece_at(sq, chess.Piece(piece, side))
            board.turn = rng.choice(chess.COLORS)
            if rng.getrandbits(1):
                board = board.mirror()
            if not board.is_valid() or not any(board.legal_moves):
                continue
            board.halfmove_clock = rng.choice([0, 0, rng.randrange(100), 81, 95, 98, 99])
            if positions < start:
                positions += 1
                continue
            legal = set(board.legal_moves)
            lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=len(legal))
            assert lines[0]['tbhits'] and not lines[0]['nodes'], (board.fen(), lines[0])
            assert len(lines) == len(legal) and {v['pv'][0] for v in lines} == legal
            previous = 32000
            for line in lines:
                move = line['pv'][0]
                score = line['score'].relative
                actual = score.score(mate_score=31000)
                b = board.copy()
                b.push(move)
                dtz = tb.probe_dtz(b)
                expected = 0
                if b.is_checkmate():
                    expected = 30999
                elif dtz and b.halfmove_clock + abs(dtz) <= 100:
                    sign = -1 if dtz > 0 else 1
                    if not b.pawns:
                        distance = 1 + abs(dtz)
                    elif mates is not None:
                        from pawnmate import coordinates
                        distance = 1 + int(mates[coordinates(b)])
                        assert distance > 1, (b.fen(), dtz)
                    else:
                        # Syzygy verifies the outcome and push deadline. The
                        # independent Gaviota oracle also checks optimality.
                        distance = len(line['pv'])
                    assert score.mate() == sign*((distance+1)//2), (board.fen(), line)
                    assert len(line['pv']) == distance, (board.fen(), line)
                    expected = sign * (31000 - distance)
                    actual = sign * (31000 - len(line['pv']))
                if score.is_mate():
                    for m in line['pv'][1:]:
                        assert b.halfmove_clock < 100 and m in b.legal_moves, (b.fen(), m)
                        b.push(m)
                    assert b.is_checkmate(), (board.fen(), line)
                assert previous >= actual == expected, (board.fen(), move, actual, expected)
                previous = actual
                moves += 1
            if progress:
                progress(positions, board, len(lines))
            positions += 1
    print(f'Native three-piece endings: {positions-start} roots, all {moves} legal moves match unrounded Syzygy')


def five_roots(exe, directory, count):
    """Probe all moves in both three-vs-zero and two-vs-one material families."""
    rng = random.Random(589123)
    pieces = range(chess.PAWN, chess.QUEEN + 1)
    classes = [(*trio, True) for trio in itertools.combinations_with_replacement(pieces, 3)]
    classes += [(a, b, c, False) for a, b in itertools.combinations_with_replacement(pieces, 2) for c in pieces]
    positions = moves = 0
    with chess.engine.SimpleEngine.popen_uci(str(exe)) as engine, \
            chess.syzygy.open_tablebase(str(directory)) as tb:
        if 'SyzygyPath' not in engine.options:
            raise ValueError('--five-roots requires a SYZYGY=1 build')
        if 'NativeFive' in engine.options:
            engine.configure({'NativeFive': False})
        engine.configure({'SyzygyPath': str(directory.resolve())})
        while positions < count:
            a, b, c, same = classes[positions % len(classes)]
            board = chess.Board.empty()
            for sq, kind, side in zip(rng.sample(range(64), 5), (a, b, c, chess.KING, chess.KING),
                                      (True, True, same, True, False)):
                board.set_piece_at(sq, chess.Piece(kind, side))
            board.turn = rng.choice(chess.COLORS)
            if rng.getrandbits(1):
                board = board.mirror()
            if not board.is_valid() or not any(board.legal_moves):
                continue
            board.halfmove_clock = rng.choice([0, 0, 0, rng.randrange(100), 81, 95, 98, 99])
            options = set(board.legal_moves)
            lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=len(options))
            assert lines[0]['tbhits'] and not lines[0]['nodes'], (board.fen(), lines[0])
            assert len(lines) == len(options) and {line['pv'][0] for line in lines} == options
            previous = 32000
            for line in lines:
                move = line['pv'][0]
                actual = line['score'].relative.score(mate_score=31000)
                board.push(move)
                if board.is_checkmate():
                    expected = 30999
                else:
                    dtz = tb.probe_dtz(board)
                    expected = 0
                    if dtz and board.halfmove_clock + abs(dtz) <= 100:
                        distance = 1 + (abs(dtz) if board.halfmove_clock else 0)
                        expected = (26000 - distance) * (-1 if dtz > 0 else 1)
                board.pop()
                assert previous >= actual == expected, (board.fen(), move, actual, expected)
                previous = actual
                moves += 1
            positions += 1
    print(f'External five-piece endings: {min(positions, len(classes))} classes, {positions} roots, '
          f'all {moves} legal moves match unrounded Syzygy')


def native_roots(exe, directory, count, pawns_only=False, *, start=0, progress=None):
    """Check every outcome with unrounded DTZ and replay all native mate lines."""
    rng = random.Random(173671 if pawns_only else 6199145)
    classes = [(x, y, pair) for pair in (False, True) for x in range(1, 6) for y in range(x, 6)
               if not pawns_only or (pair and x == chess.PAWN)]
    positions = moves = 0
    with chess.engine.SimpleEngine.popen_uci(str(exe)) as engine, \
            chess.syzygy.open_tablebase(str(directory)) as tb:
        # Leave the engine's external tablebase path unset. Only the independent
        # Python oracle should be reading the unrounded four-piece tables.
        while positions < start + count:
            x, y, pair = classes[positions % len(classes)]
            a, b, k, w = rng.sample(range(64), 4)
            if (x == chess.PAWN and not 8 <= a < 56) or (y == chess.PAWN and not 8 <= b < 56):
                continue
            board = chess.Board.empty()
            board.set_piece_at(a, chess.Piece(x, chess.WHITE))
            board.set_piece_at(b, chess.Piece(y, chess.WHITE if pair else chess.BLACK))
            board.set_piece_at(k, chess.Piece(chess.KING, chess.WHITE))
            board.set_piece_at(w, chess.Piece(chess.KING, chess.BLACK))
            board.turn = rng.choice(chess.COLORS)
            if (positions // len(classes) + positions) % 2:
                board = board.mirror()
            if not board.is_valid() or not any(board.legal_moves):
                continue
            board.halfmove_clock = rng.choice([0, 0, 95, 97, 98, 99] if pawns_only else
                                               [0, 0, 0, rng.randrange(100), 81, 95, 98, 99])
            if positions < start:
                positions += 1
                continue
            legal = set(board.legal_moves)
            lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=len(legal))
            assert len(lines) == len(legal) and {line['pv'][0] for line in lines} == legal, board.fen()
            previous = 32000
            for line in lines:
                assert line['tbhits'] == 1 and not line['nodes'], (board.fen(), line)
                m = line['pv'][0]
                board.push(m)
                outcome = 0
                if board.is_checkmate():
                    outcome = 1
                else:
                    dtz = tb.probe_dtz(board)
                    if dtz and board.halfmove_clock + abs(dtz) <= 100:
                        outcome = -1 if dtz > 0 else 1
                board.pop()
                if outcome:
                    distance = len(line['pv'])
                    check_mate(board, line, outcome*distance)
                    rank = outcome * (31000-distance)
                else:
                    check_draw(line)
                    rank = 0
                assert previous >= rank, (board.fen(), line, previous)
                previous = rank
                moves += 1
            if progress:
                progress(positions, board, len(lines))
            positions += 1
    print(f'Native endings: {len(classes)} material classes, {positions-start} positions, {moves} outcomes '
          'match unrounded Syzygy; decisive PVs reach mate in the reported distance')


def endgames(directory, tester):
    data = iter(subprocess.check_output([tester, "--dump-kpk"]))
    legal = wins = 0
    b = chess.Board.empty()
    with chess.syzygy.open_tablebase(str(directory)) as tb:
        for pawn in range(8, 56):
            if chess.square_file(pawn) >= 4:
                continue
            for strong in range(64):
                for weak in range(64):
                    b.clear_board()
                    b.set_piece_at(pawn, chess.Piece(chess.PAWN, chess.WHITE))
                    b.set_piece_at(strong, chess.Piece(chess.KING, chess.WHITE))
                    b.set_piece_at(weak, chess.Piece(chess.KING, chess.BLACK))
                    for color in (chess.WHITE, chess.BLACK):
                        value = next(data)
                        b.turn = color
                        if not b.pawns or not b.is_valid():
                            assert not value, (b.fen(), value)
                            continue
                        expected = abs(tb.probe_dtz(b))
                        assert value == expected, (b.fen(), value, expected)
                        legal += 1
                        wins += value > 0
    assert not list(data)
    print(f"KPK: {legal} legal states, {wins} wins, all distances match Syzygy")
    data = iter(subprocess.check_output([tester, '--dump-mates']))
    with chess.syzygy.open_tablebase(str(directory)) as tb:
        for piece in (chess.QUEEN, chess.ROOK):
            legal = wins = 0
            for sq in (8*r+f for r in range(4) for f in range(r+1)):
                for strong in range(64):
                    for weak in range(64):
                        b.clear_board()
                        b.set_piece_at(sq, chess.Piece(piece, chess.WHITE))
                        b.set_piece_at(strong, chess.Piece(chess.KING, chess.WHITE))
                        b.set_piece_at(weak, chess.Piece(chess.KING, chess.BLACK))
                        for color in (chess.WHITE, chess.BLACK):
                            value = next(data)-1
                            b.turn = color
                            if len(b.piece_map()) < 3 or not b.is_valid():
                                assert value == -1, (b.fen(), value)
                                continue
                            dtz = abs(tb.probe_dtz(b))
                            expected = 0 if b.is_checkmate() else dtz or -1
                            assert value == expected, (b.fen(), value, expected)
                            legal += 1
                            wins += value >= 0
            print(f'K{chess.piece_symbol(piece).upper()}K: {legal} legal states, {wins} wins, all distances match Syzygy')
    assert not list(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, default=ROOT / "parallax")
    parser.add_argument('--build', type=Path, default=ROOT / 'build',
                        help='build directory containing the matching engine_test for table exports')
    parser.add_argument("--count", type=int, default=5000)
    parser.add_argument("--syzygy", type=Path, help="directory of WDL and unrounded DTZ tables")
    parser.add_argument('--gaviota', type=Path, help='check all KPK mate distances and clocks (requires NumPy)')
    parser.add_argument('--three-roots', type=int, default=0, help='test three-piece probes at one node')
    parser.add_argument('--pawn-roots', type=int, default=0, help='additional native root probes, requires four-piece tables')
    parser.add_argument('--four-roots', type=int, default=0, help='test all native four-piece classes, requires FOUR=1 and unrounded tables')
    parser.add_argument('--five-roots', type=int, default=0, help='test external five-piece probes, requires SYZYGY=1')
    args = parser.parse_args()
    counts = args.three_roots, args.pawn_roots, args.four_roots, args.five_roots
    if min(counts) < 0 or (any(counts) and not args.syzygy):
        parser.error('endgame root tests need nonnegative counts and --syzygy')
    crosscheck(args.engine.resolve(), args.count)
    engine_tests(args.engine.resolve())
    interruption_tests(args.engine.resolve())
    ponder_tests(args.engine.resolve())
    mates = None
    if args.gaviota:
        from pawnmate import verify
        mates = verify(args.gaviota, args.build.resolve() / 'engine_test')
    if args.syzygy:
        endgames(args.syzygy, args.build.resolve() / 'engine_test')
        if args.three_roots:
            three_roots(args.engine.resolve(), args.syzygy, args.three_roots, mates)
        if args.pawn_roots:
            native_roots(args.engine.resolve(), args.syzygy, args.pawn_roots, True)
        if args.four_roots:
            native_roots(args.engine.resolve(), args.syzygy, args.four_roots)
        external_tables(args.engine.resolve(), args.syzygy)
        if args.five_roots:
            five_roots(args.engine.resolve(), args.syzygy, args.five_roots)
