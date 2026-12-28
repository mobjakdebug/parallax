// Compare the native retrograde result for every canonical two-minor
// placement to an independent Syzygy tablebase. Requires libfathom-dev.
#include "matebase.hpp"

#include <chrono>
#include <iostream>
#include <tbprobe.h>

using namespace parallax;

int main(int argc, char** argv) {
    if ((argc != 2 && argc != 3) || !tb_init(argv[1]) || TB_LARGEST < 4) {
        std::cerr << "usage: minors /path/to/unrounded-three-and-four-piece-tables [bishop-count]\n";
        return 1;
    }
    int which = argc == 3 ? std::stoi(argv[2]) : -1;
    if (which < -1 || which > 2) return 1;
    for (int bishops : {0,1,2}) {
        if (which >= 0 && which != bishops) continue;
        const auto start = std::chrono::steady_clock::now();
        matebase::prepare(Position::parse(bishops == 0 ? "7k/8/8/8/8/8/8/K1NN4 w - -" :
                                          bishops == 1 ? "7k/8/8/8/8/8/8/K1BN4 w - -" :
                                                         "7k/8/8/8/8/8/8/K1BB4 w - -"));
        auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        std::cout << "bishops=" << bishops << " built in " << elapsed << "s\n" << std::flush;
        int n = 0, wins = 0, max = 0;
        for (int a = 0; a < 32; ++a) {
            if (fileOf(a) > rankOf(a)) continue;
            for (int b = 0; b < 64; ++b) for (int k = 0; k < 64; ++k) for (int w = 0; w < 64; ++w) {
                const Bits kings = bit(k) | bit(w), minors = bit(a) | bit(b), occ = kings | minors;
                if (count(occ) != 4 || (geo.king[k] & bit(w))) continue;
                Bits bb = bishops ? (bishops == 2 ? minors : bit(a)) : 0;
                Bits nn = minors ^ bb;
                bool checked = (bishopAttacks(w,occ) & bb) || (geo.knight[w] & nn);
                for (Color turn : {White,Black}) {
                    if (checked && turn == White) continue;
                    ++n;
                    int d = matebase::minorDistance(bishops,a,b,k,w,turn);
                    auto answer = tb_probe_root(minors|bit(k),bit(w),kings,0,0,bb,nn,0,0,0,0,turn==White,nullptr);
                    if (answer == TB_RESULT_FAILED) { std::cerr << "incomplete Syzygy set\n"; return 1; }
                    int expected = answer == TB_RESULT_CHECKMATE ? 0 : TB_GET_WDL(answer) == TB_DRAW ? -1 : int(TB_GET_DTZ(answer));
                    if (d != expected) {
                        std::cerr << "Mismatch " << a << ' ' << b << ' ' << k << ' ' << w << ' ' << turn
                                  << " ours=" << d << " expected=" << expected << '\n';
                        return 1;
                    }
                    wins += d >= 0;
                    max = std::max(max,d);
                }
            }
        }
        std::cout << n << " legal, " << wins << " won, longest mate " << max << " plies\n" << std::flush;
    }
    tb_free();
}
