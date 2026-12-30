"""Replay color-reversed openings with two Parallax workers, or export them as SAN."""

import argparse
from contextlib import ExitStack, contextmanager
from pathlib import Path
import subprocess

import chess
import chess.pgn

from score_match import METRICS, adjudication, read_segments, summarize


@contextmanager
def start_workers(paths, unit, cap):
    with ExitStack() as stack:
        workers = [stack.enter_context(subprocess.Popen([exe.resolve(), unit, str(cap)], text=True,
                   stdin=subprocess.PIPE, stdout=subprocess.PIPE)) for exe in paths]
        yield workers
        for worker in workers:
            worker.stdin.close()
            if worker.wait(timeout=15):
                raise RuntimeError('worker failed')


def openings(source):
    """Retain the exact path to each starting position, including repetitions."""
    summarize(source, ply_limit=300)
    for game, index, _ in read_segments([source], None):
        if index % 2:
            board = game.board()
            if board.fen() != chess.STARTING_FEN:
                raise ValueError('the worker requires standard initial positions')
            for move in list(game.mainline_moves())[:int(game.headers['OpeningPly'])]:
                board.push(move)
            if board.is_game_over() or board.ply() >= 300 or board.is_repetition(3) or board.halfmove_clock >= 100:
                raise ValueError(f'game {index}: unplayable opening')
            yield board


def play(workers, names, board, index, limit):
    prefix = ' '.join(m.uci() for m in board.move_stack)
    for worker in workers:
        print('* ' + prefix, file=worker.stdin)
    start = board.ply()
    totals = [[0]*4 for _ in workers]
    last = '-'
    while True:
        color = int(not board.turn)
        worker = workers[color]
        print(last, file=worker.stdin, flush=True)
        response = worker.stdout.readline().strip()
        if response.startswith('end '):
            reason = response[4:]
            break
        if not response or board.ply() >= 300:
            raise RuntimeError(f'game {index}: invalid worker response {response!r}')
        last, cpu, nodes, depth = response.split()
        if not board.push_uci(last):
            raise ValueError('null move')
        for i, amount in enumerate((int(cpu), int(nodes), int(depth), 1)):
            totals[color][i] += amount
    game = chess.pgn.Game.from_board(board)
    game.headers.update(Event='Parallax worker match', Round=str(index), OpeningPly=str(start),
                        PlyLimit='300', Termination=reason, Result=board.result())
    if game.headers['Result'] == '*':
        game.headers['Result'] = '1/2-1/2'
    adjudication(board, game.headers, index)
    for side, name, row in zip(('White', 'Black'), names, totals):
        game.headers[side] = name
        game.headers[side+'Limit'] = limit
        for field, value in zip(METRICS, row):
            game.headers[side+field] = str(value)
    return game


def run(args):
    starts = list(openings(args.source))
    if args.pairs is not None:
        if not 1 <= args.pairs <= len(starts):
            raise ValueError(f'choose 1 to {len(starts)} pairs')
        starts = starts[:args.pairs]
    if args.export:
        if any(not b.ply() for b in starts):
            raise ValueError('a blank SAN line would lose the initial position')
        with args.export.open('x') as out:
            for board in starts:
                print(' '.join(move for move in chess.Board().variation_san(board.move_stack).split()
                               if not move.endswith('.')), file=out)
        return
    unit, cap = ('nodes', args.nodes) if args.nodes else ('ms', args.ms)
    limit = f'{cap} nodes' if args.nodes else f'{cap} ms CPU'
    with start_workers(args.workers, unit, cap) as workers, args.pgn.open('x') as out:
        for i, start in enumerate(starts):
            for j, step in enumerate((1, -1)):
                game = play(workers[::step], args.names[::step], start.copy(), 2*i+j+1, limit)
                print(game, file=out, end='\n\n', flush=True)
    summarize(args.pgn, require_metrics=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='paired PGN with OpeningPly headers')
    parser.add_argument('--pairs', type=int, help='use the first N openings')
    parser.add_argument('--workers', nargs=2, type=Path)
    parser.add_argument('--names', nargs=2, default=('A', 'B'))
    parser.add_argument('--pgn', type=Path, help='new match file')
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--ms', type=int, help='process CPU milliseconds per move')
    mode.add_argument('--nodes', type=int)
    mode.add_argument('--export', type=Path, help='write an opening file for tools/match.py and exit')
    args = parser.parse_args()
    if not args.export and (not args.workers or not args.pgn or (args.nodes or args.ms or 0) < 1):
        parser.error('specify --workers A B, --pgn PATH and a positive limit')
    if args.names[0] == args.names[1]:
        parser.error('choose different engine names')
    run(args)
