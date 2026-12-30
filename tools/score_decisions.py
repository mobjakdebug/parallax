"""Rescore a paired decision TSV, replay engines, or check the original Lichess inputs."""

import argparse
from collections import defaultdict
from contextlib import ExitStack
import csv
import io
import math
from pathlib import Path
import statistics
import struct

import chess
import chess.engine


def change(row):
    a, b = row['control'], row['candidate']
    for text in (a, b):
        if not chess.Move.from_uci(text):
            raise ValueError('null move')
    scores = row['control_cp'], row['candidate_cp']
    if row['suite'] == 'puzzle':
        if scores != ('-', '-') or not chess.Move.from_uci(row['answer']):
            raise ValueError('expected an annotated puzzle answer')
        return 100 * (int(b == row['answer']) - int(a == row['answer']))
    if row['suite'] != 'game' or row['answer'] != '-':
        raise ValueError('unknown suite or unexpected answer')
    if a == b:
        if scores != ('-', '-'):
            raise ValueError('unexpected judgment of equal moves')
        return 0
    return max(-300, min(300, int(scores[1]) - int(scores[0])))


def summarize(rows):
    groups = defaultdict(list)
    for row in rows:
        groups[row['suite'], row['phase']].append(row)
        groups[row['suite'], 'total'].append(row)
    for (suite, phase), group in sorted(groups.items()):
        diffs = [change(r) for r in group]
        n = len(group)
        se = statistics.stdev(diffs) / math.sqrt(n) if n > 1 else math.nan
        count = sum(r['control'] != r['candidate'] for r in group)
        print(f'{suite} {phase}: {count}/{n} changed, ', end='')
        if suite == 'puzzle':
            solved = [sum(r[k] == r['answer'] for r in group) for k in ('control', 'candidate')]
            print(f'{solved[0]} → {solved[1]} solved, +{diffs.count(100)} −{diffs.count(-100)}, ', end='')
        else:
            better = sum(d > 0 for d in diffs)
            worse = sum(d < 0 for d in diffs)
            print(f'candidate preferred {better}, control {worse}, tied on {count-better-worse} changes, ', end='')
        units = 'pp' if suite == 'puzzle' else 'cp'
        print(f'{statistics.mean(diffs):+.3f} {units}, paired SE {se:.3f}')


def apply_review(rows, judgments):
    """Replace the scores for every game disagreement, leaving the sample fixed."""
    needed = {row['id']: row for row in rows if row['suite'] == 'game' and row['control'] != row['candidate']}
    for scores in judgments:
        key = scores['id']
        if key not in needed:
            raise ValueError(f'{key}: repeated or unexpected judgment')
        row = needed.pop(key)
        for field in ('control_cp', 'candidate_cp'):
            row[field] = str(int(scores[field]))
    if needed:
        raise ValueError(f'missing {len(needed)} judgments')


def puzzles(path, lookup):
    import zstandard
    with path.open('rb') as raw, zstandard.ZstdDecompressor().stream_reader(raw) as reader:
        for puzzle in csv.DictReader(io.TextIOWrapper(reader)):
            key = puzzle['PuzzleId']
            if key in lookup:
                before, answer, *_ = puzzle['Moves'].split()
                board = chess.Board(puzzle['FEN'])
                board.push_uci(before)
                if lookup[key]['answer'] != answer:
                    raise ValueError(f'{key}: puzzle answer changed')
                board.parse_uci(answer)
                yield key, board.copy(stack=False), board.fen()
                if not lookup:
                    return


def games(path, lookup, *, prefix='f', unannotated=False):
    # One-based records and plies in training/corpus.hpp's native pack format.
    with path.open('rb') as src:
        for index in range(1, max(int(k[1:]) for k in lookup) + 1):
            header = src.read(12)
            if len(header) != 12:
                raise ValueError(f'missing game header at index {index}')
            _, _, _, length, _, annotated = struct.unpack('=4HhH', header)
            key = f'{prefix}{index}'
            if key not in lookup:
                src.seek(length * 6, 1)
                continue
            if unannotated and annotated:
                raise ValueError(f'{key}: expected an unannotated game')
            plies = int(lookup[key]['ply'])
            blob = src.read(length * 6)
            if not 0 < plies <= length or len(blob) != 6 * length:
                raise ValueError(f'{key}: truncated game')
            board = chess.Board()
            for raw, _, _ in struct.iter_unpack('=HhH', blob[:6*plies]):
                flag = raw >> 12
                move = chess.Move(raw & 63, (raw >> 6) & 63, flag - 1 if flag >= 3 else None)
                board.push_uci(move.uci())
            yield key, board, ' '.join(m.uci() for m in board.move_stack)


