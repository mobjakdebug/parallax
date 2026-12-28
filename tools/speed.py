"""Alternate native benchmarks, distinguishing CPU time from elapsed time."""

import argparse
from pathlib import Path
import resource
import statistics
import subprocess


def used():
    cost = resource.getrusage(resource.RUSAGE_CHILDREN)
    return cost.ru_utime + cost.ru_stime


def bench(args):
    results = {path: [] for path in args.engines}
    trees = {}
    for i in range(args.runs):
        for name in args.engines[::1 if i%2 == 0 else -1]:
            start = used()
            text = subprocess.check_output([name.resolve(), 'bench', str(args.depth)], text=True)
            cpu = used()-start
            *tree, line = text.strip().splitlines()
            if tree != trees.setdefault(name, tree):
                raise RuntimeError(f'{name}: non-deterministic benchmark')
            nodes, wall = (int(line.split()[k]) for k in (1, -2))
            results[name].append((nodes, wall, round(nodes/cpu)))
    if len(trees) > 1:
        print('Identical moves and node counts:', all(t == trees[args.engines[0]] for t in trees.values()))
    print(f'Depth {args.depth}, medians of {args.runs} runs, one worker')
    for name, data in results.items():
        n, wall, cpu = [statistics.median(col) for col in zip(*data)]
        print(f'{name}: {n:,.0f} nodes, {wall:,.0f} nps elapsed, {cpu:,.0f} nodes per CPU second')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('engines', type=Path, nargs='+')
    parser.add_argument('--depth', type=int, default=12)
    parser.add_argument('--runs', type=int, default=5)
    bench(parser.parse_args())
