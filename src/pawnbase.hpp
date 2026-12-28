#pragma once

#include "search.hpp"

namespace parallax::pawnbase {

// One pawn and one other unit of the same color against a bare king.
// Positions with castling rights require a search until those rights expire.
inline bool ending(const Position& p) {
    return p.population == 4 && p.byType[Pawn] && !p.rights &&
           (!multiple(p.byColor[White]) || !multiple(p.byColor[Black]));
}
void prepare(const Position& p);
bool ready(const Position& p);
int score(const Position& p, int ply);
// The caller may forbid any cold table construction on a short clock.
// Return no result if an allowed move would require an unavailable table.
std::optional<Result> root(const Game& game, const std::vector<Move>& allowed, int lines, bool build);

// White owns the pawn and the companion. Return -1 for draws and illegal
// states, 0 for checkmate, or plies to the next pawn move, capture or mate.
int distance(Type unit, int pawn, int other, int strong, int weak, Color turn);

} // namespace parallax::pawnbase
