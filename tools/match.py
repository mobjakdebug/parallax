"""Two UCI engines, paired openings, alternating colors, no evaluation adjudication."""

import argparse
from collections import Counter
from contextlib import ExitStack
import json
import math
from pathlib import Path
import random
import statistics
import time

import chess
import chess.engine
import chess.pgn

ROOT = Path(__file__).resolve().parents[1]

# Short, unscored starts. SAN is parsed and checked before launching engines.
OPENINGS = """
e4 e5 Nf3 Nc6 Bb5 a6
d4 Nf6 c4 g6 Nc3 Bg7
e4 c5 Nf3 d6 d4 cxd4 Nxd4 Nf6
c4 e5 Nc3 Nf6
e4 e6 d4 d5 Nc3 Nf6
d4 d5 c4 e6 Nc3 Nf6
Nf3 d5 g3 Nf6 Bg2 c6
e4 c6 d4 d5 e5 Bf5
d4 Nf6 c4 e6 Nc3 Bb4
e4 e5 Nf3 Nc6 d4 exd4
d4 d5 c4 c6 Nf3 Nf6
e4 d5 exd5 Qxd5 Nc3 Qa5
c4 c5 Nc3 Nc6
e4 c5 Nc3 Nc6 g3 g6
d4 Nf6 Nf3 e6 Bf4 d5
e4 e5 Nf3 Nf6 Nxe5 d6
e4 g6 d4 Bg7 Nc3 d6
d4 Nf6 c4 g6 Nc3 d5
e4 e5 Nc3 Nf6 Bc4 Nc6
d4 f5 g3 Nf6 Bg2 g6
e4 c5 Nf3 Nc6 Bb5 g6
d4 d5 c4 dxc4 Nf3 Nf6
e4 e6 d4 d5 Nd2 c5
d4 Nf6 c4 e6 g3 d5
Nf3 Nf6 c4 c5 Nc3 d5
e4 e5 Nf3 Nc6 Bc4 Nf6 d3 Bc5
e4 c5 Nf3 e6 d4 cxd4 Nxd4 a6
d4 Nf6 c4 e6 Nf3 b6
e4 c6 d4 d5 Nc3 dxe4 Nxe4 Bf5
c4 Nf6 g3 e6 Bg2 d5
d4 d5 Nf3 Nf6 e3 e6
e4 d6 d4 Nf6 Nc3 g6
""".strip().splitlines()


def board_from_line(line):
    b = chess.Board()
    for san in line.split():
        b.push_san(san)
    return b


def configure(engine, options):
    wanted = {"Threads": 1, "Hash": 16, "Move Overhead": 0}
    engine.configure({**{k: v for k, v in wanted.items() if k in engine.options}, **options})


def limit_name(limit):
    if limit.nodes is not None:
        return f'{limit.nodes} nodes'
    if limit.depth is not None:
        return f'depth {limit.depth}'
    return f'{round(1000*limit.time)} ms'


def play(engines, a_white, board, index, limit, max_plies, save, clock, increment, names):
    start_ply = board.ply()
    times = [clock, clock]
    flag = None
    # The game is played to checkmate or a draw, claiming only in positions
    # already repeated three times or with the full 100 reversible plies.
    while not board.is_game_over() and board.halfmove_clock < 100 and not board.is_repetition(3):
        if board.ply() >= max_plies:
            break
        player = int(board.turn != a_white)
        budget = limit[player]
        if clock:
            budget = chess.engine.Limit(white_clock=times[0], black_clock=times[1],
                                        white_inc=increment, black_inc=increment)
        start = time.monotonic()
        r = engines[player].play(board, budget, game=index)
        if clock:
            color = int(not board.turn)
            times[color] -= time.monotonic() - start
            if times[color] < 0:
                flag = board.turn
                break
            times[color] += increment
        if r.move not in board.legal_moves:
            raise RuntimeError(f"player {player}: {r.move} in {board.fen()}")
        board.push(r.move)
    # A claim possible only *after* another move cannot explain a game that
    # ended at the ply cap. Check the same conditions as the loop above.
    outcome = board.outcome()
    winner = None
    if flag is not None:
        reason = 'time forfeit'
        # A side that cannot possibly mate (e.g. a bare king) only draws
        # when its opponent flags. A tablebase draw alone is insufficient.
        if not board.has_insufficient_material(not flag):
            winner = not flag
    elif outcome:
        reason = outcome.termination.name
        winner = outcome.winner
    elif board.halfmove_clock >= 100:
        reason = 'FIFTY_MOVES'
    elif board.is_repetition(3):
        reason = 'THREEFOLD_REPETITION'
    else:
        reason = 'ply limit'
    result = .5 if winner is None else float(winner == a_white)
    if save:
        game = chess.pgn.Game.from_board(board)
        game.headers["White"] = names[int(not a_white)]
        game.headers["Black"] = names[int(a_white)]
        game.headers["Round"] = str(index+1)
        game.headers["OpeningPly"] = str(start_ply)
        game.headers["Result"] = '1/2-1/2' if winner is None else '1-0' if winner else '0-1'
        game.headers["Termination"] = reason
        if clock:
            game.headers['TimeControl'] = f'{clock}+{increment}'
        else:
            for color, budget in zip(('White', 'Black'), limit if a_white else reversed(limit)):
                game.headers[color+'Limit'] = limit_name(budget)
        game.headers['PlyLimit'] = str(max_plies)
        print(game, file=save, end="\n\n", flush=True)
    return result, board.ply() - start_ply, reason == 'ply limit', flag is not None


