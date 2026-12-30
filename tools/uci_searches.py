"""Check per-move UCI measurements against a fixed-node PGN and optionally rerun the searches."""

import argparse
from collections import defaultdict
from contextlib import ExitStack
import csv
import gzip
from pathlib import Path
import statistics

import chess.engine

from match import configure
from score_match import read_segments, summarize


FIELDS = ['game', 'ply', 'move', 'nodes', 'cpu_ns']


def searches(pgn):
    for game, number, _ in read_segments([pgn], None):
        board = game.board()
        opening = int(game.headers['OpeningPly'])
        for ply, move in enumerate(game.mainline_moves(), 1):
            if ply > opening:
                side = 'White' if board.turn else 'Black'
                count, unit = game.headers[side + 'Limit'].split()
                if unit != 'nodes' or int(count) < 1:
                    raise ValueError(f'game {number}: expected positive node limits')
                yield number, ply, board, move, game.headers[side], int(count)
            board.push(move)


def check(pgn, records, engines=None):
    totals = defaultdict(list)
    for (game, ply, board, move, player, limit), row in zip(searches(pgn), records, strict=True):
        if (list(row) != FIELDS or (row['game'], row['ply'], row['move']) != (str(game), str(ply), move.uci())
                or not (row['nodes'] or '').isdecimal() or not (row['cpu_ns'] or '').isdecimal()):
            raise ValueError(f'game {game}, ply {ply}: invalid or mismatched search record')
        nodes, ns = int(row['nodes']), int(row['cpu_ns'])
        totals[player].append((limit, nodes, ns))
        if engines:
            reply = engines[player].play(board, chess.engine.Limit(nodes=limit), game=game,
                                         info=chess.engine.INFO_BASIC)
            if reply.move != move or reply.info.get('nodes') != nodes:
                raise ValueError(f'game {game}, ply {ply}: {player} returned {reply.move} '
                                 f'and {reply.info.get("nodes")} nodes; expected {move} and {nodes}')
    if not totals:
        raise ValueError('no searches')
    for name, entries in totals.items():
        limits, nodes, times = zip(*entries)
        excess = [n - limit for n, limit in zip(nodes, limits) if n > limit]
        print(f'{name}: {len(entries):,} searches, {sum(nodes):,} reported nodes (max {max(nodes):,}), '
              f'{len(excess):,} over the request by a total of {sum(excess):,} nodes, '
              f'{sum(times)/1e9:.6f} CPU s, median {statistics.median(times)/1e6:.3f} ms')
    if engines:
        print('Reproduced all moves and reported node counts')


def run(args):
    summarize(args.pgn, ply_limit=300)
    with ExitStack() as stack:
        engines = {}
        if args.replay:
            first, _, _ = next(read_segments([args.pgn], None))
            for side, path in zip(('White', 'Black'), args.replay):
                engine = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(path.resolve()), timeout=90))
                configure(engine, {'OwnBook': False} if 'OwnBook' in engine.options else {})
                engines[first.headers[side]] = engine
        with gzip.open(args.records, 'rt') as src:
            check(args.pgn, csv.DictReader(src, delimiter='\t'), engines)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('pgn', type=Path)
    p.add_argument('records', type=Path, help='gzipped search TSV')
    p.add_argument('--replay', type=Path, nargs=2, metavar=('WHITE', 'BLACK'),
                   help='check the exact moves and node counts using the two engines in game-one order')
    run(p.parse_args())
