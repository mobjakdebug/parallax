// Generate independent search labels and results with Parallax itself. Save
// whole games in our packed corpus format, so every label can be replayed and
// filtering choices remain reversible. Scores are from White's perspective.
#include "corpus.hpp"
#include "perception.hpp"
#include "search.hpp"

#include <chrono>
#include <cmath>
#include <csignal>
#include <iostream>
#include <random>
#include <unordered_set>

using namespace parallax;
using namespace parallax::training;

namespace {
volatile std::sig_atomic_t interrupted = 0;
using LineOfPlay = std::vector<Ply>;

void readStarts(const std::string& path, std::mt19937& rng, std::unordered_set<Bits>& seen,
                std::vector<LineOfPlay>& openings, std::size_t need) {
    readGames(path, [&](Record g, const LineOfPlay& moves) {
        if (openings.size() >= need || g.length < 28 || std::min(g.elo[0], g.elo[1]) < 1450) return;
        const int length = 7 + rng()%14;
        Game start;
        LineOfPlay line;
        for (int i = 0; i < length; ++i) {
            start.push(moves[i].move);
            line.push_back({moves[i].move});
        }
        if (start.pos.check() || !start.outcome().empty()) return;
        // Perturb some openings. Use the search-free human distribution,
        // tempered to increase coverage of unusual but plausible moves.
        if (rng()%2 == 0) {
            const int extension = 1 + rng()%5;
            static const auto w = notice::weights(1800);
            for (int i = 0; i < extension; ++i) {
                MoveList legal;
                start.pos.generate(legal);
                if (!legal.n) return;
                float logits[256];
                notice::logits(notice::Context(start.pos,start.last),legal,w,logits);
                for (int j = 0; j < legal.n; ++j) logits[j] *= .66f;
                notice::softmax(logits,legal.n);
                std::discrete_distribution<int> sample(logits,logits+legal.n);
                Move pick = legal[sample(rng)];
                start.push(pick);
                line.push_back({pick});
            }
            if (!start.outcome().empty()) return;
        }
        if (seen.insert(start.pos.key).second) openings.emplace_back(std::move(line));
    });
}

struct Session {
    Engine engine{2};
    std::atomic<bool> stop{false};
    Options options;
    Limits limit;
    std::uint64_t nodes = 0, positions = 0, played = 0, capped = 0;
    int results[3]{};
    explicit Session(int n) {
        options.ownBook = false;
        limit.nodes = n;
    }
    bool play(LineOfPlay line, std::ostream& out) {
        Game g;
        for (auto& ply : line) g.push(ply.move);
        engine.clear();
        Record r;
        int decisive = 0, flat = 0;
        for (;;) {
            if (interrupted) return false;
            if (!g.pos.hasMove()) {
                if (g.pos.check()) r.result = g.pos.turn == White ? -1 : 1;
                break;
            }
            if (g.threefold() || g.pos.insufficient() || g.pos.halfmove >= 100) break;
            if (line.size() >= 320) { ++capped; break; }
            auto answer = engine.search(g,limit,options,stop);
            nodes += answer.nodes;
            if (!answer.best || answer.lines.empty()) return false;
            int score = answer.lines.front().score * (g.pos.turn == White ? 1 : -1);
            if (!answer.depth && answer.tbHits) {
                r.result = (score > 0) - (score < 0);
                break;
            }
            if (!answer.depth) return false;
            // A scout can select a move without determining its value. Keep
            // playing, but omit the label and restart the adjudication count.
            if (answer.lines.front().lowerBound) {
                decisive = flat = 0;
                g.push(answer.best);
                line.push_back({answer.best});
                continue;
            }
            if (!r.annotated && std::abs(score) > 280) return false;
            // Stop long resolved endings, requiring agreement from both
            // colors on six consecutive plies for a material win.
            decisive = score >= 650 ? std::max(0,decisive)+1 : score <= -650 ? std::min(0,decisive)-1 : 0;
            flat = std::abs(score) <= 10 && g.pos.population <= 12 ? flat+1 : 0;
            if (std::abs(decisive) >= 6 || mateScore(score)) { r.result = score > 0 ? 1 : -1; break; }
            if (flat >= 20 && line.size() > 100 && g.pos.halfmove >= 14) break;
            // The corpus labels positions *after* their preceding move.
            line.back().cp = score;
            ++r.annotated;
            g.push(answer.best);
            line.push_back({answer.best});
        }
        if (r.annotated < 8) return false;
        r.length = line.size();
        out.write(reinterpret_cast<const char*>(&r),sizeof(r));
        out.write(reinterpret_cast<const char*>(line.data()),line.size()*sizeof(Ply));
        if (!out) throw std::runtime_error("cannot save generated game");
        positions += r.annotated;
        ++played;
        ++results[r.result+1];
        return true;
    }
};
} // namespace

int main(int argc, char** argv) try {
    if (argc < 6) {
        std::cerr << "usage: selfplay OUTPUT.self GAMES NODES SEED OPENINGS.games ...\n";
        return 1;
    }
    const std::size_t want = std::stoul(argv[2]);
    int n = std::stoi(argv[3]);
    if (n < 256 || !want) throw std::runtime_error("need at least 256 nodes and one game");
    std::mt19937 rng(std::stoul(argv[4]));
    std::unordered_set<Bits> seen;
    std::vector<LineOfPlay> starts;
    for (int i = 5; i < argc; ++i) readStarts(argv[i],rng,seen,starts,2*want*(i-4)/(argc-5)+100);
    if (starts.size() < want) throw std::runtime_error("insufficient opening diversity");
    std::shuffle(starts.begin(),starts.end(),rng);
    std::ofstream out(argv[1],std::ios::binary);
    if (!out) throw std::runtime_error("cannot open output");
    std::signal(SIGINT, [](int) { interrupted = 1; });
    Session gen(n);
    auto start = std::chrono::steady_clock::now();
    for (auto& s : starts) {
        if (interrupted || gen.played == want) break;
        if (!gen.play(std::move(s),out)) continue;
        if (gen.played % 256 == 0) out.flush();
        if (gen.played % 5000 == 0 || gen.played == want) {
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
            std::cerr << gen.played << " games (" << gen.results[2] << "W " << gen.results[1] << "D "
                      << gen.results[0] << "L, " << gen.capped << " capped), " << gen.positions
                      << " labels in " << sec << " s, " << gen.nodes/sec << " nps\n";
        }
    }
    out.close();
    return !out || gen.played != want;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
