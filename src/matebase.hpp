#pragma once

#include "board.hpp"

namespace parallax::matebase {

// Coordinates always use the side with the pieces as White. The one-piece
// bases are small enough to create on first use. A two-minor base is only
// built on request; a short search never has to wait for its construction.
bool minorEnding(const Position& p);
void prepare(const Position& p);
bool ready(const Position& p);
inline bool applies(const Position& p) {
    return (p.population == 3 && (p.byType[Rook] | p.byType[Queen]) && !p.rights) ||
           (p.population == 4 && minorEnding(p) && ready(p));
}
// Plies to mate under best play; -1 means drawn or illegal. Mate is zero.
int distance(Type t, int slider, int strong, int weak, Color turn);
int minorDistance(int bishops, int firstPiece, int secondPiece, int strong, int weak, Color turn);
int score(const Position& p, int ply);

} // namespace parallax::matebase
