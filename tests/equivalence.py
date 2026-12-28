"""Compare two one-thread builds on the same reproducible sequence of positions."""

import argparse
from contextlib import ExitStack
from pathlib import Path
import random
import shlex
import subprocess

import chess


def query(process, command):
    print(command, file=process.stdin, flush=True)
    row = process.stdout.readline().strip()
    if not row or row.startswith('info string error:'):
        raise RuntimeError(f'{command}: {row or "engine closed"}')
    return row


def analyze(process, fen, nodes):
    static = query(process, f'position fen {fen}\neval')
    if not static.startswith('info string eval neural '):
        raise RuntimeError(static)
    info = []
    print(f'go nodes {nodes}', file=process.stdin, flush=True)
    while True:
        line = process.stdout.readline().strip()
        if line.startswith('bestmove '):
            if not info:
                raise RuntimeError(f'{fen}: missing scores')
            return static, info, line
        if not line.startswith('info depth '):
            raise RuntimeError(f'unexpected engine response: {line}')
        before, _, pv = line.partition(' pv ')
        info.append((before.partition(' nps ')[0], pv))


def run(args):
    with ExitStack() as stack:
        engines = []
        for i, path in enumerate(args.engines):
            cmd = (shlex.split(args.prefix) if i else []) + [str(path.resolve())]
            engine = stack.enter_context(subprocess.Popen(cmd, text=True, stdin=subprocess.PIPE,
                                                           stdout=subprocess.PIPE))
            stack.callback(engine.kill)
            if query(engine, 'setoption name Hash value 4\nisready') != 'readyok':
                raise RuntimeError('cannot set up hash table')
            engines.append(engine)
        rng = random.Random(34268)
        board = chess.Board()
        for index in range(args.count):
            if board.ply() >= 160 or board.is_game_over():
                board.reset()
                for engine in engines:
                    print('ucinewgame', file=engine.stdin, flush=True)
            fen = board.fen(en_passant='fen')
            left, right = [analyze(engine,fen,args.nodes) for engine in engines]
            if left != right:
                raise AssertionError(f'position {index}: {fen}\n{left}\n{right}')
            board.push(rng.choice(list(board.legal_moves)))
        for engine in engines:
            print('quit', file=engine.stdin, flush=True)
            if engine.wait(timeout=5):
                raise RuntimeError('nonzero engine exit')
    print(f'{args.count} positions: identical evaluations, PVs, scores, depth, node counts and best moves')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('engines', nargs=2, type=Path)
    p.add_argument('--prefix', default='', help='e.g. qemu command for second engine')
    p.add_argument('--count', type=int, default=300)
    p.add_argument('--nodes', type=int, default=3000)
    run(p.parse_args())
