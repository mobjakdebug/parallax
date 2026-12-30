#pragma once

#include "board.hpp"

namespace parallax::playnet {

// Full-strength value model. The rating model has its own, smaller network
// and calibration (network.hpp). Both views use the same piece-square rows.
constexpr int Width = 1024;
constexpr int Inputs = 4 * 12 * 64;
using Row = std::array<std::int16_t, Width>;
extern const Row weights[];

struct alignas(64) Accumulator {
    Row sum[2];
    void init(const Position& p);
    void update(const Accumulator& parent, const Position& p, Move m, const Position& child);
    int score(const Position& p) const;
};

} // namespace parallax::playnet
