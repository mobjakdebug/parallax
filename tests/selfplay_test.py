"""Replay generated games to check post-move labels and interrupted searches."""

import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

import chess
import chess.engine


ROOT = Path(__file__).resolve().parents[1]
UNSCORED = 32767


def read_games(path):
    with path.open('rb') as games:
        while header := games.read(12):
            _, _, _, n, result, annotated = struct.unpack('=4HhH', header)
            assert -1 <= result <= 1 and 0 < annotated < n
            positions = []
            board = chess.Board()
            for _ in range(n):
                raw, cp, _ = struct.unpack('=HhH', games.read(6))
                flag = raw >> 12
                move = chess.Move(raw & 63, (raw >> 6) & 63, flag - 1 if flag >= 3 else None)
                assert move in board.legal_moves, (board.fen(), move)
                board.push(move)
                positions.append((board.copy(), cp))
            assert sum(cp != UNSCORED for _, cp in positions) == annotated
            assert positions[-1][1] == UNSCORED
            yield positions


def verify(engine, positions, nodes):
    # The opening ends on the first search, which can itself be interrupted.
    # Try earlier starts if that first position was deliberately left blank.
    first = next(i for i, (_, cp) in enumerate(positions) if cp != UNSCORED)
    for start in range(first, 5, -1):
        game = object()
        skipped = 0
        for i in range(start, len(positions) - 1):
            board, label = positions[i]
            play = engine.play(board, chess.engine.Limit(nodes=nodes), game=game, info=chess.engine.INFO_ALL)
            if play.move != positions[i + 1][0].peek():
                break
            if play.info.get('lowerbound'):
                if label != UNSCORED:
                    break
                skipped += 1
            elif label != play.info['score'].white().score():
                break
        else:
            return skipped, len(positions) - 1 - start - skipped
    raise AssertionError(f'Could not reproduce training label after ply {i+1}: {board.fen()}, {label}, {play}')


def run(build, exe):
    nodes = 640
    # Use a repeated legal mainline; the self-play sampler varies both the
    # length of the prefix and the moves appended before starting a search.
    pgn = '''[Event "Test"]
[WhiteElo "1900"]
[BlackElo "1900"]
[TimeControl "300+3"]

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 6. Re1 b5 7. Bb3 d6 8. c3 O-O 9. h3 Na5 10. Bc2 c5 11. d4 Qc7 12. Nbd2 cxd4 13. cxd4 Nc6 14. Nb3 a5 15. Be3 a4 1/2-1/2

'''
    with tempfile.TemporaryDirectory(dir=build) as folder:
        starts = Path(folder) / 'test.games'
        out = Path(folder) / 'test.self'
        subprocess.run([build / 'pack', starts], text=True, input=pgn * 128, check=True)
        subprocess.run([build / 'selfplay', out, '8', str(nodes), '319', starts], check=True)
        with chess.engine.SimpleEngine.popen_uci(str(exe.resolve())) as e:
            e.configure({'Hash': 2, 'OwnBook': False})
            counts = [verify(e, positions, nodes) for positions in read_games(out)]
        skipped, labels = map(sum, zip(*counts))
        assert len(counts) == 8 and labels >= 64 and skipped > 0
        print(f'Self-play: {labels} exact labels reproduced, {skipped} lower bounds omitted')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build')
    parser.add_argument('--engine', type=Path, default=ROOT / 'parallax')
    args = parser.parse_args()
    run(args.build, args.engine)
