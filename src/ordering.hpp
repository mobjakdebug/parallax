#pragma once

#include "board.hpp"

namespace parallax::ordering {

// A quiet-move prior for the search. Each feature is a table index, so no
// child position or neural inference is needed. Sparse weights are shared
// across both colors and left/right reflections for the route feature.
enum Index {
    Route, From = Route + 3*32*64, To = From + 3*6*64,
    Exposure = To + 3*6*64, Context = Exposure + 6*16*16,
    KingDelta = Context + 6*16*16, Size = KingDelta + 6*256
};

struct Map {
    Bits pawns, minors, majors, covered, passed, kingZone, danger;
    int phase, king, flip;
    CheckMap checks;
    explicit Map(const Position& p) : checks(p) {
        auto them = ~p.turn;
        auto other = p.byColor[them];
        const auto occ = p.occupied();
        king = p.king(them);
        kingZone = geo.king[king];
        covered = pawnAttacks(p.turn,p.pieces(p.turn,Pawn));
        pawns = pawnAttacks(them,p.pieces(them,Pawn));
        minors = 0;
        Bits pieces = other & p.byType[Knight];
        while (pieces) minors |= geo.knight[pop(pieces)];
        pieces = other & p.byType[Bishop];
        while (pieces) minors |= bishopAttacks(pop(pieces),occ);
        majors = 0;
        pieces = other & p.byType[Rook];
        while (pieces) majors |= rookAttacks(pop(pieces),occ);
        danger = pawns | minors | majors;
        majors |= kingZone;
        pieces = other & p.byType[Queen];
        while (pieces) majors |= attacks(Queen,pop(pieces),occ,them);
        Bits span = p.pieces(them,Pawn);
        span |= ((span & ~FileH) << 1) | ((span & ~FileA) >> 1);
        if (p.turn == White) { span >>= 8; span |= span >> 8; span |= span >> 16; span |= span >> 32; }
        else { span <<= 8; span |= span << 8; span |= span << 16; span |= span << 32; }
        passed = ~span & p.pieces(p.turn,Pawn);
        phase = (p.population >= 13) + (p.population >= 24);
        flip = 56*p.turn;
    }
    int risk(int sq) const {
        return ((pawns >> sq) & 1) | (((minors >> sq) & 1) << 1) |
               (((majors >> sq) & 1) << 2) | (((covered >> sq) & 1) << 3);
    }
    static int offset(int sq) { return sq + (sq & 56); }
    std::array<int,6> indices(const Position& p, Move m, bool givesCheck) const {
        int a = m.from(), b = m.to(), pc = type(p.board[a])-1;
        int rel = flip ^ (fileOf(a) >= 4 ? 7 : 0);
        int r = a^rel, t = b^rel, end = risk(b);
        int mask = int(givesCheck) | (int(m.flag() == Move::Castle) << 1) |
                   (int(bool(passed & bit(a))) << 2) | (int(bool(kingZone & bit(b))) << 3);
        return {Route + phase*2048 + (rankOf(r)*4 + fileOf(r))*64 + t,
                From + (phase*6+pc)*64 + (a^flip), To + (phase*6+pc)*64 + (b^flip),
                Exposure + (pc*16 + risk(a))*16 + end,
                Context + (pc*16+mask)*16 + end,
                KingDelta + pc*256 + 128 + offset(t)-offset(king^rel)};
    }
};

} // namespace parallax::ordering
