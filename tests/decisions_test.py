"""Test paired scoring and replay of the engine's packed move format."""

from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest

import chess

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import score_decisions as decisions


class Decisions(unittest.TestCase):
    def test_paired_gain(self):
        row = dict(suite='puzzle', answer='d2d4', control='e2e4', candidate='d2d4', control_cp='-', candidate_cp='-')
        self.assertEqual(decisions.change(row), 100)
        self.assertEqual(decisions.change(dict(row, answer='e2e4')), -100)
        self.assertEqual(decisions.change(dict(row, answer='c2c4')), 0)
        game = dict(row, suite='game', answer='-')
        self.assertEqual(decisions.change(dict(game, candidate='e2e4')), 0)
        with self.assertRaises(ValueError):
            decisions.change(game)
        for a, b, expected in [(14, 77, 63), (30000, 3, -300), (-650, 5, 300)]:
            self.assertEqual(decisions.change(dict(game, control_cp=str(a), candidate_cp=str(b))), expected)

    def test_review(self):
        row = dict(id='f1', suite='game', answer='-', control='e2e4', candidate='d2d4', control_cp='18', candidate_cp='21')
        same = dict(row, id='f2', candidate='e2e4', control_cp='-', candidate_cp='-')
        scores = dict(id='f1', control_cp='26', candidate_cp='23')
        decisions.apply_review([row, same], [scores])
        self.assertEqual(decisions.change(row), -3)
        self.assertEqual(decisions.change(same), 0)
        for invalid in ([], [scores, scores], [dict(scores, id='f2')], [dict(scores, control_cp='-')]):
            with self.assertRaises(ValueError):
                decisions.apply_review([row, same], invalid)

    def test_packed_history(self):
        moves = 'a2a4 h7h5 a4a5 h5h4 a5a6 h4h3 a6b7 h3g2 b7a8n'
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'sample.games'
            header = struct.pack('=4HhH', 1800, 1900, 300, 9, 0, 0)
            record = bytearray(header)
            for code in moves.split():
                move = chess.Move.from_uci(code)
                flag = move.promotion + 1 if move.promotion else 0
                raw = move.from_square | (move.to_square << 6) | (flag << 12)
                record.extend(struct.pack('=HhH', raw, 0, 30))
            path.write_bytes(record * 2)
            (key, board, text), = decisions.games(path, {'f2': {'ply': '9'}})
            self.assertEqual((key, text), ('f2', moves))
            self.assertEqual(board.piece_at(chess.A8), chess.Piece(chess.KNIGHT, chess.WHITE))
            with self.assertRaises(ValueError):
                list(decisions.games(path, {'f1': {'ply': '10'}}))
            with self.assertRaises(ValueError):
                list(decisions.games(path, {'f3': {'ply': '2'}}))
            path.write_bytes(struct.pack('=4HhH', 1800, 1900, 300, 9, 0, 1) + record[12:])
            with self.assertRaisesRegex(ValueError, 'unannotated'):
                list(decisions.games(path, {'m1': {'ply': '9'}}, prefix='m', unannotated=True))

    def test_position_history(self):
        moves = 'g1f3 g8f6 f3g1 f6g8'
        row = dict(suite='game', position=moves)
        (_, board, text), = decisions.positions({'f1': row})
        self.assertEqual(text, moves)
        self.assertTrue(board.is_repetition(2))
        (_, puzzle, _), = decisions.positions({'a': dict(suite='puzzle', position=board.fen())})
        self.assertFalse(puzzle.is_repetition(2))
        with self.assertRaises(ValueError):
            list(decisions.positions({'f1': dict(row, position='0000')}))


if __name__ == '__main__':
    unittest.main()
