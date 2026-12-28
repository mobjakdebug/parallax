"""Score moves in five-piece game positions against all outcome-preserving choices."""

import argparse
from collections import Counter
from contextlib import ExitStack
import csv
from pathlib import Path

import chess
import chess.engine
import chess.syzygy

from score_match import exact


def check(row, tables=None):
    board = chess.Board(row['fen'])
    key = row['id']
    if (not board.is_valid() or board.is_game_over() or chess.popcount(board.occupied) != 5 or
            board.castling_rights or board.ep_square is not None or board.halfmove_clock):
        raise ValueError(f'{key}: expected five pieces just after a capture')
    legal = {m.uci() for m in board.legal_moves}
    moves = row['preserving'].split()
    best = set(moves)
    result = int(row['result'])
    if (result not in (-1, 0, 1) or len(legal) < 2 or not best or len(best) != len(moves) or
            not best <= legal or (result == -1 and best != legal)):
        raise ValueError(f'{key}: invalid answer set')
    rook = all(board.pieces(chess.ROOK, color) for color in chess.COLORS)
    if rook != (row['five'] != '-'):
        raise ValueError(f'{key}: wrong five-piece table coverage')
    for field in ('played', 'control', 'candidate', 'five'):
        if (field != 'five' or rook) and row[field] not in legal:
            raise ValueError(f'{key}: illegal {field} move')
    if tables is not None:
        values = {}
        for move in legal:
            board.push_uci(move)
            values[move] = -exact(board, tables)
            board.pop()
        if (exact(board, tables) != result or max(values.values()) != result or
                {m for m in legal if values[m] == result} != best):
            raise ValueError(f'{key}: disagrees with Syzygy')
    return board, best, rook


def score(rows, tables=None, engine=None, verify=None, nodes=8000):
    ids, diagrams = set(), set()
    moves, errors, rook_errors = Counter(), Counter(), Counter()
    changed = 0
    for row in rows:
        board, best, rook = check(row, tables)
        key = row['id']
        if not key or key in ids or board.board_fen() in diagrams:
            raise ValueError(f'{key}: missing ID or duplicate sample')
        ids.add(key)
        diagrams.add(board.board_fen())
        choices = {name: row[name] for name in ('played', 'control', 'candidate', 'five') if row[name] != '-'}
        changed += choices['control'] != choices['candidate']
        if engine and (verify != 'five' or rook):
            reply = engine.play(board, chess.engine.Limit(nodes=nodes), game=object(), info=chess.engine.INFO_ALL)
            if (reply.move not in board.legal_moves or not 0 <= reply.info['nodes'] <= nodes or
                    (verify and reply.move.uci() != row[verify])):
                raise ValueError(f'{key}: engine replay failed')
            if verify == 'five' and (reply.info['nodes'] or reply.info['tbhits'] != 1):
                raise ValueError(f'{key}: expected a native table hit')
            choices['engine'] = reply.move.uci()
        for name, move in choices.items():
            moves[name] += 1
            errors[name] += move not in best
            rook_errors[name] += rook and move not in best
    if not ids:
        raise ValueError('empty sample')
    print(f'{len(ids)} positions, {changed} changed moves, {moves["five"]} with a rook on each side')
    for name in moves:
        print(f'{name}: {errors[name]}/{moves[name]} moves worsened the outcome; {rook_errors[name]} in rook endings')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('table', type=Path)
    p.add_argument('--syzygy', type=Path, help='check all legal moves with unrounded three- to five-piece tables')
    p.add_argument('--engine', type=Path, help='measure another Parallax build')
    p.add_argument('--verify', choices=('control', 'candidate', 'five'), help='also require identical moves')
    p.add_argument('--nodes', type=int, default=8000)
    args = p.parse_args()
    if args.nodes < 1 or (args.verify and not args.engine):
        p.error('use a positive node count and supply --engine with --verify')
    with ExitStack() as stack:
        tables = stack.enter_context(chess.syzygy.open_tablebase(str(args.syzygy))) if args.syzygy else None
        engine = None
        if args.engine:
            engine = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=90))
            engine.configure({'Threads': 1, 'Hash': 8, 'OwnBook': False})
        with args.table.open() as src:
            score(csv.DictReader(src, delimiter='\t'), tables, engine, args.verify, args.nodes)
