"""Check threefold repetition in exact mates using python-chess game histories."""

import argparse
from pathlib import Path

import chess
import chess.engine

from queen_pawn import DEFENSES
from queen_rook import COMPLETE, EXHAUSTED, MULTIPV, RESTRICTED


QUEEN_DRAW = ('8/6Q1/8/8/7k/8/8/5K2 w - - 60 1',
              'g7h7 h4g4 h7g7 g4h4 g7h7 h4g4 h7g7')
QUEEN_LONGER = ('8/k7/1Q1K4/8/8/8/8/8 b - - 0 1',
                'a7a8 b6b3 a8a7 b3b6 a7a8 b6b3 a8a7 b3g8 a7b7')
QUEEN_RECOVERED = ('8/8/2K5/8/5k2/8/Q7/8 w - - 0 1',
                   'c6d7 f4g4 d7c6 g4f4 a2d2 f4f3 d2c2 f3e3')
MINORS_LONGER = ('7B/8/8/6N1/k1K5/8/8/8 w - - 0 1',
                 'h8c3 a4a3 c3h8 a3a4 h8c3 a4a3 c4c5')
MINORS_RECOVERED = ('N7/B7/6K1/8/6k1/8/8/8 b - - 0 1',
                    'g4h4 a7b8 h4g4 b8a7')
QUEEN_RESET = ('8/8/2K5/8/5Nk1/8/Q7/8 b - - 0 1',
               'g4h4 c6d7 h4g4 d7c6 g4f4 ' + QUEEN_RECOVERED[1])
MINORS_RESET = ('NB6/r7/6K1/8/6k1/8/8/8 w - - 0 1',
                'g6h6 g4h4 h6g6 h4g4 b8a7 ' + MINORS_RECOVERED[1])
EP_RESET = ('3k4/7p/8/6P1/K7/8/8/8 b - - 0 1',
            'd8c8 a4b4 c8d8 b4a4 h7h5')
BISHOP_CLOCK = ('k7/8/PK6/8/8/8/2B5/8 b - - 90 1',
                'a8b8 b6c6 b8a8 c6b6 a8b8 b6c6 b8a8')
ROOK_LONGER = ('8/7k/8/8/8/8/6K1/5r2 w - - 55 1',
               'g2h3 f1d1 h3g2 d1f1 g2h3 f1c1 h3g4')
ROOK_PAWN = ('8/8/8/7p/7R/8/2K2k2/8 w - - 55 1',
             'c2d2 f2g2 d2c2 g2f2 h4b4 f2g2')
PAWN_PROMOTION = ('k5B1/2KP4/8/8/8/8/8/8 w - - 0 1',
                  'c7b6 a8b8 b6c6 b8a8 c6b6 a8b8 b6c6 b8a8')
QUEEN_DEEP = ('2Q5/6K1/8/8/4k3/4r3/8/8 w - - 0 1',
              'c8c5 e3a3 c5c8 a3e3 c8c5 e3a3 c5c8 a3a5')
ROOK_DEEP = ('2K5/8/8/7k/8/8/R3q3/8 w - - 0 1',
             'a2d2 e2b5 c8d8 b5b6 d8d7 b6b5 d7d8 b5e2 d8c8 e2e8')
PROMOTION_DRAW = ('8/P4K2/1B1k4/8/8/8/8/8 b - - 0 57',
                  'd6c6 b6f2 c6b7 f7e8 b7a8 e8e7 a8b7 e7e6 b7a8 e6d5 a8b7 d5c4 '
                  'b7a8 c4b5 a8b7 f2b6 b7a8 b5a5 a8b7 a5b5 b7a8 b5c5 a8b7')


def history(fen, moves):
    board = chess.Board(fen)
    assert board.is_valid(), fen
    for move in moves.split():
        board.push_uci(move)
        assert not board.is_repetition(3), board.fen()
    return board


def replay(board, pv):
    """Replay up to a terminal position with the original history intact."""
    q = board.copy()
    for move in pv:
        assert not (q.is_repetition(3) or q.halfmove_clock >= 100), (q.fen(), pv)
        assert move in q.legal_moves, (q.fen(), move, pv)
        q.push(move)
    return q


