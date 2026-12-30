"""Compare UCI eval with the original little-endian Akimbo file, without the converter."""

import argparse
import csv
from hashlib import sha256
from pathlib import Path
import sys

import chess
import numpy as np

from rating_equivalence import connect

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from score_decisions import positions


def score(board, rows, bias):
    # Region and reflection flag at each king square, from that side's view.
    buckets = ([0, 0, 1, 1, 5, 5, 4, 4] + [2]*4 + [6]*4 + ([3]*4 + [7]*4)*6)
    total = 0
    for side, output in [(board.turn, rows[-2]), (not board.turn, rows[-1])]:
        rotate = 0 if side else 56
        bucket = buckets[board.king(side) ^ rotate]
        flip = rotate ^ (7 if bucket >= 4 else 0)
        features = [768*(bucket % 4) + 384*(p.color != side) + 64*(p.piece_type-1) + (s ^ flip)
                    for s, p in board.piece_map().items()]
        values = rows[features].sum(axis=0, dtype=np.int64) + rows[-3]
        total += int(np.dot(np.clip(values, 0, 255)**2, output))
    # The original reports at scale 400. Parallax uses half that value.
    return int(int((int(total / 255) + bias) * 400 / (255 * 64)) / 2)


def verify(weights, engine, table):
    raw = weights.read_bytes()
    if sha256(raw).hexdigest() != '427ec8722bbadc8799c0b1d6a9bce725d4fe17df0a706bff17bab067466e4139':
        raise ValueError('expected Akimbo 1.0.0 resources/net.bin')
    values = np.frombuffer(raw, dtype='<i2')
    rows = values[:3075*1024].reshape(3075, 1024)
    bias = int(values[3075*1024])
    count = 0
    with table.open() as src, connect([str(engine.resolve())]) as (send, receive):
        inputs = {r['id']: r for r in csv.DictReader(src, delimiter='\t')}
        for key, board, _ in positions(inputs):
            # Avoid endgame overrides and reversible-clock scaling.
            if (board.halfmove_clock > 70 or board.is_insufficient_material() or
                    chess.popcount(board.occupied) <= 4 or min(map(chess.popcount, board.occupied_co)) < 2):
                continue
            expected = score(board, rows, bias)
            for pos in (board, board.mirror()):
                send('position fen ' + pos.fen(), 'eval')
                msg = receive().split()
                assert msg[:4] == ['info', 'string', 'eval', 'neural'] and int(msg[4]) == expected, (key, msg, expected)
                count += 1
    assert count
    print(f'{count} static scores matched the source model at half scale, including color reversals')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('weights', type=Path)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    parser.add_argument('--table', type=Path, default=Path('benchmarks/decisions-north-9000.tsv'))
    args = parser.parse_args()
    verify(args.weights, args.engine, args.table)
