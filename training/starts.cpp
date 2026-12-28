// A separate set of openings for testing against earlier builds. One position
// per game, no player identifiers, no prescribed moves after the start.
#include "corpus.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <unordered_set>

using namespace parallax;
using namespace parallax::training;

int main(int argc, char** argv) {
    if (argc != 4) { std::cerr << "usage: starts INPUT.games COUNT OUTPUT.txt\n"; return 1; }
    std::mt19937 rng(40581);
    std::size_t n = std::stoul(argv[2]);
    std::unordered_set<Bits> seen;
    std::ofstream out(argv[3]);
    out << "# SAN mainlines sampled by training/starts.cpp from the Lichess CC0 standard export.\n";
    const auto start = Position::parse(StartFen);
    readGames(argv[1], [&](Record g, const std::vector<Ply>& moves) {
        if (seen.size() == n || !g.annotated || std::min(g.elo[0], g.elo[1]) < 1800 || g.length < 36) return;
        int depth = 10 + 2*(rng()%6);
        if (std::abs(moves[depth-1].cp) > 50) return;
        auto p = start;
        std::string line;
        for (int i = 0; i < depth; ++i) {
            if (i) line += ' ';
            line += p.san(moves[i].move);
            p.play(moves[i].move);
        }
        if (!p.check() && seen.insert(p.key).second) out << line << '\n';
    });
    return !out || seen.size() < n;
}
