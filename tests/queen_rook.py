"""Reversible queen versus rook histories with independently checked mate lengths."""


# Repeated positions can invalidate a shortest strategy even if the reported
# line itself would be legal. The sign indicates which side mates at the root.
# These cases restrict the root to a single move.
ROOK_DEFENSE = ('e6e5 d8d4 e5e6 d4d8 d2d5 d8g8 e6e7 g8g4 d5d1 c4b3 d1d6 b3c4 '
                'd6d1 c4b3 d1f1 g4g8 f1d1 g8d8 e7e6 b3b2')
QUEEN_HISTORY = ('c5c4 e5g3 h7h4 g3g7 h4h7 g7g3 h7h4 g3g7 h4h7 g7g8 h7f7 g8b8 f7f1 b8g8 '
                 'f1f7 g8b8 c4c5 b8e5 c5c4 e5e3 f7f1')
RESTRICTED = (
    ('8/8/4q3/6R1/8/8/2k5/5K2 w - - 30 1',
     'g5g6 e6e3 g6g5 e3e6 g5g7 c2c3 g7f7 e6e4 f7b7 e4e6 b7e7 e6e4 e7b7 e4e6 b7e7 '
     'e6e1 f1g2 e1a1 g2f3 a1e1 f3g2 e1e6 g2f2', 'e6g6', 47),
    ('8/3k4/1Q6/8/8/2K2r2/8/8 w - - 17 1',
     'c3c4 f3f4 c4c3 f4f3 c3d2 d7c8 b6c5 c8d8 c5d6 d8c8 d6c5 c8d8 c5d6 d8e8 '
     'd6c5 f3a3 d2e2 a3f3 e2d2 f3a3 d2e2 a3a6 e2d2 a6g6 c5c4 g6h6 c4a4 e8e7', 'a4f4', 55),
    ('8/8/4K3/3r2k1/8/8/5Q2/8 w - - 0 1',
     'f2b2 g5f4 b2f2 f4g5 f2b2 d5d6 e6e5 d6f6 b2c2 f6c6 c2b2 c6f6 b2c2 f6d6', 'e5e4', 51),
    ('5q2/R7/8/3k4/8/8/6K1/8 w - - 27 1',
     'a7a3 d5e5 a3a7 e5d5 a7a5 d5e6 a5a7 f8f6 a7a5 f6f8 a5a7 f8e7 g2h2 e6f7 a7a5 e7e1 '
     'h2g2 e1e7 g2h2 e7e1 a5a4 e1c3 a4c4 c3b2 h2h1 b2a1 h1h2 a1b2 h2h1 b2a1 h1h2 a1a6', 'c4f4', -50),
    ('8/8/8/4Q3/8/8/4K1k1/1r6 w - - 0 1',
     'e5d6 g2h3 d6e5 h3g2 e5d5 g2g3 d5d1 g3g2 d1h1 g2g3 h1d1 g3g2 '
     'd1h1 g2g3 h1g1 g3h3 g1c1 b1b6', 'c1g5', 49),
    ('3Q4/8/4k3/8/2K5/8/3r4/8 b - - 0 1', ROOK_DEFENSE, 'd1d6', -60),
    # With two extra reversible plies available, the third queen move
    # in the MultiPV fixture below also fits the root proof budget.
    ('8/7R/8/k1K1q3/8/8/8/8 w - - 24 1', QUEEN_HISTORY, 'e3e7', 65),
)


