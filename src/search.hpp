#pragma once

#include "board.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace parallax {

inline constexpr int Infinity = 32000, Mate = 31000, MaxPly = 128;
inline bool mateScore(int score) { return score >= Mate - MaxPly || score <= -Mate + MaxPly; }
inline int mateDistance(int score) {
    return score > 0 ? (Mate - score + 1) / 2 : -(Mate + score + 1) / 2;
}

struct Options {
    int threads = 1, multiPV = 1, overhead = 10;
    int elo = 1500;
    unsigned seed = 1;
    bool limitStrength = false, neural = true, perspective = true, explain = false, ownBook = true, ponder = false;
    bool nativeFour = true;
#ifdef PARALLAX_FIVE
    bool nativeFive = true;
#endif
};

struct Limits {
    int depth = 0, mate = 0;
    std::uint64_t nodes = 0;
    std::int64_t moveTime = -1, time[2] = {-1, -1}, inc[2] = {0, 0};
    int movesToGo = 0;
    bool infinite = false;
    // Set by the protocol while thinking on the opponent's time. The flag
    // outlives the worker pool and can only transition from true to false.
    const std::atomic<bool>* pondering = nullptr;
    std::optional<std::vector<Move>> rootMoves;
};

struct Line {
    int score = 0;
    std::vector<Move> pv;
    int previousScore = 0;
    // A completed narrow-window probe can establish a better move before
    // there is time to determine its exact evaluation and continuation.
    bool lowerBound = false;
};

struct Choice {
    Move move{}, reply{};
    double probability = 0, prior = 0, replyMass = 0, hiddenCost = 0;
    int score = 0;
    float logit = 0;
    std::array<float, 3> gaps{};
    std::array<float, 2> distinct{};
    std::array<float, 2> visibility{};
    std::array<float, 4> features{};
    float bonus = 0;
};

struct Result {
    Move best{};
    int bookDepth = 0;
    bool scanned = false;
    int depth = 0, selective = 0, hashfull = 0;
    std::uint64_t nodes = 0, ms = 0, tbHits = 0;
    std::vector<Line> lines;
    std::vector<Choice> choices;
    std::uint64_t nps() const { return nodes * 1000 / (ms ? ms : 1); }
};

using Report = std::function<void(const Result&)>;

class Engine {
public:
    explicit Engine(unsigned hashMB = 32);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    void resize(unsigned hashMB);
    void clear();
    Result search(const Game& game, const Limits& limits, const Options& opts,
                  std::atomic<bool>& stop, const Report& report = {});
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace parallax
