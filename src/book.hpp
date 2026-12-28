#pragma once

#include "board.hpp"

namespace parallax::book {

struct Frequency {
    std::uint16_t raw;
    std::uint8_t rate[3];
};
struct Entry {
    Bits key;
    std::uint16_t raw;
    std::int16_t score;
    std::uint8_t depth;
    Frequency human[4];
};
const Entry* probe(const Position& p);
void blend(const Position& p, int elo, const Move* moves, float* probabilities, int n);

} // namespace parallax::book
