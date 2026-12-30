"""Exercise common-opening statistics and the checks on the two schedules."""

from contextlib import redirect_stdout
from io import StringIO
from itertools import product
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

import chess.pgn

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from compare_matches import compare, paired_p, schedule
from match import play
from score_match import adjudication
import uci_searches
from worker_match import openings
import worker_puzzles


def match(name, results, opening='d4'):
    text = ''
    for i, win in enumerate(results):
        white, black = ('Guest', name) if i % 2 else (name, 'Guest')
        result = '1-0' if win != i % 2 else '0-1'
        first = 'e4' if i < 2 else opening
        # The next player flags, either immediately or after Black's reply.
        line = first if result == '1-0' else first + ' e5'
        text += (f'[White "{white}"]\n[Black "{black}"]\n[Result "{result}"]\n'
                 '[OpeningPly "1"]\n[TimeControl "1+0.1"]\n[Termination "time forfeit"]\n\n'
                 f'1. {line} {result}\n\n')
    return text


class Compare(unittest.TestCase):
    def test_flag_without_mating_material(self):
        for rank, result, score in [('4K3', '1/2-1/2', .5), ('R3K3', '1-0', 1.)]:
            board = chess.Board('8/8/8/7p/7k/8/8/' + rank + ' b - - 1 70')
            self.assertTrue(board.is_valid())
            output = StringIO()
            with patch('match.time.monotonic', side_effect=[0., 2.]):
                value, _, _, flag = play([Mock(), Mock()], True, board, 0, [None, None], 300,
                                         output, 1., .1, ['A', 'B'])
            self.assertEqual((value, flag), (score, True))
            headers = chess.pgn.read_game(StringIO(output.getvalue())).headers
            self.assertEqual(headers['Result'], result)
            adjudication(board, headers, 1)
            headers['Result'] = '1-0' if score == .5 else '1/2-1/2'
            with self.assertRaises(ValueError):
                adjudication(board, headers, 1)

    def test_randomization(self):
        for sample in [(0, 0), (.25, -.5, .75, 1, 0), (-.5, -.5, -.5), (1, -1)]:
            margins = [abs(sum(x * s for x, s in zip(sample, signs)))
                       for signs in product((-1, 1), repeat=len(sample))]
            expected = sum(x >= abs(sum(sample)) for x in margins) / len(margins)
            self.assertEqual(paired_p(sample), expected)

    def test_pairing(self):
        with TemporaryDirectory() as folder, redirect_stdout(StringIO()):
            a, b = (Path(folder) / name for name in ('old.pgn', 'new.pgn'))
            a.write_text(match('Old', [1, 0, 0, 0]))
            text = match('New', [0, 0, 1, 1])
            b.write_text(text)
            self.assertEqual(compare(a), [0., -.5])
            self.assertEqual(schedule(a)[1], {0, 1})
            self.assertEqual([b.peek().uci() for b in openings(a)], ['e2e4', 'd2d4'])
            self.assertEqual(compare(a, b), [-.5, 1.])
            for changed in [text.replace('Guest', 'Other'), text.replace('d4', 'c4'),
                            text.replace('1+0.1', '1+0.2'), match('New', [1, 0])]:
                b.write_text(changed)
                with self.assertRaises(ValueError):
                    compare(a, b)
            for bad in [text.replace('d4', 'e4'), text.replace('[TimeControl "1+0.1"]\n', '')]:
                for path in (a, b):
                    path.write_text(bad)
                with self.assertRaises(ValueError):
                    compare(a, b)
            a.write_text(text.replace('d4', 'e4'))
            with self.assertRaises(ValueError):
                compare(a)
            a.write_text(match('Old', [1, 0]))
            with self.assertRaises(ValueError):
                compare(a)

    def test_puzzle_cpu_record(self):
        with TemporaryDirectory() as folder, redirect_stdout(StringIO()) as output:
            source, dest = (Path(folder) / f for f in ('inputs.tsv', 'results.tsv'))
            source.write_text('suite\tid\tphase\tposition\tanswer\tcontrol_cp\tcandidate_cp\n'
                              f'puzzle\tp1\tquiet\t{chess.STARTING_FEN}\te2e4\t-\t-\n')
            rows = worker_puzzles.puzzles(source)
            header = '\t'.join(worker_puzzles.FIELDS) + '\n'
            result = 'p1\t4\td2d4\t4007\t3000\t4\te2e4\t4062\t1450\t4\n'
            dest.write_text(header + result)
            worker_puzzles.score(rows, dest, 4)
            self.assertIn('0 → 1 solved', output.getvalue())
            for bad in ('', result * 2, result.replace('p1', 'p2'), result.replace('4007', '-1'),
                        result.replace('e2e4', '0000'), result.replace('d2d4', 'd2d5'), result.replace('p1\t4', 'p1\t3')):
                dest.write_text(header + bad)
                with self.assertRaises(ValueError):
                    worker_puzzles.score(rows, dest, 4)

    def test_external_search_records(self):
        with TemporaryDirectory() as folder, redirect_stdout(StringIO()) as output:
            pgn = Path(folder) / 'two.pgn'
            pgn.write_text(''.join(
                f'[White "{w}"]\n[Black "{b}"]\n[OpeningPly "1"]\n'
                f'[WhiteLimit "{a} nodes"]\n[BlackLimit "{z} nodes"]\n\n1. e4 e5 2. Nc3 *\n\n'
                for w, b, a, z in [('A', 'B', 8, 10), ('B', 'A', 10, 8)]))
            rows = [dict(game=game, ply=ply, move=move, nodes=nodes, cpu_ns='4000')
                    for game, ply, move, nodes in [('1', '2', 'e7e5', '12'), ('1', '3', 'b1c3', '8'),
                                                   ('2', '2', 'e7e5', '8'), ('2', '3', 'b1c3', '9')]]
            uci_searches.check(pgn, rows)
            self.assertIn('B: 2 searches, 21 reported nodes (max 12), 1 over the request by a total of 2', output.getvalue())
            self.assertIn('A: 2 searches, 16 reported nodes (max 8), 0 over', output.getvalue())
            changes = [{'cpu_ns': None}, {'nodes': '-1'}, {'game': '2'}, {'ply': '1'}, {'move': 'c7c5'}]
            altered = [[dict(rows[0], **change), *rows[1:]] for change in changes]
            for bad in [rows[1:], rows[:-1], rows * 2, *altered]:
                with self.assertRaises(ValueError):
                    uci_searches.check(pgn, bad)


if __name__ == '__main__':
    unittest.main()
