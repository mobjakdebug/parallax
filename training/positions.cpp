// Sample a single non-forced decision per game, then reservoir-sample within
// rating bands. No player names, game identifiers or game outcomes are saved.
#include "corpus.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <sstream>

using namespace parallax;
using namespace parallax::training;

int main(int argc, char** argv) {
    if (argc != 4) { std::cerr << "usage: positions INPUT.games PER_BAND OUTPUT.tsv\n"; return 1; }
    int cap = std::stoi(argv[2]);
    if (cap <= 0) return 1;
    constexpr int groups = 8;
    std::vector<std::string> rows[groups];
    int seen[groups]{};
    std::mt19937 rng(3507);
    Position start = Position::parse(StartFen);
    readGames(argv[1], [&](Record g, const std::vector<Ply>& moves) {
        if (g.duration < 180 || g.duration > 1200 || g.length < 15) return;
        int idx = 10 + (rng() % (std::min(int(g.length), 90)-10));
        int elo = g.elo[idx%2], bucket = (elo-450)/300;
        if (elo < 450 || bucket >= groups || moves[idx-2].seconds < 15) return;
        Position p = start;
        for (int i = 0; i < idx; ++i) p.play(moves[i].move);
        MoveList legal;
        p.generate(legal);
        if (legal.n < 2 || p.insufficient()) return;
        int slot = seen[bucket]++;
        if (slot >= cap) slot = rng() % (slot+1);
        if (slot >= cap) return;
        std::ostringstream out;
        out << (600 + 300*bucket) << '\t' << elo << '\t' << moves[idx].move.uci() << '\t';
        for (int i = 0; i < idx; ++i) out << (i ? " " : "") << moves[i].move.uci();
        if (slot == int(rows[bucket].size())) rows[bucket].emplace_back();
        rows[bucket][slot] = out.str();
    });
    std::ofstream out(argv[3]);
    out << "target\tactual\tplayed\thistory\n";
    for (int i = 0; i < groups; ++i) {
        std::cerr << (600+300*i) << ": " << rows[i].size() << " out of " << seen[i] << '\n';
        for (const auto& row : rows[i]) out << row << '\n';
    }
    if (!out) return 1;
}
