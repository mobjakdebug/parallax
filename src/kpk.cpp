#include "kpk.hpp"
#include "symmetry.hpp"
#include "threeformat.hpp"

#include <array>
#include <cmath>

namespace parallax::kpk {
#ifndef PARALLAX_FOUR
namespace {

// With the pawn and attacking king fixed, one machine word represents all
// placements of the defending king. Dilating that bitset performs a whole
// layer of retrograde king moves in parallel.
using endgame::expand;

Bits promotions(int strong, int to) {
    if (strong == to) return 0;
    const Bits free = ~(geo.king[strong] | bit(strong) | bit(to));
    Bits legal = free;
    if (!(geo.king[strong] & bit(to))) legal &= ~geo.king[to];
    // A safe queen promotion wins unless it stalemates. Try a rook too.
    Bits wins = 0;
    for (Type t : {Queen, Rook}) {
        Bits controlled = attacks(t, to, bit(strong), White);
        Bits escapes = free & ~controlled;
        wins |= controlled | expand(escapes);
    }
    return legal & wins;
}

struct Database {
    std::uint8_t dtz[24][2][64][64]{};

    static int index(int p) { return endgame::ThreeData::pawnIndex(p); }

    Database() {
        using Plane = std::array<Bits,64>;
        Plane defended[24]{};
        for (int rank = 6; rank >= 1; --rank) for (int file = 0; file < 4; ++file) {
            int pawn = rank*8+file;
            auto& onDefense = defended[index(pawn)];
            Plane onAttack{}, legal[2]{}, captures{};
            Bits check = geo.pawn[White][pawn];
            auto mark = [&](Color side, int king, Bits wins, int d) {
                auto& rows = side == White ? onAttack : onDefense;
                Bits added = wins & ~rows[king];
                if (!added) return false;
                rows[king] |= added;
                while (added) dtz[index(pawn)][side][king][pop(added)] = d;
                return true;
            };
            for (int king = 0; king < 64; ++king) {
                if (king == pawn) continue;
                legal[Black][king] = ~(geo.king[king] | bit(king) | bit(pawn));
                legal[White][king] = legal[Black][king] & ~check;
                captures[king] = bit(pawn) & ~geo.king[king];
                Bits pushes = rank == 6 ? promotions(king, pawn+8) : defended[index(pawn+8)][king];
                if (rank == 1 && king != pawn+8) pushes |= defended[index(pawn+16)][king] & ~bit(pawn+8);
                mark(White, king, pushes & legal[White][king], 1);
            }
            // White needs a single winning successor. Black loses only if
            // every legal escape loses. No-move positions are stalemate here.
            for (int d = 2; ; ++d) {
                bool changed = false;
                for (int king = 0; king < 64; ++king) {
                    if (king == pawn) continue;
                    if (d % 2 == 0) {
                        Bits possible = legal[White][king] | captures[king];
                        Bits escapes = expand(possible & ~onAttack[king]);
                        changed |= mark(Black, king, legal[Black][king] & expand(possible) & ~escapes, d);
                    } else {
                        Bits reach = 0, next = geo.king[king];
                        while (next) reach |= onDefense[pop(next)];
                        changed |= mark(White, king, legal[White][king] & reach, d);
                    }
                }
                if (!changed) break;
            }
        }
    }
};

} // namespace
#endif

int distance(int pawn, int strong, int weak, Color turn) {
    assert(fileOf(pawn) < 4 && rankOf(pawn) >= 1 && rankOf(pawn) <= 6);
#ifdef PARALLAX_FOUR
    return endgame::parallax_three.pawns[endgame::ThreeData::pawnIndex(pawn)][turn][strong][weak];
#else
    static const Database db;
    return db.dtz[Database::index(pawn)][turn][strong][weak];
#endif
}

int distance(const Position& p) {
    Coordinates x(p);
    int d = distance(x.pawn,x.strong,x.weak,x.turn);
    return x.turn == White ? d : -d;
}

int score(const Position& p) {
    int d = distance(p);
    if (!d || std::abs(d) + p.halfmove > 100) return 0;
    int rank = rankOf(relative(p.pieces(White,Pawn) ? White : Black, first(p.byType[Pawn])));
    return (d > 0 ? 1 : -1) * (900 + rank*40 - std::abs(d));
}

} // namespace parallax::kpk
