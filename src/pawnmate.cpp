#include "pawnmate.hpp"
#include "kpk.hpp"
#include "matebase.hpp"
#include "threeformat.hpp"

#include <algorithm>
#include <atomic>
#include <map>
#include <stdexcept>

namespace parallax::kpk {
namespace {

using Curve = PawnMates::Curve;
using Grid = std::array<std::array<std::uint8_t,64>,64>;
using Dictionary = std::map<Curve, int>;
constexpr int None = 255;
#ifndef PARALLAX_FOUR
std::atomic<const PawnMates*> runtimeMates{nullptr};
#endif

// A winning push either promotes or enters an already solved pawn rank.
// Check *both* slider promotions: there are queen stalemates and rook mates.
int push(const PawnMates& db, int pawn, int strong, int weak) {
    if (distance(pawn,strong,weak,White) != 1) return None;
    int best = None;
    if (rankOf(pawn) == 6) {
        for (Type t : {Queen,Rook}) {
            int d = matebase::distance(t,pawn+8,strong,weak,Black);
            if (d >= 0) best = std::min(best,1+d);
        }
    } else {
        for (int step = 1; step <= (rankOf(pawn) == 1 ? 2 : 1); ++step) {
            int to = pawn+8*step;
            if (to == strong || to == weak) break;
            int i = endgame::ThreeData::pawnIndex(to);
            if (int d = db.probe(i,Black,strong,weak,100)) best = std::min(best,1+d);
        }
    }
    if (best == None) throw std::logic_error("KPK winning push has no mate");
    return best;
}

void solve(PawnMates& db, int pawn, Dictionary (&dict)[2]) {
    const int index = endgame::ThreeData::pawnIndex(pawn);
    Grid advance, mate[2]{};
    Curve paths[2][64][64]{};
    for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b)
        advance[a][b] = std::uint8_t(push(db,pawn,a,b));

    // Reversible moves alternate the side to move. A push is always made
    // by White in this frame. Thus only one side can improve per deadline.
    for (int left = 1; left <= 100; ++left) {
        const Color side = (left & 1) ? White : Black;
        bool changed = false;
        for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b) {
            int firstPush = distance(pawn,a,b,side);
            if (!firstPush || firstPush > left) continue;
            int best = 0;
            if (side == White) {
                best = advance[a][b];
                Bits next = geo.king[a];
                while (next) if (int d = mate[Black][pop(next)][b]) best = std::min(best,d+1);
            } else {
                // DTZ proves that Black cannot take the pawn or force a draw.
                Bits next = geo.king[b] & ~(geo.king[a] | geo.pawn[White][pawn]);
                while (next) {
                    int d = mate[White][a][pop(next)];
                    if (!d) throw std::logic_error("KPK defender can escape");
                    best = std::max(best,d+1);
                }
            }
            auto& old = mate[side][a][b];
            if (best == old) continue;
            auto& path = paths[side][a][b];
            int step = (left-firstPush)/2;
            if (!best || best >= None || (best & 1) != (side == White) ||
                (old && best > old) || step >= int(path.size()))
                throw std::logic_error("invalid KPK mate curve");
            old = std::uint8_t(best);
            std::fill(path.begin()+step,path.end(),old);
            changed = true;
        }
        if (!changed) break;
    }
    for (Color c : {White,Black}) for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b) {
        const auto& curve = paths[c][a][b];
        if (bool(distance(pawn,a,b,c)) != bool(curve[0])) throw std::logic_error("missing KPK mate");
        if (!curve[0]) continue;
        auto [it, inserted] = dict[c].emplace(curve,int(dict[c].size())+1);
        int id = it->second;
        if (id > 255) throw std::logic_error("too many KPK mate curves");
        if (inserted) db.curves[c][id] = curve;
        db.ids[index][c][a][b] = std::uint8_t(id);
    }
}

} // namespace

const PawnMates& buildMates() {
    static const PawnMates db = [] {
        PawnMates data{};
        Dictionary dict[2];
        for (int rank = 6; rank; --rank) for (int file = 0; file < 4; ++file)
            solve(data,rank*8+file,dict);
        return data;
    }();
    return db;
}

bool matesReady() {
#ifdef PARALLAX_FOUR
    return true;
#else
    return runtimeMates.load(std::memory_order_acquire) != nullptr;
#endif
}

void prepareMates() {
#ifndef PARALLAX_FOUR
    runtimeMates.store(&buildMates(),std::memory_order_release);
#endif
}

int mateDistance(int pawn, int strong, int weak, Color turn, int remaining) {
    int dtz = distance(pawn,strong,weak,turn);
    if (!dtz || dtz > remaining) return 0;
#ifdef PARALLAX_FOUR
    const auto& data = endgame::parallax_three.pawnMates;
#else
    const auto* runtime = runtimeMates.load(std::memory_order_acquire);
    assert(runtime);
    const auto& data = *runtime;
#endif
    return data.probe(endgame::ThreeData::pawnIndex(pawn),turn,strong,weak,remaining-dtz);
}

int mateDistance(const Position& p) {
    Coordinates x(p);
    int d = mateDistance(x.pawn,x.strong,x.weak,x.turn,100-p.halfmove);
    return x.turn == White ? d : -d;
}

} // namespace parallax::kpk
