"""Play the optional rook endings to checkmate with a one-node limit per turn.

Start on the last winning clock and keep the move history between turns. Every
five-piece line must shorten the distance to the next reset, even beyond the
eight plies displayed by the engine. After a capture, follow the native mate
solver. An optional unrounded Syzygy directory checks every position in play.
"""
import argparse
from collections import Counter
from contextlib import ExitStack
from pathlib import Path

import chess
import chess.engine
import chess.pgn
import chess.syzygy


# Signed fresh-clock DTZ from independent probes. Switch files and colors
# relative to the unit tests, including the direction of pawn travel.
POSITIONS = (
    ('bishop', '8/1R6/8/6r1/2K5/8/8/k1B5 b - - 0 1', -100),
    ('bishop', '8/8/8/4R3/2K5/r7/8/Bk6 w - - 0 1', 99),
    ('knight', '8/8/8/8/R7/K2k4/1r6/2N5 b - - 0 1', -22),
    ('knight', 'Kn6/8/k7/r7/1R6/8/8/8 b - - 0 1', 35),
    ('rook', '1r6/8/8/8/8/8/3k4/KRR5 b - - 0 1', -38),
    ('rook', '8/8/8/4k3/8/r7/8/KRR5 w - - 0 1', 31),
    ('queen', '8/1r6/8/8/8/8/3k4/KQ2R3 b - - 0 1', -16),
    ('queen', 'kqr5/3K4/8/8/R7/8/8/8 b - - 0 1', 11),
    ('pawn', '8/5r2/7k/8/8/2P5/8/KR6 b - - 0 1', -30),
    ('pawn', 'kr6/5R2/2p4K/8/8/8/8/8 b - - 0 1', 17),
    ('promote-r', '6R1/5P1k/4K3/8/8/8/5r2/8 w - - 0 1', 1),
    ('promote-n', 'R2K4/r3P1k1/8/8/8/8/8/8 w - - 0 1', 1),
)


def starts():
    for label, fen, distance in POSITIONS:
        board = chess.Board(fen).mirror().transform(chess.flip_horizontal)
        board.halfmove_clock = 100 - abs(distance)
        assert board.is_valid() and not board.is_game_over(), board.fen()
        yield label, board, distance


def play(engine, tables, label, board, distance):
    winner = board.turn if distance > 0 else not board.turn
    game = object()
    counts = Counter(games=1)
    remaining = abs(distance)
    mate_plies = None
    while not board.is_checkmate():
        fen = board.fen()
        assert board.halfmove_clock < 100 and not board.is_repetition(3), fen
        assert not board.is_game_over() and counts['plies'] < 800, fen
        five = chess.popcount(board.occupied) == 5
        if tables is not None:
            dtz = tables.probe_dtz(board)
            assert dtz and (dtz > 0) == (board.turn == winner), (fen, dtz)
            assert board.halfmove_clock + abs(dtz) <= 100, (fen, dtz)
            if five and remaining is not None:
                assert abs(dtz) == remaining, (fen, dtz, remaining)
            counts['probes'] += 1
        promote = not board.move_stack and label.startswith('promote-')
        allowed = [m for m in board.legal_moves if m.promotion] if promote else None
        info = engine.analyse(board, chess.engine.Limit(nodes=1), game=game, root_moves=allowed)
        assert info['nodes'] == 0 and info['tbhits'] == 1, (fen, info)
        assert not info.get('lowerbound') and not info.get('upperbound'), (fen, info)
        score = info['score'].relative
        assert (score > chess.engine.Cp(0)) == (board.turn == winner), (fen, score)
        line = info['pv']
        move = line[0]
        assert move in board.legal_moves, (fen, move)
        if promote:
            assert len(allowed) == 4 and move.uci()[-1] == label[-1], (fen, move)
        if five:
            if score.is_mate():
                assert score.mate() == 1 and board.gives_check(move), (fen, info)
                steps = 1
            else:
                steps = 25000 - abs(score.score())
            assert 1 <= steps <= 100 - board.halfmove_clock, (fen, info)
            assert len(line) == min(8, steps), (fen, info)
            assert remaining is None or steps == remaining, (fen, steps, remaining)
            if tables is not None:
                assert steps == abs(dtz), (fen, info, dtz)
            counts['five'] += 1
        else:
            assert score.is_mate(), (fen, info)
            steps = 2 * abs(score.mate()) - int(score.mate() > 0)
            assert len(line) == steps and mate_plies in (None, steps), (fen, info, mate_plies)
            mate_plies = steps - 1
            counts['smaller'] += 1
        counts['captures'] += int(board.is_capture(move))
        counts['promotions'] += int(bool(move.promotion))
        counts['plies'] += 1
        board.push(move)
        if five:
            reset = not board.halfmove_clock
            assert (steps == 1) == (reset or board.is_checkmate()), (fen, move, steps)
            remaining = None if reset else steps - 1
        else:
            assert board.is_checkmate() == (mate_plies == 0), (fen, move, steps)
    assert board.turn != winner and board.halfmove_clock <= 100, board.fen()
    return counts


def run(args):
    total = Counter()
    games = []
    with ExitStack() as stack:
        engine = stack.enter_context(chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=90))
        engine.configure({'Hash': 4, 'Threads': 1, 'OwnBook': False})
        assert engine.options['NativeFive'].default and engine.options['NativeFour'].default
        tables = stack.enter_context(chess.syzygy.open_tablebase(str(args.syzygy))) if args.syzygy else None
        for label, board, distance in starts():
            counts = play(engine, tables, label, board, distance)
            total.update(counts)
            print(label, 'starting DTZ', distance, 'checkmate in', counts['plies'], 'plies')
            if args.pgn:
                game = chess.pgn.Game.from_board(board)
                game.headers.update(Event='Native rook endings: '+label, Round=str(len(games)+1),
                                    White='Parallax', Black='Parallax', Termination='checkmate')
                games.append(str(game))
    assert total['games'] == len(POSITIONS) and total['five'] and total['smaller'] and total['promotions'] >= 2
    if args.syzygy:
        assert total['probes'] == total['plies']
    if args.pgn:
        with args.pgn.open('x', encoding='utf8') as out:
            print('\n\n'.join(games), file=out)
    print('Native rook games:', dict(total))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('build/parallax-five'))
    parser.add_argument('--syzygy', type=Path)
    parser.add_argument('--pgn', type=Path)
    run(parser.parse_args())
