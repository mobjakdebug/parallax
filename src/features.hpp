#pragma once

#include "board.hpp"

#include <algorithm>
#include <cmath>

namespace parallax::features {

// The same feature extractor is instantiated for integer inference and for
// the sparse design matrix used by the trainer. All indices are side-relative.
enum Index {
    Material,                          // 5
    Square = Material + 5,             // 6 x 8 ranks x 4 folded files
    Mobility = Square + 192,           // N, B, R, Q (up to 27 moves)
    PawnPair = Mobility + 4 * 28,
    Isolated = PawnPair + 8,
    Doubled = Isolated + 8,
    Backward = Doubled + 4,
    Chain = Backward + 8,
    Lever = Chain + 8,
    Passed = Lever + 8,
    PassedFree = Passed + 8,
    PassedSafe = PassedFree + 8,
    PassedUs = PassedSafe + 8,
    PassedThem = PassedUs + 8,
    Candidate = PassedThem + 8,
    Outpost = Candidate + 8,
    RookFile = Outpost + 4,
    RookSeventh = RookFile + 3,
    BishopPair,
    BishopPawns,
    Trapped,
    MinorBehindPawn,
    RookBehindPasser,
    Center,
    Space,
    Hanging,
    Weak = Hanging + 5,
    Threat = Weak + 5,                 // 6 attackers x 5 victims
    KingShield = Threat + 30,          // 3 files x 4 distances
    Storm = KingShield + 12,
    OpenKing = Storm + 12,
    KingRing,
    KingPressure,
    Overloaded,
    VirtualMobility,
    SafeCheck,
    Castle = SafeCheck + 4,
    Tempo,
    Size
};

inline constexpr int Units[] = {0, 0, 1, 1, 2, 4, 0};
inline int phase(const Position& p) {
    return std::min(24, count(p.byType[Knight] | p.byType[Bishop]) +
                        count(p.byType[Rook])*2 + count(p.byType[Queen])*4);
}
inline int distance(int s, int t) {
    return std::max(std::abs(fileOf(s)-fileOf(t)), std::abs(rankOf(s)-rankOf(t)));
}
inline int wing(int sq) { return std::min(fileOf(sq), 7 - fileOf(sq)); }
inline Bits forward(Color c, Bits b) { return c == White ? b << 8 : b >> 8; }
inline Bits span(Color c, Bits b) {
    b = forward(c, b);
    if (c == White) { b |= b << 8; b |= b << 16; b |= b << 32; }
    else { b |= b >> 8; b |= b >> 16; b |= b >> 32; }
    return b;
}
inline Bits adjacent(Bits b) { return ((b & ~FileA) >> 1) | ((b & ~FileH) << 1); }

struct Activity {
    Bits control[7]{};
    Bits once = 0, twice = 0, ring = 0;
    int weight = 0, attackers = 0;
    void mark(Type t, Bits a) {
        twice |= a & once;
        once |= a;
        control[t] |= a;
        if (a & ring) {
            constexpr int intensity[] = {0, 1, 2, 2, 3, 5, 0};
            weight += intensity[t];
            ++attackers;
        }
    }
};

template<class Sink>
void extract(const Position& p, Sink& out) {
    Activity act[2];
    const Bits occ = p.occupied();
    for (Color us : {White, Black}) {
        auto add = [&](int f, int n = 1) { out.add(f, us == White ? n : -n); };
        const Color them = ~us;
        const int k = p.king(us), enemyKing = p.king(them);
        const Bits friends = p.pieces(us, Pawn), enemies = p.pieces(them, Pawn);
        const Bits support = pawnAttacks(us, friends), danger = pawnAttacks(them, enemies);
        const Bits left = (friends & ~FileA) >> 1, right = (friends & ~FileH) << 1;
        const Bits futureDanger = span(them, adjacent(enemies));
        const Bits front = span(us, friends);
        const Bits rear = span(them, friends);
        const Bits enemyFront = span(them, enemies);
        auto& a = act[us];
        a.ring = geo.king[enemyKing] | bit(enemyKing);
        a.mark(King, geo.king[k]);
        a.mark(Pawn, support);
        a.twice |= forward(us, left & right);
        if (p.turn == us) add(Tempo);
        if (p.rights & (3 << (us * 2))) add(Castle);
        add(Square + (King-1)*32 + 4 * rankOf(relative(us, k)) + wing(k));
        Bits pawns = friends;
        while (pawns) {
            int s = pop(pawns), r = rankOf(relative(us, s)), f = wing(s);
            Bits sq = bit(s), next = forward(us, sq), file = FileA << fileOf(s);
            add(Square + 4*r + f);
            if (left & sq) add(PawnPair + r);
            if (support & sq) add(Chain + r);
            if (danger & sq) add(Lever + r);
            if (!(friends & adjacent(file))) add(Isolated + 2*f + !(file & enemies));
            else if (!(adjacent(front | friends) & sq) && (danger & next)) add(Backward + r);
            if (rear & sq) add(Doubled + f);
            if (!((enemyFront | rear) & sq)) {
                if (!(futureDanger & sq)) {
                    add(Passed + r);
                    if (!(occ & next)) {
                        add(PassedFree + r);
                        if (!(danger & next)) add(PassedSafe + r);
                    }
                    add(PassedUs + r, distance(k, first(next)) - 3);
                    add(PassedThem + r, distance(enemyKing, first(next)) - 3);
                    if (span(them, sq) & p.pieces(us, Rook)) add(RookBehindPasser);
                } else if ((support | left | right) & sq) add(Candidate + r);
            }
        }
        // Pawn shelter and storm, measured on the king's file and its neighbors.
        const int center = std::clamp(fileOf(k), 1, 6);
        Bits zone = span(us, bit(k)) | bit(k);
        zone |= adjacent(zone);
        for (int j = 0; j < 3; ++j) {
            int f = center + j - 1;
            Bits file = FileA << f;
            auto dist = [&](Bits b) {
                b &= file & zone;
                if (!b) return 3;
                int s = us == White ? first(b) : 63 - std::countl_zero(b);
                return std::min(3, rankOf(relative(us,s)) - rankOf(relative(us,k)));
            };
            int index = f == fileOf(k) ? 0 : wing(f) < wing(fileOf(k)) ? 4 : 8;
            add(KingShield + index + dist(friends));
            add(Storm + index + dist(enemies));
            if (!(file & p.byType[Pawn])) add(OpenKing);
        }

        if (multiple(p.pieces(us, Bishop))) add(BishopPair);
        for (Type t : {Pawn, Knight, Bishop, Rook, Queen}) {
            Bits all = p.pieces(us, t);
            if (!all) continue;
            add(Material + int(t) - 1, count(all));
            if (t == Pawn) continue;
            while (all) {
                int s = pop(all), r = rankOf(relative(us, s)), f = wing(s);
                Bits sq = bit(s), moves = attacks(t, s, occ, us);
                a.mark(t, moves);
                add(Square + (t-1)*32 + 4*r + f);
                int mobility = count(moves & ~p.byColor[us] & ~danger);
                add(Mobility + 28*(t-Knight) + mobility);
                if (t == Bishop) {
                    constexpr Bits dark = 0xaa55aa55aa55aa55ULL;
                    add(BishopPawns, count(friends & (sq & dark ? dark : ~dark)));
                }
                if (t == Knight || t == Bishop) {
                    if (r >= 3 && r <= 5 && !(futureDanger & sq))
                        add(Outpost + 2*(t-Knight) + bool(support & sq));
                    if (forward(us, sq) & p.byType[Pawn]) add(MinorBehindPawn);
                }
                if (t == Rook) {
                    Bits file = FileA << fileOf(s);
                    if (!(file & friends)) add(RookFile + bool(file & enemies));
                    if (moves & p.pieces(us, Rook)) add(RookFile + 2);
                    if (r == 6 && rankOf(relative(us, enemyKing)) >= 6) add(RookSeventh);
                    if (mobility < 4 && wing(k) > f && (fileOf(k)<4) == (fileOf(s)<4)) add(Trapped);
                }
            }
        }
    }
    for (Color us : {White, Black}) {
        auto add = [&](int f, int n = 1) { out.add(f, us == White ? n : -n); };
        const auto& a = act[us];
        const auto& b = act[~us];
        Bits attacked = a.once & (p.byColor[~us] & ~p.byType[King]);
        while (attacked) {
            int s = pop(attacked);
            auto v = type(p.board[s]);
            if (!(b.once & bit(s))) add(Hanging + int(v) - 1);
            else if ((a.twice & ~b.twice) & bit(s)) add(Weak + int(v) - 1);
            for (int t = Pawn; t <= King; ++t) if (a.control[t] & bit(s)) {
                add(Threat + 5*(t-1) + v-1);
                break;
            }
        }
        constexpr Bits core = 0x0000001818000000ULL;
        add(Center, count(core & a.twice));
        add(Space, count((us == White ? 0x00003c3c3c000000ULL : 0x0000003c3c3c0000ULL)
                         & a.once & ~b.control[Pawn] & ~p.byType[Pawn]));
        const int k = p.king(~us);
        Bits rook = rookAttacks(k, occ), bishop = bishopAttacks(k, occ);
        add(VirtualMobility, count((rook | bishop) & ~p.byColor[~us]));
        add(KingRing, count(a.ring & a.once));
        add(Overloaded, count(a.ring & a.twice & ~b.twice));
        add(KingPressure, std::min(a.weight * std::max(0, a.attackers - 1), 70));
        Bits safe = (~b.once | (a.twice & ~b.twice & b.control[King])) & ~p.byColor[us];
        if (safe & a.control[Knight] & geo.knight[k]) add(SafeCheck);
        if (safe & a.control[Bishop] & bishop) add(SafeCheck + 1);
        if (safe & a.control[Rook] & rook) add(SafeCheck + 2);
        if (safe & a.control[Queen] & (rook | bishop)) add(SafeCheck + 3);
    }
}

} // namespace parallax::features
