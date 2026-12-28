"""Small, offline end-to-end tests for the training tools (standard library)."""

import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile


def run(build, dest):
    def call(name, *args, data='', fail=False):
        p = subprocess.run([build / name, *map(str, args)], input=data, cwd=dest,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=45)
        if (p.returncode != 1 if fail else p.returncode != 0):
            raise AssertionError((p.args, p.returncode, p.stderr))
        return p.stderr

    pgn = '''[Event "Test"]
[WhiteElo "1500"]
[BlackElo "1400"]
[TimeControl "300+3"]

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O { [%eval 0.24] } Be7 { [%eval 0.22] } 6. Re1 { [%eval 0.3] } b5 1/2-1/2
'''
    games = dest / 'test.games'
    call('pack', games, data=pgn)
    raw = games.read_bytes()
    assert struct.unpack_from('=4HhH', raw) == (1500, 1400, 420, 12, 0, 3)
    call('pack', games, data=pgn.replace('Nf3','Nf7'), fail=True)
    assert games.read_bytes() == raw and not (dest / 'test.games.tmp').exists()

    suite = dest / 'exclude.tsv'
    suite.write_text('id\trating\tfen\tmove\n')
    fen = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'
    pvs = (f'{fen}\t22:24 e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 f8e7'
           '\t15:24 d2d4 d7d5 c2c4 e7e6 b1c3 g8f6\n')
    full, small = dest / 'pv.rows', dest / 'pv.compact'
    for out in (full, small):
        call('analysis', out, 100, suite, data=pvs)
    call('analysis', 'all.compact', 'all', suite, data=pvs)
    a, b = full.read_bytes(), small.read_bytes()
    assert len(a) // 70 == len(b) // 32 >= 3
    assert (dest / 'all.compact').read_bytes() == b
    assert struct.unpack_from('=hh4B', b, 24) == (22, 0, 0, 15, 24, 0)
    # Exercise the quiet policy's feature dimensions and hash-based split.
    # Keep both kings safe and vary the pawn locations and side to move.
    def pawn(file, symbol):
        return (str(file) if file else '') + symbol + (str(7-file) if file != 7 else '')

    labels = []
    for i in range(8):
        for j in range(8):
            diagram = f"4k2r/{pawn(i,'p')}/8/8/8/8/{pawn(j,'P')}/4K2R"
            for turn, move in (('w','e1d1'),('b','e8d8')):
                labels.append(f'{diagram} {turn} - - 0 1\t20:24 {move}\n')
    model = dest / 'prior.inc'
    report = call('order', model, 200, suite, data=''.join(labels))
    counts = re.search(r'order: (\d+) training and (\d+) validation', report)
    assert counts and min(map(int, counts.groups())) > 0 and sum(map(int, counts.groups())) == len(labels)
    assert report.count('mean rank=') == 10

    def weights(path):
        text = ''.join(s for s in path.read_text().splitlines() if not s.startswith('//'))
        return [int(x) for x in text.split(',') if x.strip()]

    learned = weights(model)
    assert any(learned) and len(learned) == len(weights(Path(__file__).resolve().parents[1] / 'src/ordering.inc'))
    call('order', model, 200, suite, data=''.join(labels[:1]), fail=True)
    assert weights(model) == learned
    suite.write_text(suite.read_text() + f'id\t1000\t{fen}\te2e4\n')
    call('analysis', small, 'all', suite, data=pvs, fail=True)
    assert small.read_bytes() == b and not (dest/'pv.compact.tmp').exists()
    # Cross several optimizer steps and a non-aligned working set boundary.
    full.write_bytes(a * 4097)
    small.write_bytes(b * 4097)
    net = dest / 'test.inc'
    call('network', net, 1, small, full)
    original = net.read_bytes()
    call('network', net, 1, small, small)
    assert net.read_bytes() == original
    call('network', 'warm.inc', 1, small, games)

    for chunk in (0, 8192):
        opts = ['--chunk',chunk,'--logistic',185,'--robust',125,'--init','warm.inc']
        rows = [net, 2, small, games, small]
        call('network', *opts, '--snapshot',1, *rows)
        reference = net.read_bytes()
        state = dest / f'restart{chunk}.state'
        opts += ['--checkpoint',state]
        call('network', *opts, '--until',1, *rows)
        assert net.read_bytes() == (dest/'test.inc.1').read_bytes() != reference
        assert 'Restored epoch 1' in call('network', *opts, *rows)
        assert net.read_bytes() == reference
        net.unlink()
        assert 'Restored epoch 2' in call('network', *opts, *rows)
        assert net.read_bytes() == reference
        call('network', *opts, '--rate',.01, *rows, fail=True)
        state.write_bytes(state.read_bytes()[:-1])
        call('network', *opts, *rows, fail=True)
        assert net.read_bytes() == reference

    def corrupt(suffix, data, offset, replacement):
        file = dest / ('bad.'+suffix)
        file.write_bytes(data[:offset]+replacement+data[offset+len(replacement):])
        args = ('--chunk',8192) if suffix == 'compact' else ()
        call('network', *args, net, 1, small, file, fail=True)
        assert net.read_bytes() == reference

    for offset, replacement in [(0,b'\0'*8),(8,b'\0'),(26,b'\xff'),(28,b'\x08'),(29,b'\x10')]:
        corrupt('compact', b, offset, replacement)
    for offset, replacement in [(0,b'\xff\xff'),(4,a[:2]),(66,b'\xff'),(68,b'\xff'),(69,b'\x21')]:
        corrupt('rows', a, offset, replacement)
    for offset, replacement in [(6,b'\0\0'),(8,b'\x02'),(12,b'\0\0'),(12,b'\xff\xff'),(12,b'\x40\x10')]:
        corrupt('games', raw, offset, replacement)
    for suffix, data in [('games',raw),('compact',b),('rows',a)]:
        corrupt(suffix, data[:-1], 0, b'')
    print('Training: PGN and PV packing, quiet policy, exclusions, full/compact equality, bounded shuffle, '
          'resume, publication and invalid inputs passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=Path('build'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=args.build) as folder:
        run(args.build.resolve(), Path(folder).resolve())
