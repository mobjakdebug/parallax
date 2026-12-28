"""Check that a prior two-minor ending cannot change a seeded promotion decision."""
import argparse
from pathlib import Path

import chess

from rating_equivalence import RATINGS, connect, play


PROMOTION = 'k5B1/3P4/2K5/8/8/8/8/8 w - - 8 5'
CAPS = (127, 1200, 3600, 6400, 9200)
SEED = 940948


def sample(engine):
    # From the same FEN, promoting to a knight can enter a previously
    # prepared KBNK table. ucinewgame clears the search histories and hash,
    # but a table built earlier in the process stays available.
    board = chess.Board(PROMOTION)
    return [play(engine, 'position fen ' + PROMOTION, board, f'go nodes {cap}',
                 elo, SEED+j, 1, True, False, True, reset=True)
            for j, (elo, cap) in enumerate(zip(RATINGS, CAPS, strict=True))]


def compare(exe):
    with connect([str(exe.resolve())]) as engine:
        cold = sample(engine)
        board = chess.Board(PROMOTION)
        board.push_uci('d7d8n')
        assert not board.is_game_over() and board.is_valid()
        play(engine, 'position fen ' + board.fen(), board, 'go nodes 4100',
             1500, 137, 1, True, False, True, reset=True)
        warm = sample(engine)
    return cold, warm


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    args = parser.parse_args()
    before, after = compare(args.engine)
    for elo, a, b in zip(RATINGS, before, after, strict=True):
        assert a == b, ('KBNK affected a promotion search', elo, a[2], b[2])
    print('Rating: all five promotion transcripts unchanged after a KBNK search')
