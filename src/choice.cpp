#include "perception.hpp"
#include "book.hpp"

#include <random>

namespace parallax::human {
namespace {

Signals coefficients(int elo) {
    static constexpr Signals learned[] = {
#include "choice.inc"
    };
    return notice::interpolate(learned[0], learned[1], notice::level(elo));
}

// The same conditional model is used at every setting. Interpolating both
// its calibration and the final ply avoids jumps at integer search depths.
std::array<float, 4> calibration(int elo) {
    static constexpr std::array<float, 4> knots[] = {
#include "calibration.inc"
    };
    static_assert(std::size(knots) == 8);
    float pos = (elo-600) / 300.f;
    int i = std::clamp(int(pos), 0, 6);
    return notice::interpolate(knots[i], knots[i+1], pos-i);
}

} // namespace

void choose(Result& result, const Game& game, const Options& options,
            const std::vector<Observation>& observations, bool complete) {
    const int n = int(observations.size());
    if (!n) return;
    float scores[256], priors[256];
    const auto weights = coefficients(options.elo);
    const auto coef = calibration(options.elo);
    const int best = std::max_element(observations.begin(), observations.end(),
        [](const auto& a, const auto& b) { return a.worst < b.worst; })->worst;
    const bool searched = result.depth > 0;
    const float newest = result.depth <= 2 ? 1.f : std::clamp(horizon(options.elo)-result.depth+1, 0.f, 1.f);
    auto valueOf = [newest](const Line& l) {
        if (mateScore(l.score) || mateScore(l.previousScore)) return float(l.score);
        return newest*l.score + (1-newest)*l.previousScore;
    };
    float bestValue = -Infinity;
    for (const auto& l : result.lines) bestValue = std::max(bestValue, valueOf(l));
    for (int i = 0; i < n; ++i) {
        const auto& obs = observations[i];
        priors[i] = obs.prior;
        auto x = signals(obs, best);
        if (!options.perspective) std::fill(x.begin()+8, x.end(), 0.f);
        float model = complete ? dot(x, weights) : obs.prior;
        Choice c;
        c.move = obs.move;
        c.logit = obs.prior;
        if (complete) {
            c.reply = obs.reply;
            c.replyMass = obs.mass;
            c.hiddenCost = obs.blindSpot[1];
            c.gaps = obs.blindSpot;
            c.distinct = obs.distinct;
            c.visibility = obs.visibility;
            c.score = obs.worst;
        }
        float loss = 0;
        for (const auto& line : result.lines) if (!line.pv.empty() && line.pv[0] == obs.move) {
            c.score = line.score;
            if (searched) loss = (bestValue - valueOf(line))/100.f;
            break;
        }
        c.features = {model, obs.prior, -std::min(1.5f, loss), -std::clamp(loss-1.5f, 0.f, 4.5f)};
        if (c.score == Mate-1) c.bonus = std::clamp((options.elo-1400)/200.f, 0.f, 7.f);
        if (c.score <= 2-Mate && bestValue > 2-Mate) c.bonus -= std::clamp((options.elo-1400)/350.f, 0.f, 4.f);
        scores[i] = c.bonus;
        if (!complete) {
            // A time-limited fallback uses only comparable finished scores.
            float attention = std::clamp((options.elo-400)/2400.f, 0.f, 1.f);
            scores[i] += (.82f+.18f*attention)*obs.prior - (.3f+1.6f*attention)*std::min(loss, 5.f);
        } else for (int j = 0; j < 4; ++j) scores[i] += c.features[j]*coef[j];
        result.choices.push_back(c);
    }
    notice::softmax(scores, n);
    notice::softmax(priors, n);
    if (options.ownBook) {
        Move moves[256];
        for (int i = 0; i < n; ++i) moves[i] = observations[i].move;
        book::blend(game.pos, options.elo, moves, scores, n);
    }
    for (int i = 0; i < n; ++i) {
        result.choices[i].probability = scores[i];
        result.choices[i].prior = priors[i];
    }
    // Position-keyed randomness is reproducible, even when the GUI requests
    // multiple analyses of earlier positions in the middle of a game.
    std::mt19937_64 rng(game.pos.key ^ (std::uint64_t(options.seed) * 0x9e3779b97f4a7c15ULL));
    double u = (rng() >> 11) * 0x1.0p-53;
    for (int i = 0; i < n; ++i) {
        u -= scores[i];
        if (u < 0 || i == n-1) { result.best = observations[i].move; break; }
    }
    std::stable_sort(result.choices.begin(), result.choices.end(), [](const Choice& a, const Choice& b) {
        return a.probability > b.probability;
    });
}
} // namespace parallax::human
