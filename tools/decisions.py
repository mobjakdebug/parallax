"""Measure general play on independently scored positions, including paired errors."""

import argparse
import json
from pathlib import Path
import statistics
import time

import chess
import chess.engine


def run(a):
    positions = []
    with a.positions.open() as stream:
        for idx, line in enumerate(stream):
            row = json.loads(line)
            best = max(row['cp'].values())
            if abs(best) > a.balanced or len(row['cp']) < 2:
                continue
            b = chess.Board()
            for m in row['history'].split():
                b.push_uci(m)
            positions.append((idx, b, best, row['cp']))
    limit = chess.engine.Limit(nodes=a.nodes)
    base = None
    for path in a.engines:
        start = time.monotonic()
        data = []
        with chess.engine.SimpleEngine.popen_uci(str(path.resolve())) as engine:
            engine.configure({'Threads': 1, 'Hash': 8})
            for i, board, best, cp in positions:
                result = engine.play(board, limit, game=i, info=chess.engine.INFO_BASIC)
                loss = best - cp[result.move.uci()]
                data.append((min(loss, 400), loss >= 100, loss == 0, result.info.get('depth', 0)))
        cp, large, exact, depth = map(statistics.mean, zip(*data))
        print(f'{path} n={len(data)} depth={depth:.2f} loss={cp:.2f} cp, >=100cp={100*large:.2f}%, '
              f'best={100*exact:.2f}%, {time.monotonic()-start:.1f}s', flush=True)
        if base is None:
            base = data
        else:
            diff = [x[0]-y[0] for x, y in zip(data, base)]
            print(f'  paired loss change {statistics.mean(diff):+.2f} ± '
                  f'{statistics.stdev(diff)/len(diff)**.5:.2f} cp (SE)', flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('positions', type=Path, help='output of training/judge.py')
    p.add_argument('engines', type=Path, nargs='+')
    p.add_argument('--nodes', type=int, default=12000)
    p.add_argument('--balanced', type=int, default=200, help='maximum absolute root score')
    run(p.parse_args())
