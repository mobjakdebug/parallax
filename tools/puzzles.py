"""Build and score a rating-stratified sample of CC0 Lichess puzzles."""

import argparse
import collections
from contextlib import ExitStack
import csv
import io
from pathlib import Path
import statistics
import time

import chess
import chess.engine


ROOT = Path(__file__).resolve().parents[1]
SUITE = ROOT / "tests" / "puzzles.tsv"


def prepare(args):
    import zstandard

    count = args.per_band
    expected = ((args.maximum - args.minimum) // args.width) * count
    groups = collections.Counter()
    seen = set()
    for suite in args.exclude:
        with suite.open() as src:
            for row in csv.DictReader(src, delimiter='\t'):
                seen.add(' '.join(row['fen'].split()[:4]))
    with args.prepare.open("rb") as raw, zstandard.ZstdDecompressor().stream_reader(raw) as reader, \
            args.suite.open("w") as out:
        out.write("id\trating\tfen\tmove\n")
        for row in csv.DictReader(io.TextIOWrapper(reader)):
            if not row["Themes"]:
                continue
            rating = int(row["Rating"])
            band = args.minimum + (rating-args.minimum)//args.width*args.width
            if not args.minimum <= rating < args.maximum or groups[band] >= count:
                continue
            if int(row["Popularity"]) < 85 or int(row["NbPlays"]) < 100 or "mateIn1" in row["Themes"]:
                continue
            played, answer, *_ = row["Moves"].split()
            board = chess.Board(row["FEN"])
            board.push_uci(played)
            key = ' '.join(board.fen().split()[:4])
            if key in seen:
                continue
            if not board.is_valid() or board.legal_moves.count() < 2:
                continue
            board.parse_uci(answer)
            seen.add(key)
            out.write(f'{row["PuzzleId"]}\t{rating}\t{board.fen()}\t{answer}\n')
            groups[band] += 1
            if sum(groups.values()) == expected:
                break
    if sum(groups.values()) < expected:
        raise ValueError(f"not enough eligible puzzles: {groups}")
    print('Prepared', sum(groups.values()), 'positions:', sorted(groups.items()))


def score(args):
    with args.suite.open() as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    limit = (chess.engine.Limit(time=args.ms/1000) if args.ms else
             chess.engine.Limit(nodes=args.nodes))
    groups = collections.defaultdict(list)
    before = collections.Counter()
    depths = []
    with ExitStack() as stack:
        engine = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve())))
        output = stack.enter_context(args.output.open('w')) if args.output else None
        if output:
            print('id\trating\tanswer\tplayed\tdepth\tnodes', file=output)
        options = {"Threads": 1, "Hash": 8}
        if "Move Overhead" in engine.options:
            options["Move Overhead"] = 0
        if args.linear:
            options["Neural"] = False
        if args.elo:
            options.update(UCI_LimitStrength=True, UCI_Elo=args.elo)
        engine.configure(options)
        print(engine.id["name"], options, limit, flush=True)
        start = time.monotonic()
        for idx, row in enumerate(rows):
            rating = int(row['rating'])
            if not args.minimum <= rating < args.maximum:
                continue
            band = args.minimum + (rating-args.minimum)//args.width*args.width
            before[band] += 1
            if before[band] <= args.skip:
                continue
            if len(groups[band]) >= args.per_band:
                continue
            board = chess.Board(row["fen"])
            result = engine.play(board, limit, game=idx, info=chess.engine.INFO_BASIC)
            if result.move not in board.legal_moves:
                raise RuntimeError(f'illegal move in {row["id"]}: {result.move}')
            match = result.move.uci() == row["move"]
            groups[band].append(match)
            depths.append(result.info.get("depth", 0))
            if args.verbose:
                print(row["id"], row["move"], result.move.uci(), int(match), depths[-1])
            if output:
                print(row['id'],rating,row['move'],result.move.uci(),depths[-1],result.info.get('nodes',0),sep='\t',file=output)
    if not depths:
        raise ValueError('empty puzzle selection')
    for band in sorted(groups):
        print(f"{band}-{band+args.width-1}: {sum(groups[band])}/{len(groups[band])}")
    correct = sum(map(sum, groups.values()))
    print(f"Total: {correct}/{len(depths)}, mean depth {statistics.mean(depths):.2f}, "
          f"elapsed {time.monotonic()-start:.2f}s")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--prepare", type=Path, help="read a local Lichess .csv.zst, write the TSV and exit")
    p.add_argument("--suite", type=Path, default=SUITE)
    p.add_argument("--per-band", type=int, default=100)
    p.add_argument('--exclude', type=Path, nargs='+', default=[], help='exclude these prior suites when preparing')
    p.add_argument('--minimum', type=int, default=800)
    p.add_argument('--maximum', type=int, default=2800, help='exclusive upper rating')
    p.add_argument('--width', type=int, default=400, help='rating band width')
    p.add_argument('--skip', type=int, default=0, help='skip this many positions in each band when scoring')
    p.add_argument('--output', type=Path, help='save per-position predictions as TSV')
    p.add_argument("--engine", type=Path, default=ROOT / "parallax")
    p.add_argument("--nodes", type=int, default=50000)
    p.add_argument("--ms", type=int, help="use a per-position time limit instead of node count")
    p.add_argument("--linear", action="store_true")
    p.add_argument("--elo", type=int)
    p.add_argument("--verbose", action="store_true")
    args = p.parse_args()
    if (args.per_band < 1 or args.skip < 0 or args.width <= 0 or args.maximum <= args.minimum or
            (args.maximum-args.minimum) % args.width):
        p.error('invalid count or rating bands')
    if args.prepare:
        prepare(args)
    else:
        score(args)
