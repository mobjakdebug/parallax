"""Check outcome scoring independently of an installed engine or table files."""

from contextlib import redirect_stdout
import io
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import score_endings as endings


class Endings(unittest.TestCase):
    row = dict(id='f1', fen='8/8/7P/1p3K2/1P6/2k5/8/8 w - - 0 48', result='1',
               preserving='f5g6 f5f6 f5e6 f5g5 f5e5 f5g4 f5f4 f5e4 h6h7',
               played='h6h7', control='f5g6', candidate='f5f6', five='-')

    def test_multiple_answers(self):
        class Tables:
            @staticmethod
            def probe_dtz(board):
                return -4 if board.move_stack else 1

        with redirect_stdout(io.StringIO()) as out:
            endings.score([self.row], Tables())
        self.assertIn('1 changed moves', out.getvalue())
        self.assertIn('candidate: 0/1', out.getvalue())
        with self.assertRaises(ValueError):
            endings.check(dict(self.row, preserving='h6h7'), Tables())

    def test_invalid_rows(self):
        for bad in (dict(preserving=''), dict(preserving='f5g6 f5g6'), dict(candidate='0000'),
                    dict(result='-1', preserving='h6h7'), dict(five='h6h7'), dict(result='2')):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                endings.check(dict(self.row, **bad))
        with self.assertRaises(ValueError):
            endings.score([self.row, dict(self.row, id='f2')])

    def test_rook_coverage(self):
        row = dict(id='f3', fen='7k/8/1Q6/8/4K3/4R3/8/r7 b - - 0 1', result='-1',
                   preserving='h8g8 h8h7 h8g7 a1a8 a1a7 a1a6 a1a5 a1a4 a1a3 a1a2 a1h1 a1g1 a1f1 a1e1 a1d1 a1c1 a1b1',
                   control='a1b1', candidate='a1a8', played='h8g8', five='h8g7')
        self.assertTrue(endings.check(row)[2])
        with self.assertRaises(ValueError):
            endings.check(dict(row, five='-'))


if __name__ == '__main__':
    unittest.main()
