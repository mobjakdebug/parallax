// Compare the incremental evaluator with a from-scratch integer calculation.
// Use the same exported coefficients, but compute the features in board
// coordinates and accumulate both perspectives in a single 64-bit sum.
#include "network.hpp"

#include <iostream>
#include <random>
#include <stdexcept>

using namespace parallax;

namespace {
using namespace net;
constexpr Row coefficients[] = {
#include PARALLAX_NETWORK
};
constexpr int Bias = 768*Regions;
static_assert(std::size(coefficients) == Bias+1+2*Heads);

int reference(const Position& p, const Accumulator& acc) {
    const int band = std::clamp((p.population-3)*Heads/32,0,Heads-1);
    std::int64_t total = 0;
    for (Color side : {White,Black}) {
        auto& output = coefficients[Bias+1+2*band+int(side != p.turn)];
        for (int i = 0; i < Width; ++i) {
            const int y = std::clamp<int>(acc.sum[side][i],0,255);
            const auto term = std::int64_t((y*y+2)/4)*output[i];
            total += side == p.turn ? term : -term;
        }
    }
    return int(total/16256) + (p.turn == White ? p.material : -p.material);
}

void check(const Position& p, const Accumulator& acc) {
    for (Color side : {White,Black}) {
        const int k = p.king(side);
        const int f = std::min(k%8,7-k%8), r = side == White ? k/8 : 7-k/8;
        const int bucket = Regions == 8 ? (r == 0 ? f : r == 1 ? 4+int(f >= 2) : 6+int(r >= 4)) :
                                           (r >= 3 ? 4 : 2*int(r != 0)+int(f >= 2));
        std::array<int,Width> expected{};
        std::copy_n(coefficients[Bias].begin(),Width,expected.begin());
        auto add = [&](Color owner, Type kind, int sq) {
            const int file = k%8 < 4 ? sq%8 : 7-sq%8;
            const int rank = side == White ? sq/8 : 7-sq/8;
            const int unit = kind-1+6*int(owner != side);
            auto& row = coefficients[768*bucket+64*unit+8*rank+file];
            for (int i = 0; i < Width; ++i) expected[i] += row[i];
        };
        for (int sq = 0; sq < 64; ++sq) if (Piece man = p.board[sq]) add(color(man),type(man),sq);
        if constexpr (Castling) {
            if (p.rights & WK) add(White,Pawn,7);
            if (p.rights & WQ) add(White,Pawn,0);
            if (p.rights & BK) add(Black,Pawn,63);
            if (p.rights & BQ) add(Black,Pawn,56);
        }
        if (!std::equal(expected.begin(),expected.end(),acc.sum[side].begin()))
            throw std::runtime_error("incorrect accumulator: "+p.fen());
    }
    if (acc.score(p) != reference(p,acc)) throw std::runtime_error("incorrect output: "+p.fen());
}

int walk(Position p, std::mt19937& rng, int limit) {
    Accumulator acc;
    acc.init(p);
    check(p,acc);
    int checked = 1;
    for (int i = 0; i < limit; ++i) {
        MoveList moves;
        p.generate(moves);
        if (!moves.n) break;
        Move selected = moves[rng()%moves.n];
        Accumulator next;
        for (Move m : moves) {
            if (i && m != selected && m.flag() == Move::Normal) continue;
            auto child = p.after(m);
            Accumulator delta;
            delta.update(acc,p,m,child);
            check(child,delta);
            if (m == selected) next = delta;
            ++checked;
        }
        p.play(selected);
        acc = next;
    }
    return checked;
}
} // namespace

int main() try {
    std::mt19937 rng(763586);
    int positions = 0, outputs = 0;
    for (auto fen : {"r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1", "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1",
                     "8/8/8/4KPp1/8/8/8/4k3 w - g6 0 2", "r3k3/1P6/8/8/8/8/8/4K3 w - - 0 1",
                     "8/8/8/8/8/4K3/6p1/1k5R b - - 0 1"})
        positions += walk(Position::parse(fen),rng,1);
    for (int i = 0; i < 96; ++i) positions += walk(Position::parse(StartFen),rng,120);
    // Exercise every output head at the clip boundaries, maximum amplitude
    // and mixtures of positive and negative lanes, for both side orderings.
    for (int n = 2; n <= 32; ++n) for (Color side : {White,Black}) {
        Position p;
        p.population = n;
        p.turn = side;
        for (int v : {-32768,-1,0,1,2,3,126,127,128,253,254,255,256,32767}) {
            Accumulator acc;
            for (auto& row : acc.sum) row.fill(std::int16_t(v));
            for (int pass = 0; pass < 4; ++pass) {
                if (acc.score(p) != reference(p,acc)) throw std::runtime_error("clipping or reduction mismatch");
                ++outputs;
                for (auto& row : acc.sum) for (auto& x : row) x = std::int16_t(int(rng()%768)-256);
            }
        }
    }
    std::cout << "Network width " << Width << ": " << positions << " positions and " << outputs
              << " output comparisons passed\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