def summary(results):
    counts = Counter(results)
    avg = statistics.mean(results)
    pairs = [(x+y)/2 for x, y in zip(results[::2], results[1::2])]
    stderr = statistics.stdev(pairs)/math.sqrt(len(pairs)) if len(pairs) > 1 else 0
    ratio = f"{counts[1.]}W {counts[.5]}D {counts[0.]}L"
    return f"A: {ratio}, score {avg:.3f}, paired SE {stderr:.3f}"


def main(args):
    lines = args.openings.read_text().splitlines() if args.openings else OPENINGS
    boards = [board_from_line(line) for line in lines if line.strip() and not line.startswith('#')]
    if args.pairs < 1 or args.pairs > len(boards):
        raise SystemExit(f"choose 1 to {len(boards)} pairs")
    if not args.ordered:
        random.Random(args.seed).shuffle(boards)
    if args.start < 0 or args.start+args.pairs > len(boards):
        raise SystemExit('opening range outside suite')
    if ((args.b_nodes is not None and args.nodes is None) or
            (args.b_depth is not None and args.depth is None) or
            (args.b_ms is not None and any(x is not None for x in (args.nodes, args.depth, args.clock)))):
        raise SystemExit('both engines must use the same type of limit')
    if min(args.every, args.ms, args.max_plies) <= 0 or any(
            v is not None and v <= 0 for v in (args.nodes, args.clock, args.b_nodes, args.b_ms,
                                             args.depth, args.b_depth)) or args.inc < 0:
        raise SystemExit('invalid budget or reporting interval')
    boards = boards[args.start:args.start+args.pairs]
    if any(b.ply() >= args.max_plies or b.is_game_over() or b.is_repetition(3) or b.halfmove_clock >= 100
           for b in boards):
        raise SystemExit('opening leaves no moves to play')
    with ExitStack() as stack:
        engines = [stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(path.resolve())))
                   for path in (args.a, args.b)]
        limits = [chess.engine.Limit(nodes=nodes, depth=depth,
                                     time=None if nodes or depth else ms/1000)
                  for nodes, depth, ms in ((args.nodes, args.depth, args.ms),
                                           (args.b_nodes or args.nodes, args.b_depth or args.depth,
                                            args.b_ms or args.ms))]
        names = [args.a_name or engines[0].id['name'], args.b_name or engines[1].id['name']]
        if names[0] == names[1]:
            names = [f'{name} ({path.name})' for name,path in zip(names,(args.a,args.b))]
        if names[0] == names[1]:
            names = [f'{name} {letter}' for name,letter in zip(names,'AB')]
        for i, options in enumerate((args.a_options, args.b_options)):
            configure(engines[i], {'Move Overhead': args.overhead, **options} if args.clock and 'Move Overhead' in engines[i].options else options)
            print("AB"[i], names[i], options, f'{args.clock}+{args.inc}' if args.clock else limits[i], flush=True)
        f = stack.enter_context(args.pgn.open("w")) if args.pgn else None
        start = time.monotonic()
        results, lengths, capped, flags = [], [], 0, 0
        for i in range(args.pairs*2):
            r, plies, cap, flag = play(engines, i % 2 == 0, boards[i//2].copy(), i, limits, args.max_plies,
                                        f, args.clock, args.inc, names)
            results.append(r)
            lengths.append(plies)
            capped += cap
            flags += flag
            if i % 2 and ((i//2+1) % args.every == 0 or i//2+1 == args.pairs):
                print(f"{i//2+1} pairs, {summary(results)}, {capped} capped, {flags} time forfeits", flush=True)
        print(f"mean searched plies {statistics.mean(lengths):.1f}, elapsed {time.monotonic()-start:.2f}s")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--a", type=Path, default=ROOT / "parallax")
    p.add_argument("--b", type=Path, required=True)
    p.add_argument('--a-name', help='player name for PGN and summaries')
    p.add_argument('--b-name', help='player name for PGN and summaries')
    p.add_argument("--a-options", type=json.loads, default={})
    p.add_argument("--b-options", type=json.loads, default={})
    p.add_argument("--pairs", type=int, default=8)
    p.add_argument("--openings", type=Path, help="one SAN mainline per row")
    p.add_argument("--start", type=int, default=0, help="first opening index after any shuffle")
    p.add_argument("--every", type=int, default=4, help="print results every N pairs")
    order = p.add_mutually_exclusive_group()
    order.add_argument("--seed", type=int, default=1)
    order.add_argument('--ordered', action='store_true', help='preserve the supplied opening order')
    p.add_argument("--max-plies", type=int, default=300)
    p.add_argument("--b-ms", type=int)
    p.add_argument('--b-nodes', type=int, help='different node budget for B with --nodes')
    p.add_argument('--b-depth', type=int, help='different search depth for B with --depth')
    budget = p.add_mutually_exclusive_group()
    budget.add_argument("--ms", type=int, default=50)
    budget.add_argument("--nodes", type=int)
    budget.add_argument('--depth', type=int, help='fixed UCI depth, useful for engines without node limits')
    budget.add_argument("--clock", type=float, help="seconds per player, forfeits measured at controller")
    p.add_argument("--inc", type=float, default=0., help="increment in seconds for --clock")
    p.add_argument("--overhead", type=int, default=15, help="reserved milliseconds for --clock")
    p.add_argument("--pgn", type=Path)
    main(p.parse_args())
