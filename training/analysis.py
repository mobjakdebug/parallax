"""Stream the deepest annotated PVs in a bounded Lichess evaluation dump prefix."""

import argparse
import hashlib
import io
import json
import math
from pathlib import Path
import subprocess
import urllib.request

import zstandard


def download(path, mib, resume_tag):
    """Make the snapshot reproducible even with a proxy that limits response sizes."""
    url = 'https://database.lichess.org/lichess_db_eval.jsonl.zst'
    if path.exists():
        raise FileExistsError(path)
    tag = resume_tag
    tmp = path.with_suffix('.part')
    with tmp.open('ab' if tag else 'xb') as f:
        if f.tell() > mib * 2**20:
            raise ValueError('partial download already exceeds target')
        while f.tell() < mib * 2**20:
            a, b = f.tell(), min(f.tell() + 64*2**20, mib * 2**20) - 1
            headers = {'Range': f'bytes={a}-{b}'}
            if tag:
                headers['If-Range'] = tag
            with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=180) as response:
                if response.status != 206 or not response.getheader('Content-Range', '').startswith(f'bytes {a}-{b}/'):
                    raise ValueError('requested byte range not available')
                if tag and tag != response.getheader('ETag'):
                    raise ValueError('the remote snapshot changed')
                tag = response.getheader('ETag')
                while data := response.read(2**20):
                    f.write(data)
                if f.tell() != b+1:
                    raise ValueError('truncated download')
            print(f.tell() // 2**20, 'MiB', tag, flush=True)
    tmp.rename(path)


def prepare(args):
    digest = hashlib.sha256()
    # The packer may see EOF even if the upstream reader failed. Publish
    # the final path only after both stages completed and the hash matched.
    work = args.output.with_stem(args.output.stem + '.packing')
    def label(pv):
        if not pv.get('line'):
            return None
        if 'cp' in pv and abs(pv['cp']) <= args.max_cp:
            return str(max(-2000, min(2000, pv['cp'])))
        if args.min_mate and abs(pv.get('mate', 0)) >= args.min_mate:
            return '#' + str(int(math.copysign(2000, pv['mate'])))
        return None

    with args.input.open('rb') as source, subprocess.Popen(
        [args.pack, work, 'all' if args.all else str(args.count), *args.exclude], stdin=subprocess.PIPE
    ) as proc:
        decode = zstandard.ZstdDecompressor().decompressobj(read_across_frames=True)
        remaining, tail = args.mib * 2**20, b''
        while remaining:
            block = source.read(min(remaining, 2**19))
            if not block:
                raise ValueError('short input')
            digest.update(block)
            remaining -= len(block)
            lines, _, tail = (tail + decode.decompress(block)).rpartition(b'\n')
            for raw in io.BytesIO(lines):
                row = json.loads(raw)
                analysis = max(row['evals'], key=lambda a: (a['depth'], a['knodes']))
                if analysis['depth'] < args.depth or analysis['knodes'] < args.knodes:
                    continue
                pvs = analysis['pvs']
                if not pvs or label(pvs[0]) is None:
                    continue
                labels = [f"{cp}:{min(255, analysis['depth'])} {pv['line']}"
                          for pv in pvs[:args.lines] if (cp := label(pv)) is not None]
                if labels:
                    proc.stdin.write(('\t'.join([row['fen'], *labels]) + '\n').encode())
        proc.stdin.close()
        if proc.wait():
            raise RuntimeError('failed to pack analysis')
    print(args.input, args.mib, digest.hexdigest())
    if args.sha256 and digest.hexdigest() != args.sha256:
        raise ValueError('archive checksum mismatch')
    work.replace(args.output)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('input', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--pack', type=Path, default=Path('build/analysis'))
    p.add_argument('--exclude', type=Path, nargs='+', default=[Path('tests/puzzles.tsv')])
    p.add_argument('--depth', type=int, default=18)
    p.add_argument('--knodes', type=int, default=200)
    p.add_argument('--max-cp', type=int, default=900, help='retain larger advantages; stored labels saturate at ±2000')
    p.add_argument('--min-mate', type=int, default=0, help='include forced mates in at least N moves, 0 to exclude')
    p.add_argument('--lines',type=int,choices=range(1,9),default=3)
    p.add_argument('--sha256', help='expected digest of the compressed prefix')
    p.add_argument('--all', action='store_true', help='stream all eligible samples without a size cap (.compact)')
    p.add_argument('--count', type=int, default=21000000)
    p.add_argument('--mib', type=int, default=1024)
    p.add_argument('--download', action='store_true')
    p.add_argument('--resume-tag', help='resume the .part file with the original quoted HTTP ETag')
    args = p.parse_args()
    if (args.count <= 0 or args.mib <= 0 or args.depth < 1 or args.knodes < 0 or
            args.min_mate < 0 or not 1 <= args.max_cp < 10000 or (args.all and args.output.suffix != '.compact')):
        p.error('invalid size or filtering threshold')
    if args.download:
        download(args.input, args.mib, args.resume_tag)
    prepare(args)
