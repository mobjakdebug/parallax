"""Check one-node four-piece MultiPV against unrounded Syzygy and Gaviota.

Gaviota gives mate distances on a fresh clock. For tight deadlines, search
all reversible continuations until a reset or draw, using python-chess for
the legal moves. A first move needn't preserve the outcome of the root.
"""

import argparse
from collections import Counter
import itertools
from pathlib import Path
import random

import chess
import chess.engine
import chess.gaviota
import chess.syzygy


class Oracle:
    def __init__(self, syzygy, gaviota):
        self.dtz = syzygy
        self.dtm = gaviota
        self.counts = Counter()
        self.memo = {}

    def result(self, board):
        if board.is_checkmate():
            return -1
        if board.is_insufficient_material() or board.halfmove_clock >= 100:
            return 0
        dtz = self.dtz.probe_dtz(board)
        if abs(dtz) + board.halfmove_clock > 100:
            return 0
        return (dtz > 0) - (dtz < 0)

    def plies(self, board, outcome):
        """Return the optimal mate length for this known decisive position."""
        if board.is_checkmate():
            return 0
        fresh = self.dtm.probe_dtm(board)
        assert outcome*fresh > 0, (board.fen(), outcome, fresh)
        left = 100-board.halfmove_clock
        if left >= abs(fresh):
            return abs(fresh)
        # A longer win must begin before the next irreversible move. Include
        # every optimal-outcome reply, including promotions and en passant.
        assert 0 < left <= 4, (board.fen(), left)
        key = (board.occupied_co[chess.WHITE], board.kings, board.pawns, board.knights,
               board.bishops, board.rooks, board.queens, board.turn, board.ep_square, left)
        if key not in self.memo:
            self.counts['expanded'] += 1
            options = []
            for move in board.legal_moves:
                board.push(move)
                after = self.result(board)
                if after == -outcome:
                    options.append(1 + self.plies(board, after))
                else:
                    # The defender has no drawing or winning moves.
                    assert outcome > 0, (board.fen(), outcome, after)
                board.pop()
                if outcome > 0 and options and options[-1] == fresh:
                    break  # Even an unrestricted clock cannot do better.
            assert options, board.fen()
            distance = (max if outcome < 0 else min)(options)
            assert distance >= abs(fresh), (board.fen(), distance, fresh)
            self.counts['changed'] += int(distance != abs(fresh))
            self.memo[key] = distance
        return self.memo[key]

    def check(self, engine, board, mate_request, restrict):
        self.memo.clear()
        legal = set(board.legal_moves)
        limit = chess.engine.Limit(nodes=1, mate=50 if mate_request else None)
        lines = engine.analyse(board, limit, multipv=len(legal))
        assert len(lines) == len(legal) and {v['pv'][0] for v in lines} == legal, board.fen()
        previous = 1000
        for line in lines:
            move = line['pv'][0]
            score = line['score'].relative
            assert line['nodes'] == 0 and line['tbhits'] == 1, (board.fen(), line)
            assert not line.get('lowerbound') and not line.get('upperbound'), line
            q = board.copy(stack=False)
            q.push(move)
            outcome = -self.result(q)
            if outcome:
                distance = 1 + self.plies(q, -outcome)
                self.counts['decisive'] += 1
                self.counts['plies'] += len(line['pv'])
                assert distance % 2 == (outcome > 0), (board.fen(), distance)
                assert score.mate() == outcome*((distance+1)//2), (board.fen(), distance, line)
                assert len(line['pv']) == distance, (board.fen(), distance, line)
                for reply in line['pv'][1:]:
                    assert q.halfmove_clock < 100 and not q.is_repetition(3), (q.fen(), line)
                    assert reply in q.legal_moves, (q.fen(), reply)
                    q.push(reply)
                assert q.is_checkmate(), (q.fen(), line)
                rank = outcome*(1000-distance)
            else:
                assert score.score() == 0, (board.fen(), line)
                rank = 0
            assert rank <= previous, (board.fen(), line)
            previous = rank
            self.counts['moves'] += 1
        if restrict:
            for line in (lines[0], lines[-1]):
                info = engine.analyse(board, limit, root_moves=line['pv'][:1])
                assert info['score'] == line['score'] and info['pv'] == line['pv'], (board.fen(), info, line)
                self.counts['restricted'] += 1
        self.counts['roots'] += 1


def positions(n):
    # Exercise non-queen promotions, en passant, and the longest fresh mate.
    for fen in ('8/5k2/2PK4/5r2/8/8/8/8 w - - 0 1', 'K7/1P6/k7/8/8/1N6/8/8 w - - 99 1',
                '3k4/8/8/6Pp/K7/8/8/8 w - h6 0 2', '3k4/7p/8/6P1/K7/8/8/8 b - - 0 1',
                '8/3P4/7k/8/8/2R5/8/K7 w - - 99 1', 'k7/8/P1K5/8/8/8/2B5/8 w - - 97 1'):
        b = chess.Board(fen)
        yield b
        yield b.mirror()
    rng = random.Random(915447)
    cases = [(a, b, same) for same in (True, False)
             for a, b in itertools.combinations_with_replacement(range(1, 6), 2)]
    for i in range(n):
        a, b, same = cases[i % len(cases)]
        while True:
            board = chess.Board.empty()
            for sq, kind, side in zip(rng.sample(range(64), 4), (a, b, chess.KING, chess.KING),
                                      (True, same, True, False)):
                board.set_piece_at(sq, chess.Piece(kind, side))
            board.turn = rng.choice(chess.COLORS)
            if rng.getrandbits(1):
                board = board.mirror()
            if board.is_valid() and any(board.legal_moves):
                break
        board.halfmove_clock = [0, 0, 98, 97, 99, 96][(i//len(cases)+i) % 6]
        yield board


def verify(exe, tables, gaviota, count):
    with chess.engine.SimpleEngine.popen_uci(str(exe.resolve()), timeout=60) as engine, \
            chess.syzygy.open_tablebase(str(tables)) as syzygy, \
            chess.gaviota.open_tablebase(str(gaviota)) as mates:
        oracle = Oracle(syzygy, mates)
        for i, board in enumerate(positions(count)):
            oracle.check(engine, board, i % 3 == 0, i % 11 == 0)
    c = oracle.counts
    assert c['decisive'] and c['changed'] and c['restricted'], c
    print(f"Four-piece MultiPV: {c['roots']} roots, {c['moves']} moves, {c['restricted']} restricted, "
          f"{c['decisive']} optimal mates, {c['plies']} PV plies, {c['expanded']} clock searches, "
          f"{c['changed']} distances changed by the clock")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('syzygy', type=Path)
    parser.add_argument('gaviota', type=Path)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    parser.add_argument('--count', type=int, default=600)
    args = parser.parse_args()
    if args.count < 0:
        parser.error('negative position count')
    verify(args.engine, args.syzygy, args.gaviota, args.count)
