#pragma once

#include "board.hpp"
#include "pawnmate.hpp"

namespace parallax::endgame {

// The innermost index selects the defending king. A zero byte denotes a
// draw or illegal state in both the distance arrays and the curve indices.
struct ThreeData {
    std::uint8_t pawns[24][2][64][64];
    std::uint8_t majors[2][10][2][64][64]; // rook, queen; mate distance + 1
    kpk::PawnMates pawnMates;

    static int pawnIndex(int p) { return (rankOf(p)-1)*4 + fileOf(p); }
};
static_assert(sizeof(ThreeData) == 548*1024);

#ifdef PARALLAX_FOUR
extern "C" const ThreeData parallax_three;
#endif

} // namespace parallax::endgame
