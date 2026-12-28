#pragma once

#include "board.hpp"

namespace parallax::kpk {

// Exact win/draw and optimal distance to the next pawn move, in plies.
// Canonical coordinates: pawn moves north, on a–d, strong side is White.
int distance(int pawn, int strong, int weak, Color turn);
// Signed from the side to move; ignores the current halfmove counter.
int distance(const Position& p);
inline bool applies(const Position& p) {
    return p.population == 3 && p.byType[Pawn];
}
struct Coordinates {
    int pawn, strong, weak;
    Color turn;

    explicit Coordinates(const Position& p) {
        assert(applies(p));
        pawn = first(p.byType[Pawn]);
        Color owner = p.pieces(White,Pawn) ? White : Black;
        int flip = relative(owner,0) ^ (fileOf(pawn) < 4 ? 0 : 7);
        pawn ^= flip;
        strong = p.king(owner)^flip;
        weak = p.king(~owner)^flip;
        turn = Color(p.turn ^ owner);
    }
};
int score(const Position& p);

} // namespace parallax::kpk
