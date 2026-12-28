"""Independently solve every KPK deadline using Gaviota after pawn moves.

The native solver uses a distance-to-zero table and a small dictionary of
mate curves. This oracle uses neither. It reads fresh distances from Gaviota,
then computes an entire plane of attack or defense positions at a time.
"""

import argparse
from pathlib import Path
import subprocess

import chess
import chess.gaviota
import numpy as np


def coordinates(board):
    pawn = chess.lsb(board.pawns)
    strong = board.color_at(pawn)
    flip = (0 if strong else 56) ^ (7 if pawn & 4 else 0)
    sq = pawn ^ flip
    return ((sq // 8 - 1) * 4 + sq % 8, int(board.turn != strong),
            board.king(strong) ^ flip, board.king(not strong) ^ flip, 100 - board.halfmove_clock)


def fresh_mates(tb):
    fresh = np.zeros((24, 2, 64, 64), dtype=np.uint8)
    board = chess.Board.empty()
    legal = 0
    for i in range(24):
        pawn = 8 + 8 * (i // 4) + i % 4
        for a in range(64):
            for b in range(64):
                if a == pawn or b == pawn or chess.square_distance(a, b) < 2:
                    continue
                board.clear_board()
                board.set_piece_at(pawn, chess.Piece(chess.PAWN, True))
                board.set_piece_at(a, chess.Piece(chess.KING, True))
                board.set_piece_at(b, chess.Piece(chess.KING, False))
                for side in (0, 1):
                    board.turn = not side
                    if board.is_valid():
                        legal += 1
                        distance = tb.probe_dtm(board) * (1 if board.turn else -1)
                        assert 0 <= distance < 100, (board.fen(), distance)
                        fresh[i, side, a, b] = distance
    assert legal == 165676 and np.count_nonzero(fresh) == 111282
    return fresh


def reference(directory):
    squares = np.arange(64)
    a, b = squares[:, None], squares[None, :]
    near = np.maximum(abs(a % 8 - b % 8), abs(a // 8 - b // 8)) <= 1
    move = near & (a != b)
    # Group all legal one-square king steps by origin, for min/max.reduceat.
    kings = np.where(move)[1]
    first = np.cumsum(move.sum(axis=1)) - move.sum(axis=1)
    board = chess.Board.empty()
    unreachable = 250
    with chess.gaviota.open_tablebase(str(directory)) as tb:
        fresh = fresh_mates(tb)

        def promote(x, y, sq):
            board.clear_board()
            board.turn = False
            board.set_piece_at(x, chess.Piece(chess.KING, True))
            board.set_piece_at(y, chess.Piece(chess.KING, False))
            best = unreachable
            for kind in (chess.QUEEN, chess.ROOK):
                board.set_piece_at(sq, chess.Piece(kind, True))
                if board.is_checkmate():
                    return 1
                dtm = tb.probe_dtm(board)
                if dtm < 0:
                    best = min(best, 1 - dtm)
            return best

        push = np.full((24, 64, 64), unreachable, np.uint8)
        for i in range(24):
            pawn = 8 + 8 * (i // 4) + i % 4
            active = (fresh[i, 0] != 0) & (a != pawn + 8) & (b != pawn + 8)
            if pawn >= 48:
                for x, y in zip(*np.where(active)):
                    push[i, x, y] = promote(int(x), int(y), pawn + 8)
            else:
                best = np.where(fresh[i+4, 1], fresh[i+4, 1] + 1, unreachable)
                if pawn < 16:
                    second = np.where(fresh[i+8, 1], fresh[i+8, 1] + 1, unreachable)
                    best = np.minimum(best, second)
                push[i][active] = best[active]

    # In a Gaviota win, the defending king cannot legally take the pawn.
    i = np.arange(24)[:, None, None]
    pawn = 8 + 8 * (i // 4) + i % 4
    attacked = (abs(b % 8 - pawn % 8) == 1) & (b // 8 == pawn // 8 + 1)
    valid = ~near & (pawn != b) & (pawn != a) & ~attacked
    mate = np.zeros_like(fresh)
    result = np.zeros((*fresh.shape, 101), dtype=np.uint8)
    for left in range(1, 101):
        side = (left + 1) % 2
        if side:
            child = np.where(valid, np.where(mate[:, 0], mate[:, 0] + 1, unreachable), 0)
            best = np.maximum.reduceat(child[:, :, kings], first, axis=2)
        else:
            child = np.where(mate[:, 1], mate[:, 1] + 1, unreachable)
            best = np.minimum(np.minimum.reduceat(child[:, kings, :], first, axis=1), push)
        mate[:, side] = np.where((best < unreachable) & (fresh[:, side] != 0), best, 0)
        result[..., left] = mate
        if np.array_equal(mate, fresh):
            # Once unconstrained minimax is met on both turns, no further
            # deadline relaxation can shorten a mate.
            result[..., left:] = mate[..., None]
            break
    assert np.array_equal(mate, fresh)
    return result


def verify(directory, tester):
    expected = reference(directory)
    raw = subprocess.check_output([tester, '--dump-pawn-mates'])
    got = np.frombuffer(raw, dtype=np.uint8).reshape(expected.shape)
    if not np.array_equal(got, expected):
        index = np.unravel_index(np.argmax(got != expected), expected.shape)
        raise AssertionError((index, got[index], expected[index]))
    print(f'KPK: {got.size:,} entries agree with Gaviota and independent clock calculation, '
          f'longest mate {got[..., -1].max()} plies fresh and {got.max()} with a deadline')
    return expected


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('gaviota', type=Path)
    parser.add_argument('--build', type=Path, default=Path('build'))
    args = parser.parse_args()
    verify(args.gaviota, args.build / 'engine_test')
