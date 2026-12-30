"""Compare two process-CPU workers on the puzzles in a decision table."""

import argparse
import csv
from pathlib import Path
import statistics

import chess

from score_decisions import summarize
from worker_match import start_workers


SIDES = ('control', 'candidate')
FIELDS = ['id', 'ms', *[side + suffix for side in SIDES for suffix in ('', '_us', '_nodes', '_depth')]]


def puzzles(path):
    with path.open() as src:
        rows = [row for row in csv.DictReader(src, delimiter='\t') if row['suite'] == 'puzzle']
    if not rows or len({row['id'] for row in rows}) != len(rows):
        raise ValueError('expected puzzles with distinct IDs')
    seen = set()
    for row in rows:
        board = chess.Board(row['position'])
        if (not board.is_valid() or board.is_game_over() or board.halfmove_clock >= 100 or
                board.board_fen() in seen or not board.parse_uci(row['answer'])):
            raise ValueError(f'{row["id"]}: invalid or repeated puzzle')
        seen.add(board.board_fen())
    return rows


def measure(rows, paths, ms, output):
    with start_workers(paths, 'ms', ms) as workers, output.open('x', newline='') as out:
        writer = csv.DictWriter(out, FIELDS, delimiter='\t', lineterminator='\n')
        writer.writeheader()
        for i, row in enumerate(rows):
            result = {'id': row['id'], 'ms': ms}
            for j in (i % 2, 1 - i % 2):
                worker, side = workers[j], SIDES[j]
                print('fen ' + row['position'] + '\n-', file=worker.stdin, flush=True)
                move, cpu, nodes, depth = worker.stdout.readline().split()
                result[side] = move
                result[side + '_us'] = cpu
                result[side + '_nodes'] = nodes
                result[side + '_depth'] = depth
            writer.writerow(result)


def score(rows, path, ms):
    with path.open() as src:
        records = csv.DictReader(src, delimiter='\t')
        if records.fieldnames != FIELDS:
            raise ValueError('unexpected result columns')
        merged = []
        for row, result in zip(rows, records, strict=True):
            if result['id'] != row['id'] or result['ms'] != str(ms) or None in result:
                raise ValueError(f'{row["id"]}: wrong puzzle, budget or extra columns')
            board = chess.Board(row['position'])
            for side in SIDES:
                if not board.parse_uci(result[side]) or any(
                        int(result[side + k]) < 0 for k in ('_us', '_nodes', '_depth')):
                    raise ValueError(f'{row["id"]}: invalid worker result')
            merged.append({**row, **result})
    summarize(merged)
    for side in SIDES:
        cpu = [int(row[side + '_us']) for row in merged]
        nodes = sum(int(row[side + '_nodes']) for row in merged)
        print(f'{side}: {sum(cpu)/1e6:.6f} CPU s, median {statistics.median(cpu)/1000:.4f} ms, '
              f'{nodes:,} nodes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('table', type=Path, help='decision table containing the input puzzles')
    parser.add_argument('results', type=Path, help='timings and moves to score, or new output with --workers')
    parser.add_argument('--ms', type=int, default=4, help='target process CPU milliseconds per puzzle')
    parser.add_argument('--workers', type=Path, nargs=2, metavar=('CONTROL', 'CANDIDATE'))
    args = parser.parse_args()
    if args.ms <= 0:
        parser.error('expected a positive target')
    sample = puzzles(args.table)
    if args.workers:
        measure(sample, args.workers, args.ms, args.results)
    score(sample, args.results, args.ms)
