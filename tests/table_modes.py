"""Switch between native and external tables in one rated UCI session."""
import argparse
from collections import Counter
from pathlib import Path

import chess
import chess.syzygy

from rating_equivalence import RATINGS, connect, play


# The first six positions have the last clock that still allows a win. The
# final two have five men outside the rook families, one with en passant.
POSITIONS = (
    ('7k/8/1Q6/8/4K3/8/8/r7 b - - 82 1', -18),
    ('8/8/8/4R3/2K5/r7/8/Bk6 w - - 1 1', 99),
    ('8/8/8/8/R7/K2k4/1r6/2N5 b - - 78 1', -22),
    ('1r6/8/8/8/8/8/3k4/KRR5 b - - 62 1', -38),
    ('kqr5/3K4/8/8/R7/8/8/8 b - - 89 1', 11),
    ('8/5r2/7k/8/8/2P5/8/KR6 b - - 70 1', -30),
    ('7k/8/1Q6/8/4K3/4P3/8/r7 b - - 0 1', -6),
    ('3k4/8/8/6Pp/K7/8/3P4/8 w - h6 0 2', 1),
)


def load(engine, directory):
    send, receive = engine
    send('setoption name SyzygyPath value ' + (str(directory.resolve()) if directory else '<empty>'), 'isready')
    msg = receive()
    assert msg.startswith('info string Syzygy maximum pieces: '), msg
    size = int(msg.split()[-1])
    assert size >= 5 if directory else size == 0, msg
    assert receive() == 'readyok'


def exact(engine, board, dtz, source):
    result = play(engine, 'position fen '+board.fen(), board, 'go nodes 1', 2800, 1, 1, True, False, True, full=True)
    (info, pv), = result[0]
    assert info[info.index('nodes')+1] == '0' and info[info.index('tbhits')+1] == '1', result
    assert 'lowerbound' not in info and 'upperbound' not in info, result
    if source == 'mate':
        assert int(info[info.index('mate')+1]) == -14 and len(pv) == 28, result
        q = board.copy()
        for move in pv:
            assert q.halfmove_clock < 100 and not q.is_repetition(3), q.fen()
            q.push_uci(move)
        assert q.is_checkmate(), result
    else:
        base = 25000 if source == 'native' else 26000
        expected = (1 if dtz > 0 else -1)*(base-abs(dtz))
        assert int(info[info.index('cp')+1]) == expected, (board.fen(), source, result)
        assert len(pv) == (min(8, abs(dtz)) if source == 'native' else 1), result
    return result


def test(control, combo, directory):
    totals = Counter()
    with connect([str(control.resolve())]) as a, connect([str(combo.resolve())]) as b, \
            chess.syzygy.open_tablebase(str(directory)) as tables:
        load(b, directory)
        for i, (fen, dtz) in enumerate(POSITIONS):
            board = chess.Board(fen)
            assert board.is_valid() and tables.probe_dtz(board) == dtz, fen
            option = 'NativeFour' if i == 0 else 'NativeFive'
            source = 'mate' if i == 0 else 'native' if i < 6 else 'external'
            for j, elo in enumerate(RATINGS):
                cap = (127, 1200, 3600)[(i+j) % 3]
                cfg = ('position fen '+fen, board, f'go nodes {cap}', elo, 35104+5*i+j, 1, True, False, True)
                clean = play(a, *cfg, reset=True)
                assert clean == play(b, *cfg, reset=True), (fen, elo, 'loaded')
                first = exact(b, board, dtz, source)
                # Do not issue ucinewgame or Clear Hash during any round trip.
                b[0](f'setoption name {option} value false')
                exact(b, board, dtz, 'external')
                assert clean == play(b, *cfg), (fen, elo, 'external')
                b[0](f'setoption name {option} value true')
                assert exact(b, board, dtz, source) == first, (fen, elo, 're-enabled')
                assert clean == play(b, *cfg), (fen, elo, 'restored')
                totals.update(rated=3, analysis=3, choices=3*len(clean[1]))
            load(b, None)
            assert clean == play(b, *cfg, reset=True), (fen, elo, 'unloaded')
            if source != 'external':
                assert exact(b, board, dtz, source) == first, (fen, 'without external tables')
                totals['analysis'] += 1
            load(b, directory)
            assert clean == play(b, *cfg), (fen, elo, 'reloaded')
            totals.update(rated=2, choices=2*len(clean[1]), reloads=1)
    print('Table switching and rating isolation:', dict(totals))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('syzygy', type=Path, help='unrounded three-, four- and five-piece tables')
    p.add_argument('--control', type=Path, default=Path('parallax'))
    p.add_argument('--engine', type=Path, default=Path('build/parallax-combo'))
    args = p.parse_args()
    test(args.control, args.engine, args.syzygy)
