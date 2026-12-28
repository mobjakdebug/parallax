"""Compare Parallax builds on local STS v5 and best/avoid-move EPD files."""

import argparse
from contextlib import ExitStack
import csv
import hashlib
import math
from pathlib import Path
import statistics

import chess
import chess.engine


def points(board, ops):
    if 'c8' in ops or 'c9' in ops:
        # STS v5 gives partial credit. Three positions give every listed
        # move one point; omit these rather than rescaling them to 100.
        if not ops.get('bm') or ops.get('am') or not all(isinstance(ops.get(k), str) for k in ('c8', 'c9')):
            raise ValueError('expected STS v5 bm, c8 and c9 fields')
        moves = [board.parse_uci(s) for s in ops['c9'].split()]
        scores = list(map(int, ops['c8'].split()))
        values = dict(zip(moves, scores, strict=True))
        if not values or len(values) != len(moves) or any(not m for m in moves):
            raise ValueError('invalid STS move list')
        if set(scores) == {1}:
            return {}
        if max(scores) != 100 or min(scores) < 0 or values.get(ops['bm'][0]) != 100:
            raise ValueError('expected STS v5 scores')
        return values
    if bool(ops.get('bm')) == bool(ops.get('am')):
        raise ValueError('expected either bm or am')
    if any(not board.is_legal(m) for m in (ops.get('bm') or ops['am'])):
        raise ValueError('illegal answer')
    if ops.get('bm'):
        return {m: 100 for m in ops['bm']}
    return {m: 100 for m in board.legal_moves if m not in ops['am']}


def positions(path, seen, excluded=()):
    for number, row in enumerate(path.read_text().splitlines(), 1):
        if not row.strip() or row.lstrip().startswith('#'):
            continue
        board, ops = chess.Board.from_epd(row)
        if not board.is_valid() or board.is_game_over():
            raise ValueError(f'{path}:{number}: invalid or terminal position')
        scores = points(board, ops)
        key = board.board_fen()
        if not scores or key in seen:
            continue
        seen.add(key)
        if number not in excluded:
            yield number, board, scores


def exclusions(path):
    by_hash = {}
    for row in path.read_text().splitlines():
        if not row.strip() or row.lstrip().startswith('#'):
            continue
        digest, *numbers = row.split()
        omitted = set(map(int, numbers))
        if (digest in by_hash or not omitted or len(bytes.fromhex(digest)) != 32 or
                len(omitted) != len(numbers) or min(omitted) < 1):
            raise ValueError(f'invalid exclusions: {row}')
        by_hash[digest] = omitted
    return by_hash


def search(engine, board, limit):
    result = engine.play(board, limit, game=object(), info=chess.engine.INFO_ALL)
    info = result.info
    if not info.get('pv') or info['pv'][0] != result.move or not 0 <= info['nodes'] <= limit.nodes:
        raise RuntimeError(f'invalid engine result: {board.fen()} {result}')
    end = board.copy()
    for move in info['pv']:
        if not end.is_legal(move):
            raise RuntimeError(f'illegal variation: {board.fen()} {info["pv"]}')
        end.push(move)
    return result.move, info['nodes']


def compare(args):
    seen = set()
    skip = exclusions(args.exclude) if args.exclude else None
    with ExitStack() as stack:
        engines = []
        for path in args.engines:
            engine = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(path.resolve()), timeout=90))
            engine.configure({'Threads': 1, 'Hash': 8, 'OwnBook': False})
            engines.append(engine)
        if args.output:
            writer = csv.writer(stack.enter_context(args.output.open('x', newline='')), delimiter='\t', lineterminator='\n')
            writer.writerow(['suite', 'row', 'control', 'candidate', 'control_points', 'candidate_points',
                             'control_nodes', 'candidate_nodes'])
        for path in args.suites:
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            print(path, digest, flush=True)
            if skip is not None and digest not in skip:
                raise ValueError(f'no exclusions for this version of {path}')
            totals = [0, 0]
            best = [0, 0]
            gains = []
            for number, board, values in positions(path, seen, skip[digest] if skip is not None else ()):
                order = (0, 1) if len(gains) % 2 == 0 else (1, 0)
                limit = chess.engine.Limit(nodes=args.nodes)
                pair = {i: search(engines[i], board, limit) for i in order}
                scores = [values.get(pair[i][0], 0) for i in range(2)]
                gains.append(scores[1] - scores[0])
                for i, score in enumerate(scores):
                    totals[i] += score
                    best[i] += score == 100
                if args.output:
                    writer.writerow([path.name, number, pair[0][0], pair[1][0], *scores, pair[0][1], pair[1][1]])
            if not gains:
                raise ValueError(f'no eligible positions: {path}')
            print(f'{len(gains)} positions: points {totals}, full credit {best}')
            if len(gains) > 1:
                se = statistics.stdev(gains) / math.sqrt(len(gains))
                print(f'Paired change: {statistics.mean(gains):+.3f} points per position, SE {se:.3f}', flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('engines', nargs=2, type=Path, help='control followed by candidate')
    p.add_argument('--suites', nargs='+', required=True, type=Path, help='first occurrence of each diagram wins')
    p.add_argument('--nodes', type=int, default=12000)
    p.add_argument('--exclude', type=Path, help='file of suite SHA-256 digests and one-based row numbers to omit')
    p.add_argument('--output', type=Path, help='write a new TSV with moves, points and nodes')
    options = p.parse_args()
    if options.nodes < 1:
        p.error('nodes must be positive')
    compare(options)
