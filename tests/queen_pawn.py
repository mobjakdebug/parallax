"""Independently check five drawing defenses against a queen.

The defending king can stay close to its pawn. Build a graph using only
python-chess and the external tables. Every queen-side attack must have a
safe continuation. One reply suffices on the pawn side. A cycle that never
resets the clock is safe even if no earlier claim is taken.
"""
from collections import Counter

import chess


# Starting board, reversible history, selected move, signed fresh mate in
# plies, and whether only that move was requested at the root.
DEFENSES = (
    ('Q7/8/2K5/8/8/8/4k1p1/8 w - - 0 67',
     'a8a2 e2f1 a2c4 f1f2 c4d4 f2f1 d4d3 f1f2 d3d2 f2f1 d2f4 f1e2 f4h2 e2f2 h2h4 f2f1 '
     'h4f4 f1e2 f4d4 e2f1 d4d3 f1f2 d3f5 f2e2 f5e4 e2f2 e4c2 f2f1 c2d1 f1f2 d1d2 f2f1',
     'd2d5', 25, False),
    ('6K1/6P1/8/7q/k7/8/8/8 w - - 0 52',
     'g8f8 h5f5 f8e7 f5g5 e7f7 g5d5 f7f8 d5a8 f8f7 a8b7 f7f8 b7c8 f8f7 c8d7 '
     'f7f8 d7f5 f8e7 f5e5 e7f7 e5c7 f7f8 c7d8 f8f7 d8d5 f7f8', 'd5d1', 31, False),
    ('8/6PK/8/8/8/1k6/8/q7 b - - 0 50',
     'a1h1 h7g8 b3c4 g8f7 h1f3 f7e7 f3e4 e7f7 e4f5 f7e7 f5e5 e7f7 e5f5 f7e7 f5g5 e7f7 '
     'g5h5 f7f8 h5h6 f8f7 h6h7 f7f8 h7h6', 'f8f7', -20, False),
    ('Q7/1K6/8/8/8/5k2/6p1/8 w - - 0 51',
     'a8f8 f3e2 f8e7 e2f1 e7f6 f1g1 b7c6 g1h1 f6h4 h1g1 c6d5 g1f1 h4f4 f1e1 '
     'f4c1 e1f2 c1d2 f2f1 d2f4 f1e1 f4g3 e1f1 g3d3 f1f2 d3d2 f2f1', 'd2g5', 17, False),
    ('K7/1P6/5q2/8/8/8/8/5k2 b - - 0 1',
     'f6d6 a8a7 d6f6 a7a8 f6a6 a8b8 a6b6 b8c8 b6g6 c8b8 g6b6 b8c8 b6g6 c8c7',
     'g6f7', 43, True),
)


def key(board):
    assert not board.castling_rights and not board.has_legal_en_passant()
    return board.board_fen(), board.turn


def certify(board, selected, fresh, restricted, dtm, syzygy):
    counts = Counter()
    past = board.root()
    counts[key(past)] += 1
    for move in board.move_stack:
        assert not past.is_irreversible(move) and not past.is_game_over()
        past.push(move)
        counts[key(past)] += 1
    assert max(counts.values()) == 2 and past.fen() == board.fen()
    assert dtm.probe_dtm(board) == fresh and board.halfmove_clock + abs(fresh) <= 100
    attacker = board.turn if fresh > 0 else not board.turn
    assert board.pieces(chess.QUEEN, attacker) and board.pieces(chess.PAWN, not attacker)
    anchor = board.king(attacker)
    pawn = chess.lsb(board.pawns)
    child = board.copy(stack=False)
    child.push_uci(selected)
    assert counts[key(child)] < 2  # none of these moves claims a draw immediately
    if board.turn == attacker:
        # The actual choice must also avoid a loss. Extra claims cannot
        # give either side a win it lacks on a fresh board.
        assert syzygy.probe_wdl(child) <= 0

    start, safe, escape = object(), object(), object()
    pending = [(start, board.copy(stack=False))]
    edges = {}
    while pending:
        node, b = pending.pop()
        if node in edges:
            continue
        moves = list(b.legal_moves)
        assert moves
        if node is start and (restricted or b.turn != attacker):
            moves = [b.parse_uci(selected)]
        successors = set()
        for move in moves:
            q = b.copy(stack=False)
            q.push(move)
            target = key(q)
            wdl = syzygy.probe_wdl(q) * (1 if q.turn == attacker else -1)
            if wdl <= 0 or (q.halfmove_clock and counts[target] == 2):
                successors.add(safe)
            elif (not q.halfmove_clock or q.is_checkmate() or q.king(attacker) != anchor or
                  chess.square_distance(q.king(not attacker), pawn) > 2):
                # Treat any winning exit from the region as a failed defense.
                successors.add(escape)
            else:
                successors.add(target)
                pending.append((target, q))
        edges[node] = b.turn == attacker, successors

    # Greatest set of positions the defender can keep closed. Exits to a
    # table draw or a third occurrence are always available as terminal draws.
    live = set(edges) | {safe}
    while True:
        lost = {node for node, (attack, replies) in edges.items() if node in live and
                (not replies <= live if attack else replies.isdisjoint(live))}
        if not lost:
            break
        live -= lost
    assert start in live, (board.fen(), selected)
    return len(edges), len(live) - 1
