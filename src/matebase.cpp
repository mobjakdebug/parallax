#include "matebase.hpp"
#include "search.hpp"
#include "symmetry.hpp"
#include "threeformat.hpp"

#include <array>
#include <memory>

namespace parallax::matebase {
namespace {

using endgame::symmetry;
using endgame::expand;

#ifndef PARALLAX_FOUR
// Propagate whole words of defending kings in all orientations during
// construction, then retain only the ten canonical slider orbits.
struct Database {
    std::uint8_t plies[10][2][64][64]{};
    using Grid = std::array<std::array<Bits,64>,64>;
    explicit Database(Type t) {
        Grid legal{}, lost{}, won{}, canMove{}, sliderMoves{};
        auto record = [&](int s, int a, Bits bits, int d) {
            int r = rankOf(s), f = fileOf(s);
            if (r > 3 || f > r) return;
            auto& row = plies[r*(r+1)/2+f][(d&1) ? White : Black][a];
            while (bits) row[pop(bits)] = d+1;
        };
        for (int s = 0; s < 64; ++s) for (int a = 0; a < 64; ++a) {
            if (s == a) continue;
            Bits free = ~(geo.king[a] | bit(a) | bit(s));
            Bits attacksFromSlider = attacks(t, s, bit(a), White);
            sliderMoves[s][a] = attacksFromSlider & ~bit(a);
            legal[s][a] = free & ~attacksFromSlider;
            Bits capture = bit(s) & ~geo.king[a];
            Bits escapes = expand(legal[s][a] | capture);
            canMove[s][a] = free & escapes & ~expand(capture);
            lost[s][a] = free & attacksFromSlider & ~escapes;
            record(s, a, lost[s][a], 0);
        }
        for (int d = 1; ; ++d) {
            bool changed = false;
            for (int s = 0; s < 64; ++s) for (int a = 0; a < 64; ++a) {
                if (s == a) continue;
                Bits added;
                if (d&1) {
                    Bits reach = 0, king = geo.king[a], slider = sliderMoves[s][a];
                    while (king) reach |= lost[s][pop(king)];
                    // A legal weak king cannot block the ray, since that
                    // would mean the attacker began with the opponent in check.
                    while (slider) reach |= lost[pop(slider)][a];
                    added = reach & legal[s][a] & ~won[s][a];
                    won[s][a] |= added;
                } else {
                    Bits escape = expand(legal[s][a] & ~won[s][a]);
                    added = canMove[s][a] & ~escape & ~lost[s][a];
                    lost[s][a] |= added;
                }
                if (!added) continue;
                changed = true;
                record(s, a, added, d);
            }
            if (!changed) break;
        }
    }
};

const Database& get(Type t) {
    if (t == Queen) { static const Database queens(Queen); return queens; }
    static const Database rooks(Rook);
    return rooks;
}
#endif

// KBNK, KBBK and KNNK. The first minor anchors a symmetry orbit. With
// both minor squares and the attacking king fixed, the entire defending
// move graph is a dilation on one 64-bit plane. Taking either minor draws.
struct Minors {
    static constexpr int Planes = 10*64*64;
    using Board = std::array<Bits,Planes>;
    std::uint8_t plies[2][Planes][64]{};
    static int idx(int a, int b, int k) {
        const auto& sym = symmetry(a);
        return (sym.index*64 + sym.map[b])*64 + sym.map[k];
    }
    struct Plane {
        Bits legal, forced;
        int id;
        // Moves of the second minor or king keep the coordinate frame.
        std::uint16_t same[21], rotated[13];
        std::uint8_t direction[13], n = 0, r = 0;
    };
    explicit Minors(int bishops) {
        Type t = bishops ? Bishop : Knight, u = bishops == 2 ? Bishop : Knight;
        auto won = std::make_unique<Board>(), lost = std::make_unique<Board>();
        std::vector<Plane> rows;
        rows.reserve(Planes);
        auto record = [&](int id, Bits b, int d) {
            auto& row = plies[d&1 ? White : Black][id];
            while (b) row[pop(b)] = d+1;
        };
        for (int a = 0; a < 32; ++a) {
            if (fileOf(a) > rankOf(a)) continue;
            for (int b = 0; b < 64; ++b) {
                if (a == b) continue;
                if (bishops == 2 && !((fileOf(a)+rankOf(a)+fileOf(b)+rankOf(b)) & 1)) continue;
                for (int k = 0; k < 64; ++k) {
                    if (k == a || k == b) continue;
                    const Bits pieces = bit(a) | bit(b), occ = pieces | bit(k);
                    const Bits x = attacks(t,a,occ,White), y = attacks(u,b,occ,White);
                    const Bits free = ~(occ | geo.king[k]);
                    const Bits capture = pieces & ~(x | y | geo.king[k]);
                    Plane& p = rows.emplace_back();
                    p.id = idx(a,b,k);
                    p.legal = free & ~(x | y);
                    p.forced = free & expand(p.legal) & ~expand(capture);
                    Bits mate = free & (x | y) & ~expand(p.legal | capture);
                    (*lost)[p.id] = mate;
                    record(p.id,mate,0);
                    // A legal defending king cannot block a bishop move:
                    // it would have been in check before the attacker moved.
                    Bits next = geo.king[k] & ~occ;
                    while (next) p.same[p.n++] = idx(a,b,pop(next));
                    next = y & ~occ;
                    while (next) p.same[p.n++] = idx(a,pop(next),k);
                    next = x & ~occ;
                    while (next) {
                        int s = pop(next);
                        p.direction[p.r] = s;
                        p.rotated[p.r++] = idx(s,b,k);
                    }
                }
            }
        }
        for (int d = 1; ; d += 2) {
            bool changed = false;
            for (const auto& p : rows) {
                Bits open = p.legal & ~(*won)[p.id];
                if (!open) continue;
                Bits reach = 0;
                for (int i = 0; i < p.n; ++i) reach |= (*lost)[p.same[i]];
                for (int i = 0; i < p.r; ++i) {
                    Bits rotated = (*lost)[p.rotated[i]];
                    if (rotated) reach |= symmetry(p.direction[i]).restore(rotated);
                }
                Bits added = reach & open;
                if (!added) continue;
                (*won)[p.id] |= added;
                record(p.id,added,d);
                changed = true;
            }
            if (!changed) break;
            changed = false;
            for (const auto& p : rows) {
                Bits added = p.forced & ~(*lost)[p.id] & ~expand(p.legal & ~(*won)[p.id]);
                if (!added) continue;
                (*lost)[p.id] |= added;
                record(p.id,added,d+1);
                changed = true;
            }
            if (!changed) break;
        }
    }
};

std::atomic<const Minors*> bases[3]{};
template<int Bishops> void ensureBase() {
    static const auto db = std::make_unique<Minors>(Bishops);
    bases[Bishops].store(db.get(),std::memory_order_release);
}

} // namespace

int distance(Type t, int slider, int strong, int weak, Color turn) {
    const auto& x = symmetry(slider);
#ifdef PARALLAX_FOUR
    const auto& plies = endgame::parallax_three.majors[t == Queen];
#else
    const auto& plies = get(t).plies;
#endif
    return int(plies[x.index][turn][x.map[strong]][x.map[weak]])-1;
}

bool minorEnding(const Position& p) {
    return p.population == 4 && !(p.byType[Pawn] | p.byType[Rook] | p.byType[Queen]) &&
           !(p.nonPawns(White) && p.nonPawns(Black));
}

void prepare(const Position& p) {
    if (!minorEnding(p)) return;
    switch (count(p.byType[Bishop])) {
        case 0: ensureBase<0>(); break;
        case 1: ensureBase<1>(); break;
        case 2: ensureBase<2>(); break;
    }
}

bool ready(const Position& p) {
    assert(minorEnding(p));
    return bases[count(p.byType[Bishop])].load(std::memory_order_acquire);
}

int minorDistance(int bishops, int a, int b, int strong, int weak, Color turn) {
    auto base = bases[bishops].load(std::memory_order_acquire);
    assert(base);
    return int(base->plies[turn][Minors::idx(a,b,strong)][symmetry(a).map[weak]])-1;
}

int score(const Position& p, int ply) {
    assert(applies(p));
    Color strong = p.nonPawns(White) ? White : Black;
    Color relativeTurn = Color(p.turn ^ strong);
    int d;
    if (p.population == 4) {
        int bishops = count(p.byType[Bishop]);
        int a = first(p.byType[bishops ? Bishop : Knight]);
        int b = first(p.nonPawns(strong) ^ bit(a));
        d = minorDistance(bishops, a, b, p.king(strong), p.king(~strong), relativeTurn);
    } else {
        Type t = p.byType[Rook] ? Rook : Queen;
        d = distance(t, first(p.byType[t]), p.king(strong), p.king(~strong), relativeTurn);
    }
    if (d < 0 || (d && d + p.halfmove > 100)) return 0;
    return (p.turn == strong ? 1 : -1) * (Mate - d - ply);
}

} // namespace parallax::matebase
