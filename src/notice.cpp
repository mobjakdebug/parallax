#include "notice.hpp"
#include "features.hpp"

namespace parallax::notice {
namespace {
int center(int s) { return features::wing(s) + features::wing(rankOf(s)); }
int worth(Type t) { return std::min(value[t] / 100, 10); }
}

Context::Context(const Position& pos, Move prev) : p(pos), last(prev) {
    count = parallax::count(p.occupied());
    opening = count >= 28 && p.fullmove <= 12;
    hazards = pawnAttacks(~p.turn, p.pieces(~p.turn, Pawn));
    threatened = 0;
    Bits ours = p.byColor[p.turn];
    while (ours) {
        int s = pop(ours);
        Bits by = p.attackers(s, ~p.turn, p.occupied());
        if (!by) continue;
        int t = Pawn;
        while (!(by & p.byType[t])) ++t;
        if (t < type(p.board[s]) || !p.attacked(s, p.turn, p.occupied())) threatened |= bit(s);
    }
}

Features::Features(const Context& ctx, Move m) : Features(ctx,m,ctx.p.after(m)) {}

Features::Features(const Context& ctx, Move m, const Position& child) {
    const auto& p = ctx.p;
    const Color us = p.turn, them = ~us;
    const int a = m.from(), b = m.to(), from = relative(us, a), dest = relative(us, b);
    Type t = type(p.board[a]), v = p.victim(m);
    Type after = m.promo() ? m.promo() : t;
    to = Dense + 64 * (t - 1) + dest;
    combination = Dense + 2*Locations + (t-1)*6 + v;
    book = ctx.opening;
    Bits attacksNew = attacks(after, b, child.occupied(), us);
    Bits attacksOld = attacks(t, a, p.occupied(), us);
    Bits threats = attacksNew & ~attacksOld & child.byColor[them];
    Bits minor = p.byType[Knight] | p.byType[Bishop];
    Bits dangerous = threats & (p.byType[Queen] | p.byType[Rook] | minor);
    Bits lost = ctx.threatened & ~bit(a);
    const bool escapes = ctx.threatened & bit(a);
    int see = p.see(m);
    int rank = rankOf(dest);
    int i = 0;
    auto set = [&](int n) { assert(i < Dense); x[i++] = std::int8_t(n); };
    set(child.check());
    set(v != Empty);
    set(worth(v));
    set(m.flag() == Move::Castle);
    set(m.flag() == Move::EnPassant);
    set(m.promo() == Queen);
    set(m.promo() && m.promo() != Queen);
    set(ctx.last && b == ctx.last.to());
    set(ctx.last && b == ctx.last.to() && v != Empty && t == v);
    set(escapes);
    set(escapes ? worth(t) : 0);
    set(bool(attacksNew & lost));
    set(bool(attacksNew & ~attacksOld & lost));
    set(bool(dangerous));
    set(bool(threats & p.byType[Queen]));
    set(bool(threats & p.byType[Rook]));
    set(multiple(dangerous));
    set(bool(threats & p.byType[Pawn]));
    set(child.attacked(b, us, child.occupied()));
    set(child.attacked(b, them, child.occupied()));
    set(bool(bit(b) & ctx.hazards));
    set(see < 0);
    set(see > 0);
    set(std::clamp(see / 100, -10, 10));
    set(std::min(0, std::max(-10, see / 100)));
    set(see == 0 && v != Empty);
    set(v && t == v);
    set(t == Pawn && v);
    set(t == Pawn && rank >= 5);
    set(t == Pawn && rank == 6);
    set(t == Pawn && rank - rankOf(from) == 2);
    set(t == Knight || t == Bishop);
    set((t == Knight || t == Bishop) && rankOf(from) == 0);
    set(t == King && ctx.count > 20);
    set(t == King && ctx.count <= 12);
    set(t == Rook && rankOf(from) == rank);
    set(center(b) - center(a));
    set(rank - rankOf(from));
    set(features::distance(a,b));
    set(features::distance(a,p.king(them)) - features::distance(b,p.king(them)));
    set(parallax::count(attacksNew & ~child.byColor[us]) - parallax::count(attacksOld & ~p.byColor[us]));
    set(bool(attacksNew & geo.king[p.king(them)]));
    set(bool(attacksNew & geo.king[p.king(us)]));
    set(bool(ctx.last && (attacksNew & bit(ctx.last.to()))));
    set(t == Pawn && !(features::span(them, p.pieces(them, Pawn) | features::adjacent(p.pieces(them, Pawn))) & bit(b)));
    set(t == Pawn && bool(features::adjacent(bit(b)) & p.pieces(us, Pawn)));
    set(t == Pawn && bool(bit(b) & pawnAttacks(us, child.pieces(us, Pawn))));
    set(t == Pawn && v && features::wing(b) > features::wing(a));
    assert(i == Dense);
}

void logits(const Context& context, const MoveList& moves, const Weights& w, float* result) {
    for (int i = 0; i < moves.n; ++i) result[i] = Features(context, moves[i]).score(w);
}

} // namespace parallax::notice