def positions(lookup):
    for key in list(lookup):
        row = lookup[key]
        text = row['position']
        if row['suite'] == 'puzzle':
            board = chess.Board(text)
        else:
            board = chess.Board()
            for move in text.split():
                if not board.push_uci(move):
                    raise ValueError(f'{key}: null move in history')
        yield key, board, text


def judge_score(engine, board, move, nodes):
    child = board.copy()
    child.push(move)
    if child.is_checkmate():
        return 30000
    if child.is_game_over() or child.is_repetition(3) or child.halfmove_clock >= 100:
        return 0
    result = engine.analyse(child, chess.engine.Limit(nodes=nodes), game=object(), info=chess.engine.INFO_SCORE)
    return -result['score'].relative.score(mate_score=30000)


def replay(rows, args):
    seen = set()
    with ExitStack() as stack:
        engines = {}
        if args.judge:
            judge = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(args.judge.resolve()), timeout=90))
            judge.configure({'Threads': 1, 'Hash': 8})
        for role in ('control', 'candidate'):
            exe = getattr(args, role)
            if exe:
                e = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(exe.resolve()), timeout=90))
                e.configure({'Threads': 1, 'Hash': 8, 'OwnBook': False})
                engines[role] = e
        for suite, path, generate in [('puzzle', args.puzzles, puzzles), ('game', args.games, games)]:
            lookup = {r['id']: r for r in rows if r['suite'] == suite}
            total = len(lookup)
            if not total:
                if path or (suite == 'game' and args.judge):
                    raise ValueError(f'no {suite} records')
                continue
            for key, board, text in (generate(path, lookup) if path else positions(lookup)):
                row = lookup.pop(key)
                if text != row['position'] or (suite == 'game' and board.ply() != int(row['ply'])):
                    raise ValueError(f'{key}: wrong position or move history')
                if (board.board_fen() in seen or not board.is_valid() or board.is_game_over() or
                        board.is_repetition(3) or board.halfmove_clock >= 100):
                    raise ValueError(f'{key}: repeated or invalid position')
                seen.add(board.board_fen())
                if suite == 'puzzle':
                    board.parse_uci(row['answer'])
                for role in ('control', 'candidate'):
                    move = board.parse_uci(row[role])
                    if args.judge and suite == 'game' and row['control'] != row['candidate']:
                        score = judge_score(judge, board, move, args.judge_nodes)
                        if score != int(row[role + '_cp']):
                            raise ValueError(f'{key}: {role} judgment differs: got {score} cp')
                    if role in engines:
                        result = engines[role].play(board, chess.engine.Limit(nodes=args.nodes), game=object(),
                                                    info=chess.engine.INFO_BASIC)
                        if result.move != move or result.info['nodes'] != int(row[role + '_nodes']):
                            raise ValueError(f'{key}: {role} move or node count differs')
            if lookup:
                raise ValueError(f'missing {len(lookup)} {suite} positions')
            print(f'Checked {total} {suite} inputs and both legal moves; engines replayed: {list(engines)}')
            if args.judge and suite == 'game':
                print('All disagreement scores reproduced')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('table', type=Path)
    p.add_argument('--puzzles', type=Path, help='Lichess puzzle CSV in Zstandard format')
    p.add_argument('--games', type=Path, help='Lichess standard games processed by pack')
    p.add_argument('--control', type=Path, help='replay the control with this executable')
    p.add_argument('--candidate', type=Path, help='replay the candidate with this executable')
    p.add_argument('--nodes', type=int, default=9000)
    p.add_argument('--review', type=Path, help='replace disagreement scores from an id/control_cp/candidate_cp TSV')
    p.add_argument('--judge', type=Path, help='recheck game disagreements with the same Stockfish build')
    p.add_argument('--judge-nodes', type=int, default=75000)
    args = p.parse_args()
    if args.judge and args.judge_nodes < 1:
        p.error('judge replay needs a positive node budget')
    with args.table.open() as f:
        rows = list(csv.DictReader(f, delimiter='\t'))
    if not rows or len({(r['suite'], r['id']) for r in rows}) != len(rows):
        p.error('empty table or repeated ID')
    if any(not r['phase'] or r['phase'] == 'total' for r in rows):
        p.error('invalid phase')
    if args.nodes < 1 or any(not 0 <= int(r[k]) <= args.nodes for r in rows for k in ('control_nodes', 'candidate_nodes')):
        p.error('invalid node count')
    if args.review:
        with args.review.open() as f:
            apply_review(rows, csv.DictReader(f, delimiter='\t'))
    replay(rows, args)
    summarize(rows)
