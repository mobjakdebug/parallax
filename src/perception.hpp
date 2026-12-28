#pragma once

#include "notice.hpp"
#include "search.hpp"

#include <span>

namespace parallax::human {

struct Reply {
    Move move;
    int score;         // root player's perspective
    float probability;
};

struct Observation {
    Move move{}, reply{};
    float prior = 0;   // logit from the first, search-free model
    int worst = 0;
    float mass = 0;
    // Gap between minimax and the expected worst of 1, 3, or 12 draws.
    std::array<float, 3> blindSpot{};
    // Expected gaps for product-weighted subsets of 3 or 6 distinct replies.
    std::array<float, 2> distinct{};
    std::array<float, 2> visibility{};
};

constexpr int Indicators = 15;
using Signals = std::array<float, Indicators>;
Signals signals(const Observation& obs, int best);
float dot(const Signals& x, const Signals& w);
void summarize(Observation& obs, std::span<Reply> replies, int terminal);
inline float horizon(int elo) { return std::clamp(2.f + (elo - 900)/300.f, 2.f, 8.f); }
std::vector<Observation> observe(const Game& game, const std::vector<Move>& moves, int elo);
void choose(Result& result, const Game& game, const Options& options,
            const std::vector<Observation>& observations, bool complete);
float surprise(const Position& p, Move last, Move reply);

} // namespace parallax::human
