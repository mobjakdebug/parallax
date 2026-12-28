"""Check exact mates with reversible history against an independent bounded minimax.

Gaviota bounds the earliest possible mate, and Syzygy can rule out a win
when the clock is tight. Neither reference handles past repetitions:
enumerate those branches using python-chess legal moves and branch counts.
"""
import argparse
from collections import Counter
from pathlib import Path

import chess
import chess.engine
import chess.gaviota
import chess.syzygy

from mate_history import PAWN_PROMOTION, ROOK_LONGER, ROOK_PAWN, history, table_line
from queen_pawn import DEFENSES, certify


# FEN, prior reversible plies, signed optimal mate lengths with and without
# the history. The halfmove count is identical for the two variants.
CASES = (
    ('8/8/1r6/8/8/4Q2k/2K5/8 b - - 85 1',
     'h3h4 e3e4 h4h3 e4e3 h3h4 e3e4 h4h3', 19, 17),
    ('4K3/8/1r6/8/5Q2/8/8/7k b - - 0 1',
     'b6h6 e8f8 h6b6 f8e8 b6h6 f4f1 h1h2 f1e2', -24, -22),
    ('8/K7/8/3k4/8/Q7/3r4/8 w - - 60 1',
     'a3a5 d5e6 a5a3 e6d5 a3a5 d5e6 a5a3 e6f5', 25, 21),
    ('8/8/6Q1/8/8/8/2r2K1k/8 w - - 85 1',
     'f2e3 c2c1 e3f2 c1c2 f2e3 c2c1', 0, 7),
    ('2K4r/8/2k5/8/8/8/8/6Q1 w - - 75 1',
     'g1g8 h8h5 g8g1 h5h8 g1g8 h8h5 g8g1', 0, 3),
    ('6k1/4B3/3N2K1/8/8/8/8/8 b - - 75 1',
     'g8h8 e7g5 h8g8 g5e7 g8h8 g6g5 h8g7', 13, 11),
    ('3N4/8/8/8/8/8/5K1k/5B2 b - - 0 1',
     'h2h1 d8b7 h1h2 b7d8 h2h1 f1c4', -14, -10),
    (*ROOK_LONGER, 21, 19),
    ('8/k7/2B5/8/1B3K2/8/8/8 b - - 21 1',
     'a7b8 f4g3 b8a7 g3f4 a7b8 f4g3 b8a7 c6g2 a7a6', 27, 25),
    (*PAWN_PROMOTION, 5, 3),
    (*ROOK_PAWN, 33, 25),
    ('6R1/K5p1/8/8/8/8/4k3/8 b - - 27 1',
     'e2f2 a7a6 f2f3 g8c8 f3g3 c8c2 g3f3 c2c8 f3g3 c8c2 g3f3', 43, 41),
)


def identity(board):
    assert not board.castling_rights
    return (board.occupied_co[chess.WHITE], board.kings, board.knights,
            board.bishops, board.rooks, board.queens, board.pawns,
            board.ep_square if board.has_legal_en_passant() else None, board.turn)


class Reference:
    def __init__(self, dtm, dtz):
        self.dtm, self.dtz = dtm, dtz
        self.counts = Counter()
        self.distances = {}

    def within(self, board, winner, limit, seen):
        self.counts['nodes'] += 1
        if limit < 0:
            return False
        if board.is_checkmate():
            return board.turn != winner
        key = identity(board)
        if not limit or board.halfmove_clock >= 100 or seen[key] >= 2 or board.is_insufficient_material():
            return False
        if key not in self.distances:
            self.distances[key] = self.dtm.probe_dtm(board)
        plies = self.distances[key]
        choose = board.turn == winner
        if not plies or (plies > 0) != choose or abs(plies) > limit:
            return False
        if abs(plies) + board.halfmove_clock <= 100:
            # A fastest Gaviota strategy strictly reduces fresh DTM. Any
            # claim on that strategy must already be a second occurrence
            # on this particular branch and have a shorter fresh mate.
            if all(n < 2 or not (0 < abs(self.distances[old]) < abs(plies)) or
                   (self.distances[old] > 0) != (old[-1] == winner) for old, n in seen.items()):
                return True
        else:
            zero = self.dtz.probe_dtz(board)
            if not zero or abs(zero) + board.halfmove_clock > 100:
                return False
        seen[key] += 1
        try:
            for move in board.legal_moves:
                board.push(move)
                try:
                    success = self.within(board, winner, limit-1, seen if board.halfmove_clock else Counter())
                finally:
                    board.pop()
                if success == choose:
                    return choose
            return not choose
        finally:
            seen[key] -= 1
            if not seen[key]:
                del seen[key]

    def prove(self, board, signed):
        previous = board.root()
        seen = Counter()
        for move in board.move_stack:
            key = identity(previous)
            seen[key] += 1
            if seen[key] == 2 and key not in self.distances:
                self.distances[key] = self.dtm.probe_dtm(previous)
            assert not previous.is_zeroing(move)
            previous.push(move)
        assert previous.fen() == board.fen()
        if signed:
            winner = board.turn if signed > 0 else not board.turn
            # Both the upper bound and the failure two plies earlier matter.
            assert self.within(board, winner, abs(signed), seen), (board.fen(), signed)
            assert not self.within(board, winner, abs(signed)-2, seen), (board.fen(), signed)
        else:
            # The first zeroing move erases all earlier boards. Fresh mates
            # in the covered material always fit in the next 100 plies.
            for winner in chess.COLORS:
                assert not self.within(board, winner, 200-board.halfmove_clock, seen), board.fen()


def main(args):
    with chess.gaviota.open_tablebase(args.gaviota,libgtb=args.libgtb) as dtm, \
            chess.syzygy.open_tablebase(args.syzygy) as dtz, \
            chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=30) as engine:
        proof = Reference(dtm, dtz)
        for fen, moves, actual, reset in CASES:
            board = history(fen, moves)
            for position, distance in ((board.copy(stack=False), reset), (board, actual)):
                proof.prove(position, distance)
                line = table_line(engine, position, distance, mate=32)
                if distance:
                    # Check the remaining proof after playing the engine's
                    # choice. On a losing turn this also verifies resistance.
                    child = position.copy()
                    child.push(line['pv'][0])
                    if child.halfmove_clock == 0:
                        child = child.copy(stack=False)
                    proof.prove(child, -distance+(1 if distance > 0 else -1))
            print(f'{board.fen()}: {reset} -> {actual} signed plies',flush=True)
        print(f'{len(CASES)} histories, {proof.counts["nodes"]} reference nodes passed', flush=True)
        # Following just the reported PV would miss defenses that require
        # several different replies. Check a closed strategy for the pawn
        # side, including every legal attacking move at unrestricted roots.
        for fen, moves, selected, fresh, restricted in DEFENSES:
            board = history(fen, moves)
            total, safe = certify(board, selected, fresh, restricted, dtm, dtz)
            table_line(engine, board.copy(stack=False), fresh, mate=32)
            draw = table_line(engine, board, 0, selected if restricted else None, mate=32)
            assert draw['pv'] == [board.parse_uci(selected)], (board.fen(), draw)
            print(f'{board.fen()}: {fresh} -> draw, {safe}/{total} safe positions', flush=True)
        print(f'{len(DEFENSES)} queen versus pawn defenses passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('syzygy', type=Path)
    parser.add_argument('gaviota', type=Path)
    parser.add_argument('--libgtb', help='optional native Gaviota library')
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    main(parser.parse_args())
