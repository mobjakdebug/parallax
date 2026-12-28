// Exhaustive comparison with independent, unrounded Syzygy DTZ tables.
#include "pawnbase.hpp"

#include <chrono>
#include <iostream>
#include <tbprobe.h>

using namespace parallax;

int main(int argc, char** argv) {
    if ((argc != 2 && argc != 3) || !tb_init(argv[1]) || TB_LARGEST < 4) {
        std::cerr << "usage: pawnbase /path/to/unrounded-three-and-four-piece-tables [PNBRQ]\n";
        return 1;
    }
    std::string wanted = argc == 3 ? argv[2] : "PNBRQ";
    bool ok = true;
    for (auto unit : {Pawn,Knight,Bishop,Rook,Queen}) {
        if (wanted.find(letters[unit]) == std::string::npos) continue;
        int legal = 0, wins = 0, max = 0, wrong = 0, wdl = 0;
        for (int f = 0; f < 4; ++f) {
            auto start = std::chrono::steady_clock::now();
            pawnbase::distance(unit,8+f,17,0,63,White);
            auto ms = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            std::cout << letters[unit] << " file " << f << " built in " << ms << " ms\n" << std::flush;
            for (int a = 48+f; a >= 8; a -= 8) for (int b = 0; b < 64; ++b) {
                if (unit == Pawn && (b < 8 || b >= 56)) continue;
                for (int k = 0; k < 64; ++k) for (int w = 0; w < 64; ++w) {
                    Bits kings = bit(k)|bit(w), both = bit(a)|bit(b), occ = kings|both;
                    if (count(occ) != 4 || (geo.king[k] & bit(w))) continue;
                    bool checked = (geo.pawn[White][a] | attacks(unit,b,occ,White)) & bit(w);
                    for (Color turn : {White,Black}) {
                        if (turn == White && checked) continue;
                        int d = pawnbase::distance(unit,a,b,k,w,turn);
                        auto answer = tb_probe_root(both|bit(k),bit(w),kings, unit == Queen ? bit(b) : 0,
                            unit == Rook ? bit(b) : 0,unit == Bishop ? bit(b) : 0, unit == Knight ? bit(b) : 0,
                            unit == Pawn ? both : bit(a),0,0,0,turn == White,nullptr);
                        if (answer == TB_RESULT_FAILED) { std::cerr << "missing table\n"; return 1; }
                        int expected = answer == TB_RESULT_CHECKMATE ? 0 : TB_GET_WDL(answer) == TB_DRAW ? -1 : int(TB_GET_DTZ(answer));
                        if (d != expected) {
                            if ((d<0) != (expected<0)) ++wdl;
                            if (++wrong <= 8 || (wdl <= 8 && (d<0) != (expected<0)))
                                std::cerr << letters[unit] << " pawn=" << squareName(a) << " companion=" << squareName(b)
                                          << " k=" << squareName(k) << " weak=" << squareName(w) << " stm=" << turn
                                          << " ours=" << d << " expected=" << expected << '\n';
                        }
                        ++legal;
                        wins += d >= 0;
                        max = std::max(max,d);
                    }
                }
            }
        }
        std::cout << 'K' << letters[unit] << "PK: " << legal << " legal, " << wins << " wins, max DTZ " << max
                  << ", errors " << wrong << " (WDL " << wdl << ")\n" << std::flush;
        ok &= !wrong;
    }
    tb_free();
    return !ok;
}
