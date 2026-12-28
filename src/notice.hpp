#pragma once

#include "board.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace parallax::notice {

// A cheap model of which moves a player considers before doing any tree
// search. Kept separate from the second pass so it can also model replies.
constexpr int Dense = 48;
constexpr int Locations = 6 * 64;
constexpr int N = Dense + 2 * Locations + 6 * 6;
using Weights = std::array<float, N>;

struct Context {
    const Position& p;
    Move last;
    Bits hazards, threatened;
    bool opening;
    int count;
    Context(const Position& pos, Move prev);
};

struct Features {
    std::int8_t x[Dense];
    std::uint16_t to, combination;
    bool book;
    Features(const Context& ctx, Move m);
    Features(const Context& ctx, Move m, const Position& child);
    float score(const Weights& w) const {
        float result = 0;
        for (int i = 0; i < Dense; ++i) result += w[i]*x[i];
        result += w[to] + w[combination];
        if (book) result += w[to + Locations];
        return result;
    }
    void add(Weights& grad, float g) const {
        for (int i = 0; i < Dense; ++i) grad[i] += g*x[i];
        grad[to] += g;
        grad[combination] += g;
        if (book) grad[to + Locations] += g;
    }
};

inline float level(int elo) { return std::clamp((elo - 600) / 1800.f, -.1111f, 1.2222f); }
template<class T>
inline T interpolate(const T& a, const T& b, float t) {
    T result;
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = a[i] + t*(b[i]-a[i]);
    return result;
}

// Returns the log normalizer, leaving normalized probabilities in place.
inline float softmax(float* logits, int n) {
    if (n == 0) return 0;
    float high = *std::max_element(logits, logits + n), sum = 0;
    for (int i = 0; i < n; ++i) sum += (logits[i] = std::exp(logits[i] - high));
    for (int i = 0; i < n; ++i) logits[i] /= sum;
    return high + std::log(sum);
}

Weights weights(int elo);
void logits(const Context& context, const MoveList& moves, const Weights& w, float* result);

} // namespace parallax::notice
