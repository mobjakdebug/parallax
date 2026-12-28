#pragma once

#include "board.hpp"

namespace parallax::kpk {

// After a pawn move the clock is fresh. Until then the shortest line to
// mate can depend on how much time is left to make the first pawn move.
// Each extra pair of plies buys the stronger king one more move. Equal
// curves share an index: 227 distinct curves on attack, 186 on defense.
struct PawnMates {
    using Curve = std::array<std::uint8_t,8>;
    std::uint8_t ids[24][2][64][64];
    Curve curves[2][256];

    int probe(int index, Color turn, int strong, int weak, int slack) const {
        if (slack < 0) return 0;
        auto id = ids[index][turn][strong][weak];
        return curves[turn][id][slack >= 14 ? 7 : slack/2];
    }
};
static_assert(sizeof(PawnMates) == 196*1024);

// The full build runs this in the table generator. The lightweight build
// can construct the same data on demand for a three-piece root.
const PawnMates& buildMates();
// Always ready in the embedded build. The lightweight engine prepares it
// only when the root and time budget make construction useful.
bool matesReady();
void prepareMates();

// The result is signed from the side to move. Zero denotes a draw.
int mateDistance(const Position& p);
int mateDistance(int pawn, int strong, int weak, Color turn, int remaining);

} // namespace parallax::kpk
