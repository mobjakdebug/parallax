"""Download bounded CC0 PGN prefixes or stream local copies to the native packer."""

import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile
import urllib.request

import zstandard


def source(path, size):
    if path.exists():
        return path.open("rb")
    if not re.fullmatch(r"\d{4}-\d{2}\.zst", path.name):
        raise ValueError("expected a YYYY-MM.zst filename")
    url = ("https://database.lichess.org/standard/lichess_db_standard_rated_"
           + path.stem + ".pgn.zst")
    req = urllib.request.Request(url, headers={"Range": f"bytes=0-{size-1}"})
    stream = urllib.request.urlopen(req, timeout=180)
    if stream.status != 206 or not stream.getheader('Content-Range', '').startswith(f'bytes 0-{size-1}/'):
        stream.close()
        raise RuntimeError("server did not honor HTTP range request")
    return stream


def prepare(path, size, pack, output):
    digest = hashlib.sha256()
    dest = output / (path.stem + ".games")
    if size <= 0:
        raise ValueError('expected a positive number of bytes')
    # A failed HTTP stream can still look like a valid shorter PGN to the
    # packer. Publish only once the requested prefix is completely consumed.
    with tempfile.TemporaryDirectory(dir=output) as work:
        partial = Path(work) / dest.name
        with source(path, size) as stream, subprocess.Popen([pack, partial], stdin=subprocess.PIPE) as proc:
            decoder = zstandard.ZstdDecompressor().decompressobj(read_across_frames=True)
            remainder = size
            tail = b""
            while remainder:
                data = stream.read(min(2**19, remainder))
                if not data:
                    raise ValueError(f"{path} shorter than requested prefix")
                digest.update(data)
                remainder -= len(data)
                lines, _, tail = (tail + decoder.decompress(data)).rpartition(b"\n")
                if lines:
                    proc.stdin.write(lines + b"\n")
            proc.stdin.close()
            if proc.wait():
                raise RuntimeError("PGN packing failed")
        partial.replace(dest)
    print(path.name, size, digest.hexdigest(), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--mib", type=int, default=256)
    parser.add_argument("--pack", type=Path, default=Path("build/pack"))
    parser.add_argument("--output", type=Path, default=Path("runs"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    for name in args.files:
        prepare(name, args.mib * 2**20, args.pack, args.output)
