#include "perception.hpp"
#include "intent.hpp"

namespace parallax::notice {
Weights weights(int elo) {
    static constexpr Weights learned[] = {
#include "notice.inc"
    };
    return interpolate(learned[0], learned[1], level(elo));
}
} // namespace parallax::notice

namespace parallax::human {

std::vector<Observation> observe(const Game& game, const std::vector<Move>& moves, int elo) {
    notice::Context context(game.pos, game.last);
    MoveList list;
    for (Move m : moves) list.add(m);
    float logits[256];
    intent::logits(context,list,elo,logits);
    std::vector<Observation> result;
    result.reserve(moves.size());
    for (int i = 0; i < list.n; ++i) {
        Observation obs;
        obs.move = list[i];
        obs.prior = logits[i];
        result.push_back(obs);
    }
    return result;
}

// For sorted reply values v[0] <= ... <= v[n-1], the chance that the
// minimum of k independent looks is >= v[i] equals the remaining mass^k.
// Integrating these survival probabilities gives E[min] without sampling.
// Cap the range so a line where the opponent can hang their queen does not
// dominate a whole position, and group near-ties for the visibility report.
void summarize(Observation& obs, std::span<Reply> replies, int terminal) {
    obs.worst = terminal;
    obs.mass = replies.empty() ? 1 : 0;
    obs.blindSpot.fill(0);
    obs.distinct.fill(0);
    obs.visibility.fill(1);
    obs.reply = {};
    if (replies.empty()) return;
    std::sort(replies.begin(), replies.end(), [](const Reply& a, const Reply& b) {
        return a.score != b.score ? a.score < b.score : a.probability > b.probability;
    });
    obs.worst = replies.front().score;
    obs.reply = replies.front().move;
    float survival = 1, last = 0;
    for (const auto& r : replies) {
        if (r.score <= obs.worst + 55) obs.mass += r.probability;
        float gap = std::min(600, r.score - obs.worst);
        float s3 = survival * survival * survival, s6 = s3 * s3;
        obs.blindSpot[0] += (gap - last) * survival;
        obs.blindSpot[1] += (gap - last) * s3;
        obs.blindSpot[2] += (gap - last) * s6 * s6;
        last = gap;
        survival = std::max(0.f, survival - r.probability);
        if (gap == 600) break;
    }
    obs.mass = std::clamp(obs.mass, 0.f, 1.f);

    // A player can also deliberately look for different replies. Assign a
    // subset of k distinct replies weight proportional to the product of
    // their priors. Its minimum clears a threshold iff every choice is in
    // the surviving suffix. Each suffix weight is a coefficient of the
    // polynomial product (1 + p_i z); accumulate these in reverse order.
    // This needs O(k) state and never subtracts nearly equal probabilities.
    double e[7]{1.0}, integral[2]{}, miss[2]{};
    for (int i = int(replies.size())-1; i >= 0; --i) {
        for (int k = 6; k > 0; --k) e[k] += replies[i].probability * e[k-1];
        if (replies[i].score > obs.worst + 55) {
            miss[0] = e[3];
            miss[1] = e[6];
        }
        if (i) {
            int delta = std::min(600,replies[i].score-obs.worst) - std::min(600,replies[i-1].score-obs.worst);
            integral[0] += delta * e[3];
            integral[1] += delta * e[6];
        }
    }
    for (int i = 0; i < 2; ++i) {
        double norm = e[3*(i+1)];
        if (norm > 0) {
            obs.distinct[i] = float(integral[i]/norm);
            obs.visibility[i] = float(1-miss[i]/norm);
        }
    }
}

Signals signals(const Observation& obs, int best) {
    float loss = (best - obs.worst) / 100.f;
    float near = std::min(loss, 1.5f);
    float far = std::clamp(loss - 1.5f, 0.f, 4.5f);
    const auto& gap = obs.blindSpot;
    // Separate noticing a refutation from general preference for forcing
    // moves. All transformations have finite range, even in mating positions.
    return {obs.prior, -near, -far, -std::min(loss, 10.f),
            std::tanh(obs.worst / 250.f), float(obs.worst == best), float(obs.worst >= Mate-1),
            float(obs.worst <= -Mate+2), std::min(gap[0]/100.f, loss),
            std::min(gap[1]/100.f, loss), std::min(gap[2]/100.f, loss),
            obs.mass * near, obs.mass * far, std::min(obs.distinct[0]/100.f,loss),
            std::min(obs.distinct[1]/100.f,loss)};
}

float dot(const Signals& x, const Signals& w) {
    float result = 0;
    for (int i = 0; i < Indicators; ++i) result += x[i] * w[i];
    return result;
}

float surprise(const Position& p, Move last, Move reply) {
    MoveList moves;
    p.generate(moves);
    float scores[256];
    static const auto w = notice::weights(2400);
    notice::logits(notice::Context(p,last), moves, w, scores);
    notice::softmax(scores, moves.n);
    for (int i = 0; i < moves.n; ++i) if (moves[i] == reply)
        return std::clamp(-std::log(std::max(1e-6f, scores[i]))/5, 0.f, 1.f);
    return 0;
}

} // namespace parallax::human