def check_mate(board, line, plies):
    """Signed plies are positive for a win by the root side."""
    assert plies % 2 == (plies > 0), plies
    expected = ((abs(plies) + 1) // 2) * (1 if plies > 0 else -1)
    assert line['score'].relative.mate() == expected, (board.fen(), plies, line)
    assert len(line['pv']) == abs(plies), (board.fen(), plies, line)
    assert replay(board, line['pv']).is_checkmate(), (board.fen(), line)
    assert not (line.get('lowerbound') or line.get('upperbound')), line


def check_draw(line):
    assert line['score'].relative.score() == 0 and len(line['pv']) == 1, line
    assert not (line.get('lowerbound') or line.get('upperbound')), line


def table_line(engine, board, plies, move=None, mate=None):
    roots = [board.parse_uci(move)] if move else None
    line = engine.analyse(board, chess.engine.Limit(nodes=1, mate=mate), root_moves=roots)
    assert line['nodes'] == 0 and line['tbhits'] == 1, (board.fen(), line)
    if roots:
        assert line['pv'][:1] == roots, line
    if plies:
        check_mate(board, line, plies)
    else:
        check_draw(line)
    return line


def table_moves(engine, board, expected):
    legal = {m.uci() for m in board.legal_moves}
    assert set(expected) == legal, (board.fen(), legal, expected)
    lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=len(legal))
    assert len(lines) == len(legal), (board.fen(), lines)
    assert {line['pv'][0].uci() for line in lines} == legal, (board.fen(), lines)
    last = 1000
    for line in lines:
        assert line['nodes'] == 0 and line['tbhits'] == 1, (board.fen(), line)
        plies = expected[line['pv'][0].uci()]
        if plies:
            check_mate(board, line, plies)
        else:
            check_draw(line)
        rank = (1000-plies if plies > 0 else -1000-plies) if plies else 0
        assert rank <= last, (board.fen(), lines)
        last = rank
    return lines


def fallback(engine, board, move, fresh_plies):
    table_line(engine, board.copy(stack=False), fresh_plies, move)
    root = board.parse_uci(move)
    assert not replay(board, [root]).is_repetition(3), board.fen()
    # One node visits just the restricted child. A history-free evaluation
    # would announce a mate at the root, or from that child. With both proof
    # budgets exhausted, only a legal ordinary search evaluation is usable.
    line = engine.analyse(board, chess.engine.Limit(nodes=1), root_moves=[root], game=object())
    assert line['nodes'] == 1 and line['tbhits'] == 0, (board.fen(), line)
    assert line['pv'] == [root] and not line['score'].relative.is_mate(), line
    assert line['score'].relative.score() * fresh_plies > 0, line
    assert not (line.get('lowerbound') or line.get('upperbound')), line
    # In particular, a known material class must not cause an early return
    # when the exact solver could not evaluate the history.
    line = engine.analyse(board, chess.engine.Limit(depth=3), root_moves=[root], game=object())
    assert line['depth'] == 3 and line['nodes'] > 1, (board.fen(), line)
    assert line['pv'][0] == root, line
    replay(board, line['pv'])


def queen_endings(engine):
    # North–Velvet rematch, round 7, after 113.Ke5+. Only ...Ke3 still
    # wins. Two extra reversible plies lengthen the mate, three draw it.
    board = chess.Board('8/8/8/3RK3/1q6/8/3k4/8 b - - 55 113')
    scores = {m.uci(): 0 for m in board.legal_moves}
    for clock, distance in ((55, 55), (57, 59), (58, 0)):
        board.halfmove_clock = clock
        table_moves(engine, board, dict(scores, d2e3=distance, b4d4=-18))

    for fen, moves, move, fresh, restricted in DEFENSES:
        board = history(fen, moves)
        table_line(engine, board.copy(stack=False), fresh)
        defense = table_line(engine, board, 0, move if restricted else None)
        assert defense['pv'] == [board.parse_uci(move)], (board.fen(), defense)
        assert not replay(board, defense['pv']).is_repetition(3)
    for fen, moves, move, plies in RESTRICTED:
        table_line(engine, history(fen, moves), plies, move)
    fen, moves, expected = COMPLETE
    table_moves(engine, history(fen, moves), expected)
    for fen, moves, allowed, ranked in MULTIPV:
        board = history(fen, moves)
        roots = [board.parse_uci(m) for m in allowed.split()]
        lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=len(ranked), root_moves=roots)
        for line, (move, plies) in zip(lines, ranked, strict=True):
            assert line['nodes'] == 0 and line['tbhits'] == 1 and line['pv'][0].uci() == move, line
            check_mate(board, line, plies)
    for fen, moves, move, fresh in EXHAUSTED:
        fallback(engine, history(fen, moves), move, fresh)