# The root clock is 65. Evaluate every legal move, including the three
# losing queen moves and the draw by repetition. Ordering among ties is
# covered separately by the restricted MultiPV cases below.
COMPLETE = (
    '8/8/3Q4/6r1/8/2K5/8/6k1 w - - 55 1',
    'c3b4 g1h1 b4c3 h1g1 c3b4 g5d5 d6d8 g1h2 b4c3 d5a5',
    {'d8a5': 13, 'd8c7': 15, 'd8h4': 31, 'c3d3': 33, 'c3d2': 35, 'c3d4': 35,
     'd8d6': 37, 'd8e7': 37, 'c3c2': 41, 'c3c4': 41, 'd8d7': 41, 'd8d2': 43,
     'd8b6': 43, 'd8f8': 43, 'd8b8': 51, 'c3b2': 0, 'c3b3': 0, 'c3b4': 0,
     'd8d1': 0, 'd8d3': 0, 'd8d4': 0, 'd8f6': 0, 'd8c8': 0, 'd8e8': 0,
     'd8g8': 0, 'd8h8': 0, 'd8a8': -32, 'd8d5': -30, 'd8g5': -30},
)


# FEN, history, searchmoves and the expected ordered first moves with signed
# plies to mate. Some roots deliberately request fewer lines than moves.
QUEEN_CHOICES = ('8/7R/8/k1K1q3/8/8/8/8 w - - 26 1', QUEEN_HISTORY)
ROOK_HISTORY = ('e4e2 a4a5 e2e7 a5a4 e7e1 a4a5 e1e7 b6b5 c4c3 b5b4 c3c2 b4b8 c2c3 b8b4 '
                'c3c2 b4b8 c2c3 b8f8')
MULTIPV = (
    # Four equally fast mates. The reversible history and all four complete
    # lines must fit in a single root proof, preserving generation order.
    ('3k3K/8/8/8/8/1R6/8/q7 w - - 8 1',
     'h8g8 a1a5 b3f3 a5a6 g8g7 a6a5 g7g8 a5a6 g8g7 a6a5 f3f7 a5c5 f7f6 c5a5 f6f7 a5c5 '
     'f7f6 c5a5 g7g6 d8d7 f6b6 d7d8 b6f6 d8d7 f6b6 d7d8 b6e6 a5a6 g6h5 a6c8 h5g6 c8a6 '
     'g6h5 a6c8 h5g6 c8b7 e6e3',
     'b7a8 b7c6 b7c7 d8c8', (('d8c8', 65), ('b7c6', 65), ('b7c7', 65), ('b7a8', 65))),
    (*QUEEN_CHOICES, 'e3e7 e3g5 a5a6', (('e3g5', 57), ('a5a6', 65))),
    ('8/2k5/4K3/3r4/1Q6/8/8/8 b - - 0 1',
     'd5d4 b4e7 c7c8 e7b7 c8d8 b7c6 d4d7 c6b7 d7d4 b7c6 d4d7 c6b7 d7d3 '
     'b7a6 d3d5 a6e2 d5d1 e2g4 d1d5 g4e2 d5d1 e2g4 d1d7',
     'e6f5 g4g2 g4g6 e6f6', (('e6f5', 45), ('e6f6', 45), ('g4g2', 47), ('g4g6', 47))),
    ('8/7Q/8/1K6/8/8/6k1/5r2 b - - 18 1',
     'f1f8 h7g6 g2f1 g6c6 f8b8 b5c4 b8a8 c4b5 a8b8 b5c4 b8a8 c6f3 f1e1 f3f8 '
     'a8a2 f8f3 a2a8 f3f8 a8a2 f8b8 e1d2 b8b2 d2e1 b2e5 e1d2 e5b2 d2e3',
     'b2f6 b2h8 b2b5', (('b2b5', 51), ('b2h8', 53))),
    ('8/8/1q6/8/k1K1R3/8/8/8 w - - 0 1', ROOK_HISTORY,
     'e7a7 e7e4 e7e3', (('e7e4', -60), ('e7e3', -58))),
)


# Exact scores here are for the fresh boards only. Restricting the queen to
# the omitted third move or tightening the rook's clock exhausts both budgets.
EXHAUSTED = (
    (*QUEEN_CHOICES, 'e3e7', 65),
    ('3Q4/8/4k3/8/2K5/8/3r4/8 b - - 28 1', ROOK_DEFENSE, 'd1d6', -64),
    ('8/8/1q6/8/k1K1R3/8/8/8 w - - 32 1', ROOK_HISTORY, 'e7e4', -66),
)
