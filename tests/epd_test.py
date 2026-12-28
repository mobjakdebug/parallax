"""Check the public-suite scorer with small, local EPD examples."""

import hashlib
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

import chess

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import epd


class Scoring(unittest.TestCase):
    def setUp(self):
        self.board = chess.Board()
        self.e4 = self.board.parse_san('e4')
        self.d4 = self.board.parse_san('d4')

    def test_scores(self):
        b = self.board
        self.assertEqual(epd.points(b, {'bm': [self.e4, self.d4]}), {self.e4: 100, self.d4: 100})
        scores = epd.points(b, {'am': [self.e4]})
        self.assertEqual(len(scores), 19)
        self.assertNotIn(self.e4, scores)
        fields = {'c8': '45 100', 'c9': 'd2d4 e2e4', 'bm': [self.e4]}
        self.assertEqual(epd.points(b, fields), {self.d4: 45, self.e4: 100})
        self.assertFalse(epd.points(b, dict(fields, c8='1 1')))
        for invalid in (dict(fields, c9='e2e4 e2e4'), dict(fields, c8='100'), dict(fields, bm=[self.d4]),
                        {'bm': [self.e4], 'am': [self.d4]}, {'bm': [chess.Move.null()]}, {'c8': '100'}):
            with self.assertRaises(ValueError):
                epd.points(b, invalid)

    def test_excluded_duplicates_stay_excluded(self):
        with TemporaryDirectory() as directory:
            suite = Path(directory) / 'small.epd'
            skip = Path(directory) / 'skip.txt'
            repeated = self.board.epd() + ' bm e4;\n'
            self.board.push(self.d4)
            suite.write_text('# comment\n' + repeated * 2 + self.board.epd() + ' am a6;\n')
            digest = hashlib.sha256(suite.read_bytes()).hexdigest()
            skip.write_text(f'{digest} 2\n')
            rows = list(epd.positions(suite, set(), epd.exclusions(skip)[digest]))
            self.assertEqual([n for n, _, _ in rows], [4])
            self.assertNotIn(self.board.parse_san('a6'), rows[0][2])
            skip.write_text(f'{digest} 0\n')
            with self.assertRaises(ValueError):
                epd.exclusions(skip)


if __name__ == '__main__':
    unittest.main()