def verify(exe):
    with chess.engine.SimpleEngine.popen_uci(str(exe), timeout=20) as engine:
        # North–Velvet, 8,000 nodes, round 40. Kc2 and Kc3 mate exactly
        # at halfmove 100; the played 134.Ra4 gives up the win.
        board = chess.Board('8/8/8/8/6R1/4k3/1K6/8 w - - 79 134')
        draws = {m.uci(): 0 for m in board.legal_moves}
        table_moves(engine, board, dict(draws, b2c2=21, b2c3=21))
        board.halfmove_clock += 1
        table_moves(engine, board, draws)

        board = history(*QUEEN_DRAW)
        fresh = board.copy(stack=False)
        off_pv = table_line(engine, fresh, -14)['pv']
        assert replay(board, off_pv).is_checkmate(), (board.fen(), off_pv)
        defense = board.parse_uci('g4h4')
        assert defense != off_pv[0] and replay(board, [defense]).is_repetition(3)
        scores = {'g4f4': -14, 'g4f5': -12, 'g4f3': -8, 'g4h4': -6, 'g4h5': -6, 'g4h3': -4}
        table_moves(engine, fresh, scores)
        lines = table_moves(engine, board, dict(scores, g4h4=0))
        assert lines[0]['pv'] == [defense], lines
        table_line(engine, board, 0, 'g4h4', mate=8)

        board = history(*QUEEN_LONGER)
        fresh = board.copy(stack=False)
        fastest = table_line(engine, fresh, 5)['pv']
        assert replay(board, fastest).is_checkmate(), (board.fen(), fastest)
        line = table_line(engine, board, 7, mate=4)
        assert line['pv'][0] != fastest[0], line
        table_line(engine, board, 7, 'd6c5')

        board = history(*MINORS_LONGER)
        table_moves(engine, board.copy(stack=False), {'a3a2': -22, 'a3b3': -22, 'a3a4': -20})
        table_moves(engine, board, {'a3a2': -22, 'a3b3': -22, 'a3a4': -24})
        table_line(engine, board, -24, 'a3a4', mate=12)

        # The old proof revisited too many branches to finish either line.
        # Keep the restricted root even when a faster win is available.
        for short, long, plies, move in ((QUEEN_RECOVERED, QUEEN_RESET, 15, 'c2c5'),
                                         (MINORS_RECOVERED, MINORS_RESET, -58, 'g4f4')):
            # The longer histories have a second occurrence before the
            # capture into the table. Only the suffix can affect this proof.
            a, b = history(*short), history(*long)
            assert a.fen().rsplit(' ', 1)[0] == b.fen().rsplit(' ', 1)[0]
            before = table_line(engine, a, plies, move)
            after = table_line(engine, b, plies, move)
            assert before['pv'] == after['pv'], (before, after)
        board = history(*ROOK_LONGER)
        table_line(engine, board.copy(stack=False), 19)
        table_line(engine, board, 21, mate=11)

        board = history(*BISHOP_CLOCK)
        # The lightweight build has a progress-only solver for this material.
        fresh = board.copy(stack=False)
        line = engine.analyse(fresh, chess.engine.Limit(nodes=1))
        if line['score'].relative.is_mate():
            scores = {m.uci(): 0 for m in board.legal_moves}
            table_moves(engine, fresh, dict(scores, c6b6=11))
            table_moves(engine, board, scores)
            assert replay(board, [board.parse_uci('c6b6')]).is_repetition(3)

            board = history(*EP_RESET)
            assert board.has_legal_en_passant() and not board.halfmove_clock
            # Gaviota gives the newly reached KPK a 20-ply mate.
            table_line(engine, board, 21, 'g5h6')
            board.push_uci('g5h6')
            table_line(engine, board, -20)

            board = history(*ROOK_PAWN)
            table_line(engine, board.copy(stack=False), 25)
            table_line(engine, board, 33)
            board = history(*PAWN_PROMOTION)
            table_line(engine, board.copy(stack=False), 3)
            lines = engine.analyse(board, chess.engine.Limit(nodes=1), multipv=3)
            # Partial rankings must retain promotion and generation order
            # when three moves tie after allowing for all drawing replies.
            assert [v['pv'][0].uci() for v in lines] == ['d7d8q', 'd7d8r', 'g8a2'], lines
            for v in lines:
                assert v['nodes'] == 0 and v['tbhits'] == 1, v
                check_mate(board, v, 5)
            # Three king moves give the defender four losing replies out of
            # five. The original single-PV swap and stable MultiPV sort break
            # this tie differently. Proof order must preserve both choices.
            board = history(*PROMOTION_DRAW)
            for q in (board, board.copy(stack=False)):
                assert table_line(engine, q, 0)['pv'][0].uci() == 'c5c4'
                draws = engine.analyse(q, chess.engine.Limit(nodes=1), multipv=3)
                assert [v['pv'][0].uci() for v in draws] == ['c5b4', 'a7a8q', 'a7a8r'], draws
                for v in draws:
                    assert v['nodes'] == 0 and v['tbhits'] == 1, v
                    check_draw(v)
            # The reverse proof recovers these formerly exhausted lines.
            table_line(engine, history(*QUEEN_DEEP), 65, 'g7g8')
            table_line(engine, history(*ROOK_DEEP), -54, 'c8c7')
            queen_endings(engine)
    print('Native mates: off-PV repetition, longer proofs, MultiPV and root/interior fallback passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, default=Path('parallax'))
    verify(parser.parse_args().engine.resolve())
