"""Stress shared node limits, hash resizes and analysis-to-rating switches via UCI."""
import argparse
from collections import Counter
from pathlib import Path

import chess

from rating_equivalence import RATINGS, connect, play


def openings():
    for row in Path(__file__).with_name('openings.txt').read_text().splitlines():
        if not row.strip() or row.startswith('#'):
            continue
        board = chess.Board()
        for move in row.split():
            board.push_san(move)
        yield 'position startpos moves ' + ' '.join(m.uci() for m in board.move_stack), board


def score(info):
    idx = info.index('score')
    kind, value = info[idx+1], int(info[idx+2])
    if kind == 'cp':
        return value
    assert kind == 'mate' and value, info
    return (31000 - 2*abs(value)) * (1 if value > 0 else -1)


def check(output, count, cap):
    rows, choices, best = output
    assert not choices and rows
    previous = 0
    group = []
    for info, pv in rows:
        depth = int(info[info.index('depth')+1])
        nodes = int(info[info.index('nodes')+1])
        rank = int(info[info.index('multipv')+1])
        assert previous <= nodes and (not cap or nodes <= cap), info
        previous = nodes
        if rank == 1:
            group = []
        assert rank == len(group)+1 and rank <= count, info
        if group:
            assert group[0][:2] == (depth, nodes) and group[-1][2] >= score(info), info
            assert all(line[3][0] != pv[0] for line in group), group
        if 'lowerbound' in info:
            assert count == len(pv) == 1 and 'mate' not in info, info
        group.append((depth, nodes, score(info), pv))
    depth, nodes, value, pv = group[0]
    # On a busy host helpers can consume the entire allowance before the
    # primary worker completes even the first iteration. A depth-zero fallback
    # then has only one line. Every finished iteration must have all ranks.
    assert len(group) == (count if depth else 1), group
    assert not cap or nodes == cap or abs(value) >= 30872, group
    assert best == [pv[0]] + (['ponder', pv[1]] if len(pv) >= 2 else []), (best, group)
    return len(rows)


def test(exe, start, size):
    cases = list(openings())[start:start+size]
    assert len(cases) == size and size > 0 and start >= 0
    totals = Counter()
    with connect([str(exe.resolve())]) as engine:
        send, receive = engine
        for i, (pos, board) in enumerate(cases, start):
            threads = (2, 3, 4, 6)[i % 4]
            cap = 4096*threads + i % 31
            mb = (1, 4, 3, 8, 2, 16)[i % 6]
            send('setoption name Threads value 1', f'setoption name Hash value {mb}')
            params = (pos, board, 'go nodes 2300', RATINGS[i % len(RATINGS)], 7451+i, 1, True, False, True)
            clean = play(engine, *params, reset=True)
            send(f'setoption name Threads value {threads}')
            count = 3 if (i//4) % 2 else 1
            go = f'go nodes {cap}'
            allowed = None
            if i % 3 == 1:
                allowed = [m.uci() for m in board.legal_moves][:6]
                go += ' searchmoves ' + ' '.join(allowed)
                totals['restricted'] += 1
            output = play(engine, pos, board, go, 2400, i, count, True, False, True, full=True, allowed=allowed)
            totals['lines'] += check(output, count, cap)
            totals['capped'] += 1
            totals['multipv'] += int(count > 1)
            if i % 5 == 0:
                # Keep UCI_LimitStrength enabled during an infinite search.
                # play() stops it at depth four and checks legality of every PV.
                output = play(engine, pos, board, 'go infinite', 1500, i, 1, True, False, True)
                totals['lines'] += check(output, 1, None)
                totals['stopped'] += 1
            # No explicit clear. Returning to the human model must discard
            # shared bounds and histories, and reproduce the seeded transcript.
            assert play(engine, *params) == clean, (pos, threads, cap, mb)
            totals['rating'] += 1
            send('isready')
            assert receive() == 'readyok'
    print('Parallel search:', dict(totals))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    parser.add_argument('--start', type=int, default=0)
    parser.add_argument('--count', type=int, default=48)
    args = parser.parse_args()
    test(args.engine, args.start, args.count)
