"""Launch the release binaries from an empty directory with no extra library path."""
import argparse
import os
from pathlib import Path
from tempfile import TemporaryDirectory

import chess
import chess.engine


def search(engine, board, nodes=1):
    result = engine.play(board, chess.engine.Limit(nodes=nodes), game=object(), info=chess.engine.INFO_ALL)
    info = result.info
    pv = info['pv']
    # python-chess disables pondering for a one-shot play request.
    assert result.move == pv[0] and result.ponder is None, result
    assert 0 <= info['nodes'] <= nodes, info
    end = board.copy()
    for move in pv:
        assert not end.is_game_over() and not end.is_repetition(3) and end.halfmove_clock < 100, end.fen()
        assert move in end.legal_moves, (end.fen(), move)
        end.push(move)
    if not info['nodes']:
        assert info['tbhits'] == 1 and not info.get('lowerbound') and not info.get('upperbound'), info
        mate = info['score'].relative.mate()
        if mate is not None:
            assert end.is_checkmate() and len(pv) == 2 * abs(mate) - int(mate > 0), info
    return result.move.uci(), info['score'].relative, info['nodes'], info['tbhits'], end


def test(variant, executable, workdir):
    env = os.environ.copy()
    for key in ('LD_LIBRARY_PATH', 'LD_PRELOAD', 'DYLD_LIBRARY_PATH'):
        env.pop(key, None)
    five = variant in ('five', 'combo')
    with chess.engine.SimpleEngine.popen_uci(str(executable.resolve()), cwd=workdir, env=env, timeout=90) as engine:
        assert engine.id['name'].startswith('Parallax') and engine.options['NativeFour'].default
        assert ('SyzygyPath' in engine.options) == (variant == 'combo'), variant
        assert ('NativeFive' in engine.options) == five, variant
        engine.configure({'Hash': 4, 'Threads': 1, 'OwnBook': False})
        opening = chess.Board()
        for move in 'e2e4 c7c5 g1f3'.split():
            opening.push_uci(move)
        answer = search(engine, opening, 2400)[:4]
        assert answer[2:] == (2400, 0), answer
        # Supplying the moves changes the same FEN from mate to a draw.
        played = chess.Board('8/6Q1/8/8/7k/8/8/5K2 w - - 60 1')
        for move in 'g7h7 h4g4 h7g7 g4h4 g7h7 h4g4 h7g7'.split():
            played.push_uci(move)
        fresh = search(engine, played.copy(stack=False))
        assert fresh[1:4] == (chess.engine.Mate(-7), 0, 1), fresh
        claim = search(engine, played)
        assert claim[:4] == ('g4h4', chess.engine.Cp(0), 0, 1) and claim[4].is_repetition(3), claim
        promotion = search(engine, chess.Board('K7/1P6/k7/8/8/1N6/8/8 w - - 99 1'))
        value = chess.engine.Cp(24999) if variant == 'lite' else chess.engine.Mate(31)
        assert promotion[:4] == ('b7b8b', value, 0, 1), promotion
        rook = chess.Board('8/8/8/p4R2/7K/r7/4k3/8 b - - 0 50')
        if five:
            assert engine.options['NativeFive'].default
            assert search(engine, rook)[:4] == ('a5a4', chess.engine.Cp(24999), 0, 1)
            engine.configure({'NativeFive': False})
        assert search(engine, rook)[2:4] == (1, 0)
        return answer


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    for variant in ('lite', 'five', 'combo'):
        parser.add_argument('--'+variant, type=Path, nargs='?', const=Path('build/parallax-'+variant))
    args = parser.parse_args()
    with TemporaryDirectory() as folder:
        baseline = test('default', args.engine, folder)
        print(args.engine, 'passed')
        for name in ('lite', 'five', 'combo'):
            path = getattr(args, name)
            if path:
                answer = test(name, path, folder)
                assert answer == baseline, (path, answer, baseline)
                print(path, 'passed')
