"""Fetch independent Syzygy or Gaviota tables for endgame tests.

The native generator has no dependency on these files. Use unrounded DTZ
data so that the test can compare the exact halfmove on a draw boundary.
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
from tempfile import NamedTemporaryFile
from urllib.request import urlopen


BASE = 'https://tablebase.lichess.ovh/tables/standard/'
INDEX = (
    ('w', '3-4-5-wdl/', 'sha256', '6dc75697fd9af1e171f45b48ceed5910a913054bf9f48b8c83163232d784a783'),
    ('z', '3-4-5-dtz-nr/', '3-4-5-dtz-nr/3-4-5-dtz-nr.sha256',
     'ca0fbf08a61ab7cf72c8f3fed9d4801e5150e893d39a6fb06b0b420a73b2c755'),
)

GAVIOTA = {
    'kpk.gtb.cp4': '8661b15b95c8c2e9173ceb09fb195453c4033028ce5bb5d9e17d830dfa1ceb5a',
    'krk.gtb.cp4': '63da8d852f6afe1f84ca5ee72d389185c5f32b8f3d3396d43443af492db3f909',
    'kqk.gtb.cp4': 'a307f2f0e5a799695128c9b22976e42650956954036555e01acb60702ee17f5f',
}

# Four-piece DTM references include minor-only endings, even where mate
# requires cooperation. The independent transition test visits these too.
GAVIOTA_FOUR = {
    'kbbk': '3b647a4a1d931f4b97487a8e9dfe66dc5d5e2236a56bf0773fda4f2e64f72024',
    'kbk': 'c63608f7b6175970fc7576177f67b3491046f26897ff48e50c891a66c50bac46',
    'kbkb': '06670af1385d3e0ff1b0ddf9f3eba734ff25f77eba074395a00ce633222d33e2',
    'kbkn': '92e895d65388b7e21f3a3aeb2a091e50a833558a1714282e916441023da5d83c',
    'kbkp': '7a1c7efd016b4eacc3ddcc37d0c16aa4f5d019cb13ec0a9134b5ca2d1cb460e3',
    'kbnk': '306afa63d47e185d8a15bca1784514070d3cea524f042d0c6aa936a6895e9cf1',
    'kbpk': 'f870027687d3b15be847e7dae0e85ead7e30559792653c2b65e2cf0f0bf75c40',
    'knk': '1414aa5af509b5a4d5199135f811d7303980e9d8c387a7c71451b707ecdcfc74',
    'knkn': '08c71f5382cdffb3d4072c54a958595a9e8fdc0c75f0223faef5631cff64e7eb',
    'knkp': '3e733d49c8440c273f61070f7c4feac05e5819f22da905a3edb38cf1e8f2b140',
    'knnk': '2fac2196c3c5f6c1021eef9c9b23fe4bff505bfeea611a2fc2f14d5e0c3fc1fe',
    'knpk': '54a8131f0e5bdb30d2a53e81aa97deda6b922eed3bd7c627b243c7751eb13b39',
    'kpkp': 'b2a10bda1654b709227a89646528f86e52cf8c4aeb8b338aad9ab0f4afd211fb',
    'kppk': '9da7bf92a94c04385fc53825d2d9d877329eb296d5a773c8f4f8f22d24ac8764',
    'kqbk': '6de772e8ab5b999d3860bce786905fe805789766567b64766e2581cd5ddcac23',
    'kqkb': '12cdf87f06a86317ea8e51f0358cef10c16d35c8ecf370ac53e77bd968aa15ca',
    'kqkn': 'dcdea0e0f75f640c661de20ce8c824d02eac4ea96899ad6ceb17ec43166977d9',
    'kqkp': 'c909ef4e85ff3de9f68f53a0bdbba3b520575585daa12e44acb153dde0ef9741',
    'kqkq': '2a26674eb15211754966c619bf0d9f76995048cf6d33f47da7a67d175b8b2bb6',
    'kqkr': '089e7bfd9d4dcdeea42f510b4ec226140d7fe3399b3a6ce9c0761be837725ec3',
    'kqnk': '13fdfa3f149cd88df7b669f9152fb1796819ff7305599b984a4f1179499439cb',
    'kqpk': '369b12ba8b09b92b2c27d4584419ab484b09dde2c516d83abcbc4805a5691713',
    'kqqk': '4fa4dc70b65dbe091263406229865f517fff3c0fcd067956120318761efebc90',
    'kqrk': '360eb703d3856b4add8c479dec98e3ad999193cf468452bbb1bd70c61694a64a',
    'krbk': 'd4e5c4f4345f11f92177b2325010aa45af280716cdede13f41755eada11c1957',
    'krkb': 'fd9b1aeeebd94f65f486c0f882eb55e27da53f20ed7380a23bfd3b0bb0b9cd76',
    'krkn': '2dee78864d63bb0315dc1dcd9476f801db2faddc56d59bb523433142d610f0b3',
    'krkp': 'c6480606ed5434035682fc85811a6ee167761b773e94c957198722fdfc540839',
    'krkr': '4c63c53cfba10eb409aca83c5e121cc0c74a963c665f7fb0a37f6aa83f00c153',
    'krnk': 'ea07c9060d4384f0626ffa5e841d889d7f5842f2d39d632443cdaea3c2d4e27e',
    'krpk': 'eec7ad4ca7a1fc378e21d59f049b0385e0ecdba965ab301145679d08c6e3186a',
    'krrk': 'd4d3cac063f2188cace37a93ad6bfeb960959aa8d700d27ac3b128269cf652dc',
}


def manifest(limit):
    files = {}
    for ext, folder, index, digest in INDEX:
        with urlopen(BASE + index, timeout=60) as response:
            data = response.read(1 << 20)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'changed reference index: {index}')
        for line in data.decode('ascii').splitlines():
            expected, filename = line.split()
            stem = filename.split('.')[0]
            if len(stem) - 1 > limit or not re.fullmatch(r'K[QRBNP]*vK[QRBNP]*\.rtb' + ext, filename):
                continue
            files[filename] = BASE + folder + filename, expected
    if len(files) != {3: 10, 4: 70, 5: 290}[limit]:
        raise ValueError('incomplete reference index')
    return files


def copy_data(source, destination=None):
    digest = hashlib.sha256()
    while chunk := source.read(1 << 18):
        digest.update(chunk)
        if destination is not None:
            destination.write(chunk)
    return digest.hexdigest()


def obtain(path, url, expected):
    if path.exists():
        with path.open('rb') as source:
            if copy_data(source) != expected:
                raise ValueError(f'existing file differs from the unrounded set: {path}')
        return False
    with NamedTemporaryFile(dir=path.parent, delete=False) as dest:
        temp = Path(dest.name)
        try:
            with urlopen(url, timeout=120) as source:
                if copy_data(source, dest) != expected:
                    raise ValueError(f'incomplete or invalid download: {path.name}')
            dest.close()
            os.replace(temp, path)
        finally:
            temp.unlink(missing_ok=True)
    return True


def run(directory, pieces, four=False):
    if pieces:
        files = manifest(pieces)
    else:
        references = dict(GAVIOTA)
        if four:
            references.update((name + '.gtb.cp4', digest) for name, digest in GAVIOTA_FOUR.items())
        files = {name: (BASE + 'Gaviota/' + name, digest) for name, digest in references.items()}
    directory.mkdir(parents=True, exist_ok=True)
    total = fetched = 0
    for i, name in enumerate(sorted(files, key=lambda k: (len(k), k)), 1):
        path = directory / name
        fetched += obtain(path, *files[name])
        total += path.stat().st_size
        if i % 20 == 0 or i == len(files):
            print(f'{i}/{len(files)} tables verified ({fetched} downloaded), {total / 2**20:.2f} MiB', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--pieces', type=int, choices=(3, 4, 5), default=4,
                       help='maximum pieces including kings (4: 4.7 MiB, 5: about 1 GiB)')
    group.add_argument('--gaviota', action='store_true', help='Gaviota KPK, KRK and KQK mate distances')
    group.add_argument('--gaviota-four', action='store_true', help='all three- and four-piece Gaviota mates (28 MiB)')
    args = parser.parse_args()
    run(args.directory, None if args.gaviota or args.gaviota_four else args.pieces, args.gaviota_four)
