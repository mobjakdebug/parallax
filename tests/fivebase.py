"""Check the optional native five-piece rook tables against unrounded Syzygy."""
import argparse
from collections import Counter
from pathlib import Path
import random

import chess
import chess.engine
import chess.syzygy


NODE = chess.engine.Limit(nodes=1)
FAMILIES = (chess.PAWN, chess.KNIGHT, chess.BISHOP, chess.ROOK, chess.QUEEN)


def positions(count, seed=3147261, exclude=()):
    """Alternate each orientation and stored/missing turn, including promotion ranks."""
    rng = random.Random(seed)
    avoid = set(exclude)
    for i in range(count):
        kind = FAMILIES[i % len(FAMILIES)]
        j = i // len(FAMILIES)
        while True:
            b = chess.Board.empty()
            squares = rng.sample(range(64), 5)
            if kind == chess.PAWN and j % 4 == 0:
                squares[0] = 48 + rng.randrange(8)
                if len(set(squares)) < 5:
                    continue
            for sq, man, side in zip(squares, (kind, chess.ROOK, chess.ROOK, chess.KING, chess.KING),
                                      (True, True, False, True, False)):
                b.set_piece_at(sq, chess.Piece(man, side))
            b.turn = not (j & 1)
            if j & 2:
                b = b.mirror()
            if b.is_valid() and not b.is_game_over() and b.board_fen() not in avoid:
                break
        avoid.add(b.board_fen())
        b.halfmove_clock = (0, 0, 89, 95, 98, 99, rng.randrange(100))[(j // 4) % 7]
        yield b


def expected(board, tables):
    """Score the move just played, from the previous player's perspective."""
    if board.is_checkmate():
        return 30999
    dtz = tables.probe_dtz(board)
    if not dtz or abs(dtz) + board.halfmove_clock > 100 or board.is_repetition(3):
        return 0
    length = 1 + (abs(dtz) if board.halfmove_clock else 0)
    return (25000 - length) * (-1 if dtz > 0 else 1)


def verify_pv(b, line, tables, counts):
    score = line['score'].relative.score(mate_score=31000)
    assert not (line.get('lowerbound') or line.get('upperbound')), line
    assert line['nodes'] == 0 and line['tbhits'] == 1, (b.fen(), line)
    length = 1 if score in (0, 30999) else 25000 - abs(score)
    assert 1 <= length <= 100 and len(line['pv']) == min(length, 8), (b.fen(), line)
    q = b.copy()
    sign = 1 if score > 0 else -1
    for i, move in enumerate(line['pv']):
        assert q.halfmove_clock < 100 and not q.is_repetition(3) and move in q.legal_moves, (q.fen(), line)
        counts['captures'] += int(q.is_capture(move))
        counts['promotions'] += int(bool(move.promotion))
        q.push(move)
        ref = expected(q, tables)
        if not i:
            assert ref == score, (b.fen(), move, ref, line)
        elif ref == 30999:
            assert sign == 1 and i + 1 == length, (b.fen(), line)
        else:
            assert ref == sign * (25000 - length + i), (b.fen(), q.fen(), ref, line)
        if score:
            assert (not q.halfmove_clock or q.is_checkmate()) == (i + 1 == length), (b.fen(), line)
        counts['plies'] += 1
        sign = -sign
    counts['moves'] += 1
    counts['mates'] += int(score == 30999)
    counts['draws'] += int(score == 0)
    return score


def verify_root(engine, b, tables, restrict=False):
    legal = list(b.legal_moves)
    if restrict:
        legal = legal[::2]
    lines = engine.analyse(b, NODE, multipv=len(legal), root_moves=legal if restrict else None)
    assert len(lines) == len(legal) and {v['pv'][0] for v in lines} == set(legal), (b.fen(), lines)
    counts = Counter(roots=1, restricted=int(restrict))
    scores = [verify_pv(b, line, tables, counts) for line in lines]
    assert scores == sorted(scores, reverse=True), (b.fen(), lines)
    if not restrict:
        d = tables.probe_dtz(b)
        root = 0 if abs(d) + b.halfmove_clock > 100 else d
        value = scores[0]
        reconstructed = (1 if value == 30999 else 25000 - value if value > 0 else
                         -25000 - value if value < 0 else 0)
        assert reconstructed == root, (b.fen(), root, lines[0])
    return counts


def modes(engine, directory):
    assert 'NativeFive' in engine.options and engine.options['NativeFive'].default
    # A six-piece position can enter KQRvKR in both quiescence and normal search.
    b = chess.Board('7k/8/1r6/1Q6/4K3/4R3/8/r7 w - - 0 1')
    capture = b.parse_uci('b5b6')
    for depth in (1, 2):
        line = engine.analyse(b, chess.engine.Limit(depth=depth), root_moves=[capture])
        assert line['nodes'] == line['tbhits'] == depth, line
        assert line['score'].relative.score() == 24999 and line['pv'] == [capture], line
    for options, limit in (({'NativeFive': False}, NODE), ({'UCI_LimitStrength': True}, NODE),
                           ({}, chess.engine.Limit(nodes=1, mate=8))):
        line = engine.analyse(b, limit, root_moves=[capture], options=options)
        assert line['nodes'] == 1 and not line['tbhits'], line
    b.push(capture)
    child = b.copy(stack=False)
    native = engine.analyse(child, NODE, options={'NativeFour': False})
    assert not native['nodes'] and native['tbhits'] == 1 and len(native['pv']) == 8, native
    assert native['score'].relative.score() == -24992, native
    quiet = child.parse_uci('a1h1')
    for options, limit in (({'NativeFive': False}, NODE), ({'UCI_LimitStrength': True}, NODE),
                           ({}, chess.engine.Limit(nodes=1, mate=8))):
        line = engine.analyse(child, limit, root_moves=[quiet], options=options)
        assert line['nodes'] == 1 and not line['tbhits'], line
    # Castling is outside the solved graph, even if the moving side has no rights.
    rights = chess.Board('r3k3/8/8/8/8/1Q6/8/4K2R w Kq - 0 1')
    line = engine.analyse(rights, NODE, root_moves=[rights.parse_uci('b3b4')])
    assert line['nodes'] == 1 and not line['tbhits'], line
    external = 'SyzygyPath' in engine.options
    if external:
        engine.configure({'SyzygyPath': str(directory.resolve())})
        active = engine.analyse(child, NODE)
        assert active['score'] == native['score'] and active['pv'] == native['pv'], active
        fallback = engine.analyse(child, NODE, options={'NativeFive': False})
        assert not fallback['nodes'] and fallback['tbhits'] == 1, fallback
        assert fallback['score'].relative.score() == -25992 and len(fallback['pv']) == 1, fallback
    for m in 'a1b1 e4d4 b1a1 d4e4 a1b1 e4d4 b1a1'.split():
        child.push_uci(m)
    claim = child.parse_uci('d4e4')
    line = engine.analyse(child, NODE, root_moves=[claim])
    assert not line['nodes'] and line['tbhits'] == 1 and line['score'].relative.score() == 0, line
    assert line['pv'] == [claim], line
    # A non-resetting win with a prior pair needs a repetition proof. The
    # engine must not use a history-free DTZ result from either reader.
    line = engine.analyse(child, NODE, root_moves=[child.parse_uci('b6d8')])
    assert line['nodes'] == 1 and not line['tbhits'], line
    if external:
        engine.configure({'SyzygyPath': '<empty>'})
    print('Native rook tables: capture transitions, options, claims, castling and fallback passed')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('syzygy', type=Path)
    p.add_argument('--engine', type=Path, default=Path('parallax'))
    p.add_argument('--count', type=int, default=1000)
    args = p.parse_args()
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=90) as e, \
            chess.syzygy.open_tablebase(str(args.syzygy)) as tables:
        modes(e, args.syzygy)
        counts = Counter()
        for i, b in enumerate(positions(args.count)):
            counts.update(verify_root(e, b, tables, i % 11 == 4))
        print('Native rook tables:', dict(counts))


if __name__ == '__main__':
    main()
