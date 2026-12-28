"""Locate large decision errors in a match using an independent fixed-node judge."""

import argparse
from collections import defaultdict
import csv
from pathlib import Path
import statistics

import chess
import chess.engine
import chess.pgn


def review(args):
    groups = defaultdict(list)
    rows = []
    with args.pgn.open() as f, chess.engine.SimpleEngine.popen_uci(str(args.judge.resolve())) as engine:
        engine.configure({'Threads': 1, 'Hash': 32})
        print(engine.id['name'], args.nodes, 'nodes per position', flush=True)
        idx = 0
        while game := chess.pgn.read_game(f):
            idx += 1
            board = game.board()
            skip = max(args.skip,int(game.headers.get('OpeningPly', 0)))
            engine_turn = game.headers['White'].startswith(args.name)
            if engine_turn == game.headers['Black'].startswith(args.name):
                raise ValueError('provide --name matching exactly one player')
            before, best, fen, san, group = None, None, None, None, None
            for m in game.mainline_moves():
                if board.ply() < skip:
                    board.push(m)
                    continue
                if board.is_game_over() or board.halfmove_clock >= 100:
                    break
                info = engine.analyse(board, chess.engine.Limit(nodes=args.nodes), game=idx)
                cp = info['score'].pov(engine_turn).score(mate_score=30000)
                if board.turn == engine_turn:
                    before, best, fen, san = cp, board.san(info['pv'][0]), board.fen(), board.san(m)
                    group = ('opening' if board.ply() < 24 else 'endgame' if len(board.piece_map()) <= 12 else 'middlegame')
                elif before is not None and abs(before) <= 300:
                    # Consecutive root evaluations have noise. If the engine
                    # played the judge's choice, its regret is zero by definition.
                    loss = 0 if san == best else max(0, before-cp)
                    groups[group].append((min(loss, 400), loss >= 100, best == san))
                    rows.append((idx, board.ply(), group, loss, before, cp, san, best, fen))
                    before = None
                board.push(m)
    for group, data in groups.items():
        print(group, len(data), 'mean clipped cp, >=100 cp rate, agreement:',
              *(round(statistics.mean(x), 3) for x in zip(*data)))
    columns = ['game', 'ply', 'phase', 'loss', 'before', 'after', 'played', 'preferred', 'fen']
    rows.sort(key=lambda r: r[3], reverse=True)
    for row in rows[:8]:
        print(*row)
    with args.output.open('w') as f:
        out = csv.writer(f, delimiter='\t')
        out.writerow(columns)
        out.writerows(rows)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('pgn', type=Path)
    p.add_argument('judge', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--nodes', type=int, default=50000)
    p.add_argument('--name', default='Parallax')
    p.add_argument('--skip', type=int, default=8)
    review(p.parse_args())
