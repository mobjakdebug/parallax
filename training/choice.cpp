// Learn weights for the reply distribution by maximizing the conditional
// likelihood of the actual move. Split by month. Fit the ablation on exactly
// the same data, with all terms involving reply probability disabled.
#include "corpus.hpp"
#include "checkpoint.hpp"
#include "perception.hpp"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>

using namespace parallax;
using namespace parallax::human;
using namespace parallax::training;

namespace {
struct Example {
    int offset, n, target, elo;
};

struct Set {
    std::vector<Example> rows;
    std::vector<Signals> signals;

    void collect(const std::string& file, int limit, std::mt19937& rng) {
        Engine engine(8);
        Limits limits;
        limits.depth = 2;
        Options opts;
        opts.limitStrength = true;
        std::atomic<bool> stop{false};
        auto start = std::chrono::steady_clock::now();
        int n = 0;
        std::uint64_t nodes = 0;
        readGames(file, [&](Record g, const std::vector<Ply>& moves) {
            if (n >= limit || g.duration < 180) return;
            int idx = rng() % g.length;
            int elo = g.elo[idx % 2];
            if (elo < 400 || elo > 2800 || (idx >= 2 && moves[idx-2].seconds < 10)) return;
            // Oversample the tails where there is less data.
            if (std::abs(elo-1550) < 600 && rng() % 4 != 0) return;
            Game game;
            for (int i = 0; i < idx; ++i) game.push(moves[i].move);
            MoveList list;
            game.pos.generate(list);
            if (list.n < 2) return;
            opts.elo = elo;
            Result r = engine.search(game, limits, opts, stop);
            nodes += r.nodes;
            if (r.depth != 2) throw std::runtime_error("incomplete scan");
            Example row{int(signals.size()), int(r.choices.size()), -1, elo};
            int best = std::max_element(r.choices.begin(),r.choices.end(),[](const auto& a, const auto& b) {
                return a.score < b.score;
            })->score;
            for (int i = 0; i < row.n; ++i) {
                const auto& c = r.choices[i];
                if (c.move == moves[idx].move) row.target = i;
                Observation obs{c.move, c.reply, c.logit, c.score, float(c.replyMass), c.gaps, c.distinct};
                signals.push_back(human::signals(obs, best));
            }
            if (row.target < 0) throw std::runtime_error("missing training label");
            rows.push_back(row);
            ++n;
        });
        std::cerr << file << " sampled=" << n << " nodes=" << nodes << " time="
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << "s\n";
    }
};

struct Metrics {
    int n = 0, exact = 0;
    double loss = 0;
    void print() const {
        if (n) std::cerr << " n=" << n << " nll=" << loss/n << " top1=" << double(exact)/n;
    }
};

struct Fit {
    Signals w[2]{}, grad[2]{}, m[2]{}, v[2]{};
    int count = Indicators;
    int step = 0;
    Fit() { w[0][0] = w[1][0] = 1; }
    void update(float lr, int n) {
        ++step;
        float bias = std::sqrt(1 - std::pow(.999, step)) / (1 - std::pow(.9, step));
        for (int i = 0; i < 2; ++i) for (int j = 0; j < Indicators; ++j) {
            float g = grad[i][j] / n + .0003f*w[i][j];
            m[i][j] = .9f*m[i][j] + .1f*g;
            v[i][j] = .999f*v[i][j] + .001f*g*g;
            w[i][j] -= lr*bias*m[i][j]/(std::sqrt(v[i][j])+1e-8f);
            if (j >= count) w[i][j] = 0;
            grad[i][j] = 0;
        }
    }
    void run(const Set& data, std::vector<int>& order, float lr) {
        int n = 0;
        Metrics overall, groups[6];
        for (int i : order) {
            const auto& row = data.rows[i];
            float t = notice::level(row.elo);
            auto x = data.signals.data() + row.offset;
            Signals coef = notice::interpolate(w[0], w[1], t);
            float scores[256];
            for (int j = 0; j < row.n; ++j) scores[j] = dot(x[j], coef);
            float actual = scores[row.target];
            bool hit = std::max_element(scores, scores+row.n) == scores+row.target;
            float loss = notice::softmax(scores, row.n) - actual;
            if (lr == 0) {
                for (auto out : {&overall, &groups[std::clamp((row.elo-400)/400, 0, 5)]}) {
                    ++out->n; out->exact += hit; out->loss += loss;
                }
                continue;
            }
            for (int j = 0; j < row.n; ++j) {
                float d = scores[j] - float(j == row.target);
                for (int k = 0; k < Indicators; ++k) {
                    grad[0][k] += d*(1-t)*x[j][k];
                    grad[1][k] += d*t*x[j][k];
                }
            }
            if (++n == 512) { update(lr, n); n = 0; }
        }
        if (n) update(lr, n);
        if (lr == 0) {
            overall.print();
            for (auto group : groups) { std::cerr << "\n  "; group.print(); }
            std::cerr << '\n';
        }
    }
    void save(const char* path) const {
        AtomicOutput out(path);
        out << "// Generated by training/choice.cpp. Interpolate logits at rating knots 600 and 2400.\n";
        for (const auto& weights : w) {
            out << '{' << std::fixed << std::setprecision(7);
            for (float x : weights) out << x << "f,";
            out << "},\n";
        }
        out.publish();
    }
};
} // namespace

int main(int argc, char** argv) {
    if (argc < 5) { std::cerr << "usage: choice OUTPUT.inc POSITIONS_PER_MONTH VALID.games TRAIN.games ...\n"; return 1; }
    std::mt19937 rng(685);
    Set train, valid;
    int n = std::stoi(argv[2]);
    if (n <= 0) throw std::runtime_error("expected a positive number of positions");
    train.signals.reserve(std::size_t(n)*(argc-4)*36);
    valid.signals.reserve(std::size_t(std::min(n,15000))*36);
    valid.collect(argv[3], std::min(n, 15000), rng);
    for (int i = 4; i < argc; ++i) train.collect(argv[i], n, rng);
    if (train.rows.empty() || valid.rows.empty()) throw std::runtime_error("empty corpus");
    std::vector<int> order(train.rows.size()), test(valid.rows.size());
    std::iota(order.begin(), order.end(), 0);
    std::iota(test.begin(), test.end(), 0);
    Fit full, base, independent;
    base.count = 8;
    independent.count = 13;
    std::cerr << "prior";
    base.run(valid, test, 0);
    for (int epoch = 0; epoch < 20; ++epoch) {
        std::shuffle(order.begin(), order.end(), rng);
        float lr = .04f * std::pow(.04f, epoch/20.f);
        base.run(train, order, lr);
        independent.run(train, order, lr);
        full.run(train, order, lr);
    }
    std::cerr << "no reply probabilities";
    base.run(valid, test, 0);
    std::cerr << "independent replies only";
    independent.run(valid, test, 0);
    std::cerr << "full";
    full.run(valid, test, 0);
    full.save(argv[1]);
}
