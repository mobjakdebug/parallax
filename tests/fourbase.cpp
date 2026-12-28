// Verify the actual compressed data linked into the engine. Zero samples
// requests every canonical placement. A positive count tests random board
// orientations, including Black as the owner of a same-color pair.
#include "fourbase.hpp"
#include "fourformat.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <tbprobe.h>

using namespace parallax;

namespace {
int reference(const Position& p) {
    auto result = tb_probe_root(p.byColor[White],p.byColor[Black],p.byType[King],p.byType[Queen],
                                p.byType[Rook],p.byType[Bishop],p.byType[Knight],p.byType[Pawn],
                                0,0,p.epSources() ? p.ep : 0,p.turn == White,nullptr);
    if (result == TB_RESULT_FAILED) throw std::runtime_error("incomplete Syzygy tables");
    if (result == TB_RESULT_CHECKMATE) return four::Mated;
    if (TB_GET_WDL(result) == TB_DRAW) return 0;
    return (TB_GET_WDL(result) == TB_WIN ? 1 : -1) * int(TB_GET_DTZ(result));
}

struct Check {
    int legal = 0, longest = 0, ep = 0;
    void test(Type x, Type y, bool pair, int a, int b, int k, int w, Color turn, Color owner = White) {
        Bits occ = bit(a)|bit(b)|bit(k)|bit(w);
        if (count(occ) != 4 || (geo.king[k] & bit(w))) return;
        Position p;
        auto put = [&](Color c, Type t, int sq) {
            int s = relative(owner,sq);
            c = Color(c^owner);
            p.byColor[c] |= bit(s);
            p.byType[t] |= bit(s);
            p.board[s] = piece(c,t);
            ++p.population;
        };
        put(White,King,k);
        put(Black,King,w);
        put(White,x,a);
        put(pair ? White : Black,y,b);
        p.turn = Color(turn^owner);
        if (p.attacked(p.king(~p.turn),p.turn,p.occupied())) return;
        auto verify = [&] {
            int want = reference(p);
            int got = four::distance(p);
            if (want != got) throw std::runtime_error(p.fen()+" got "+std::to_string(got)+" expected "+std::to_string(want));
            if (got != four::Mated) longest = std::max(longest,std::abs(got));
        };
        verify();
        ++legal;
        if (pair || x != Pawn || y != Pawn) return;
        // A position with an en passant target is legal only if the pawn
        // could have just advanced two squares from the original rank.
        const int last = first(p.pieces(~p.turn,Pawn));
        if (rankOf(relative(~p.turn,last)) != 3) return;
        const int from = last^16;
        const int target = (from+last)/2;
        if (p.occupied() & (bit(from)|bit(target))) return;
        if (geo.pawn[~p.turn][from] & p.pieces(p.turn,King)) return;
        p.ep = target;
        if (!p.epSources()) return;
        verify();
        ++ep;
    }
};
} // namespace

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3 || !tb_init(argv[1]) || TB_LARGEST < 4) {
        std::cerr << "usage: fourbase /path/to/unrounded-three-and-four-piece-tables [samples-per-class, 0=all]\n";
        return 1;
    }
    int samples = argc == 3 ? std::stoi(argv[2]) : 2000;
    if (samples < 0) return 1;
    std::mt19937 rng(342734);
    int total = 0, ep = 0;
    for (bool pair : {false,true}) for (int i = Pawn; i <= Queen; ++i) for (int j = i; j <= Queen; ++j) {
        auto x = Type(i), y = Type(j);
        Check check;
        if (samples) {
            auto squareFor = [&](Type t) { return t == Pawn ? 8+rng()%48 : rng()%64; };
            while (check.legal < samples) {
                int a = squareFor(x), b = squareFor(y), k = rng()%64, w = rng()%64;
                auto turn = Color(rng()%2), owner = Color(rng()%2);
                check.test(x,y,pair,a,b,k,w,turn,owner);
            }
        } else {
            for (int a = 0; a < 64; ++a) {
                if (x == Pawn ? a < 8 || a >= 56 || fileOf(a) >= 4 : rankOf(a) > 3 || fileOf(a) > rankOf(a)) continue;
                for (int b = y == Pawn ? 8 : 0; b < (y == Pawn ? 56 : 64); ++b)
                    for (int k = 0; k < 64; ++k) for (int w = 0; w < 64; ++w)
                        for (auto c : {White,Black}) check.test(x,y,pair,a,b,k,w,c);
            }
        }
        std::cout << 'K' << letters[x] << (pair ? "" : "vK") << letters[y] << (pair ? "vK" : "")
                  << " legal " << check.legal << ", en passant " << check.ep << ", max DTZ " << check.longest << '\n' << std::flush;
        total += check.legal;
        ep += check.ep;
    }
    std::cout << "Native signed DTZ: " << total << " positions + " << ep << " en passant rights matched Syzygy\n";
    tb_free();
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
