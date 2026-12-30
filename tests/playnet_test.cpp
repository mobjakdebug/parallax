// Independently rebuild each view in board coordinates using int32_t
// activations and a single 64-bit output sum. Also exercise rare moves.
#include "playnet.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace parallax;
using namespace parallax::playnet;

namespace {

void checkOutput(const Position& p, const Accumulator& acc) {
    std::int64_t total = 0;
    for (Color side : {White,Black}) {
        const auto& w = weights[Inputs + (side == p.turn ? 1 : 2)];
        for (int j = 0; j < Width; ++j) {
            const std::int64_t x = std::clamp<int>(acc.sum[side][j],0,255);
            total += x * x * w[j];
        }
    }
    const auto expected = (total / 255 + weights[Inputs+3][0]) * 400 / 16320 / 2;
    if (acc.score(p) != expected) throw std::runtime_error("output mismatch: " + p.fen());
}

void check(const Position& p, const Accumulator& acc) {
    for (Color side : {White,Black}) {
        const int k = p.king(side);
        const int rank = side == White ? k/8 : 7-k/8;
        const int region = rank > 1 ? 3 : rank == 1 ? 2 : int(k%8 >= 2 && k%8 <= 5);
        std::array<int,Width> sum;
        std::copy_n(weights[3072].begin(),Width,sum.begin());
        for (int s = 0; s < 64; ++s) if (Piece man = p.board[s]) {
            int file = k%8 < 4 ? s%8 : 7-s%8;
            int row = side == White ? s/8 : 7-s/8;
            int unit = 12*region + 6*(side != color(man)) + type(man)-1;
            const auto& w = weights[64*unit + 8*row + file];
            for (int i = 0; i < Width; ++i) sum[i] += w[i];
        }
        if (!std::equal(sum.begin(),sum.end(),acc.sum[side].begin()))
            throw std::runtime_error("bad incremental view: " + p.fen());
    }
    checkOutput(p,acc);
}

int walk(Position p, int plies, std::mt19937& rng) {
    Accumulator current;
    current.init(p);
    check(p,current);
    int checked = 1;
    for (int i = 0; i < plies; ++i) {
        MoveList legal;
        p.generate(legal);
        if (!legal.n) break;
        Move selected = legal[rng()%legal.n];
        Accumulator next;
        for (Move m : legal) {
            if (i && m != selected && m.flag() == Move::Normal) continue;
            auto child = p.after(m);
            Accumulator delta;
            delta.update(current,p,m,child);
            check(child,delta);
            ++checked;
            if (m == selected) next = delta;
        }
        p.play(selected);
        current = next;
    }
    return checked;
}

} // namespace

int main() try {
    std::mt19937 rng(412587);
    int positions = 0;
    for (auto fen : {"r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1",
                     "8/8/8/4KPp1/8/8/8/4k3 w - g6 0 2", "8/8/8/8/2pP4/5K2/8/k7 b - d3 0 1",
                     "r3k3/1P6/8/8/8/8/8/4K3 w - - 0 1", "8/8/8/8/8/4K3/6p1/1k5R b - - 0 1"})
        positions += walk(Position::parse(fen),1,rng);
    for (int i = 0; i < 64; ++i) positions += walk(Position::parse(StartFen),120,rng);
    // Stress the positive and negative reduction extrema and clipping.
    Position p = Position::parse(StartFen);
    for (Color side : {White,Black}) {
        p.turn = side;
        for (int sign : {-1,1}) for (int v : {1,254,255,256,32767}) {
            Accumulator acc;
            for (Color c : {White,Black}) for (int j = 0; j < Width; ++j)
                acc.sum[c][j] = sign*weights[Inputs+1+(c!=side)][j] > 0 ? v : -32768;
            checkOutput(p,acc);
        }
    }
    std::cout << "Full-strength network: " << positions << " positions and 20 output extremes passed\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
