#pragma once

#include "notice.hpp"

namespace parallax::intent {

// A choice is a change in relationships between pieces. Encode newly
// attacked, released and defended squares with the board seen by the mover.
// This representation is also computed for the opponent after a candidate.
constexpr int Width = 48;
constexpr int Hidden = 24;
constexpr int Dense = notice::Dense + 48;
constexpr int Origin = Dense;
constexpr int Destination = Origin + 384;
constexpr int Route = Destination + 384;
constexpr int Capture = Route + 4096;
constexpr int Last = Capture + 36;
constexpr int Kind = Last + 65;
constexpr int Inputs = Kind + 6;
constexpr int Locations = 6;
constexpr int Channels = 6;
using Vector = std::array<float,Width>;
using Mid = std::array<float,Hidden>;
using Coefficients = std::array<float,Channels>;

// Store only the relative positions and discrete attributes. Training
// reuses features many times without needing the original game in memory.
struct Features {
    std::int8_t x[Dense];
    std::uint16_t index[Locations];
    Features(const notice::Context& context, Move m);
};

struct Network {
    Vector embedding[Inputs];
    Vector projection[Hidden];
    Mid offset;
    Mid output[Channels];
};

struct Forward {
    Vector a;
    Mid b;
    float compute(const Network& w, const Features& f, const Mid& output);
};

Coefficients condition(const Position& p, int rating);
Mid combine(const Network& w, const Coefficients& mix);
void logits(const notice::Context& context, const MoveList& moves, int rating, float* scores);

} // namespace parallax::intent
