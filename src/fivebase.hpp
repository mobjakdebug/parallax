#pragma once

#include "search.hpp"

namespace parallax::five {

// Rook plus one pawn, knight, bishop, rook or queen against a rook. A
// single pawn cannot capture en passant, even if the FEN has a target.
inline bool applies(const Position& p) {
    return p.population == 5 && !p.rights && p.pieces(White,Rook) && p.pieces(Black,Rook);
}

#ifdef PARALLAX_FIVE
// Signed plies to a pawn move, capture, or mate. As in four::distance,
// zero denotes a draw and -127 denotes checkmate. This is the fresh-clock
// distance, with wins requiring over 100 plies to a reset treated as draws.
int distance(const Position& p);
int scoreAfterReset(const Position& p, int ply);
std::optional<Result> root(const Game&, const std::vector<Move>& allowed, int lines, bool detail);
#endif

} // namespace parallax::five
