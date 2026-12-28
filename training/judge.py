"""Score every legal move at fixed depth using an independent UCI engine."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import time

import chess
import chess.engine


def main(args):
    seen = Counter()
    nodes = 0
    t = time.monotonic()
    saved = []
    if args.resume and args.output.exists():
        with args.output.open('rb+') as f:
            while line := f.readline():
                if not line.endswith(b'\n'):
                    f.truncate(f.tell() - len(line))
                    break
                saved.append(json.loads(line))
        print(f'Checking {len(saved)} saved positions before continuing', flush=True)
    with args.positions.open() as games, args.output.open('a' if args.resume else 'w') as dest, \
            chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve())) as engine:
        engine.configure({"Threads": 1, "Hash": 16})
        print(engine.id["name"], "depth", args.depth, flush=True)
        for i, row in enumerate(csv.DictReader(games, delimiter="\t")):
            target = int(row["target"])
            if seen[target] >= args.limit:
                continue
            board = chess.Board()
            for m in row["history"].split():
                board.push_uci(m)
            index = sum(seen.values())
            if index < len(saved):
                record = saved[index]
                if (any(record.get(key) != value for key, value in row.items()) or
                        set(record['cp']) != {m.uci() for m in board.legal_moves}):
                    raise ValueError(f'previous results do not match position {i}')
                seen[target] += 1
                continue
            result = engine.analyse(board, chess.engine.Limit(depth=args.depth),
                                    multipv=board.legal_moves.count(), game=i,
                                    info=chess.engine.INFO_SCORE | chess.engine.INFO_PV | chess.engine.INFO_BASIC)
            cp = {info["pv"][0].uci(): info["score"].relative.score(mate_score=30000) for info in result}
            if len(cp) != board.legal_moves.count() or row["played"] not in cp:
                raise ValueError(f"missing moves in position {i}")
            row["cp"] = cp
            nodes += result[0].get("nodes", 0)
            print(json.dumps(row, separators=(",", ":")), file=dest, flush=True)
            seen[target] += 1
            if sum(seen.values()) % 500 == 0:
                dest.flush()
                print(target, sum(seen.values()), nodes, round(time.monotonic() - t, 2), flush=True)
    if sum(seen.values()) < len(saved):
        raise ValueError('saved results outnumber positions')
    print(seen, nodes, round(time.monotonic() - t, 2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("positions", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--depth", type=int, default=6)
    parser.add_argument("--limit", type=int, default=1000000)
    parser.add_argument('--resume', action='store_true', help='continue a previous run with the same engine and depth')
    main(parser.parse_args())
