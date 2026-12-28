#pragma once

#include "search.hpp"

namespace parallax::endgame { struct ProofBudget; }

namespace parallax::four {

// These tables have no castling dimension. A legal en passant capture is
// resolved separately, as it always leaves a three-piece pawn ending.
inline bool applies(const Position& p) { return p.population == 4 && !p.rights; }

#ifdef PARALLAX_FOUR
// Signed plies to a pawn move, capture or checkmate, from the side to move.
// This raw distance ignores the halfmove counter; zero means a draw, -127
// means already checkmated. Use score for the actual fifty-move deadline.
int distance(const Position& p);
// Exact mate score at the current clock, adjusted for ply from the root.
int score(const Position& p, int ply);
std::optional<Result> root(const Game&, const std::vector<Move>& allowed, int lines, bool practical, endgame::ProofBudget&);
#endif

} // namespace parallax::four
