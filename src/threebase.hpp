#pragma once

#include "search.hpp"

namespace parallax::endgame { struct ProofBudget; }

namespace parallax::three {

// Mate scores use the current halfmove count. Pawn distance to a zeroing
// move is available as a fallback when the lightweight mate table is cold.
int score(const Position& p, int ply);
// One optimal move in an already proven mate, before repetition checks.
Move step(const Position& p, int plies);
std::optional<Result> root(const Game& game, const std::vector<Move>& allowed, int lines, endgame::ProofBudget&);

} // namespace parallax::three
