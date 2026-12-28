#include "intent.hpp"
#include "features.hpp"

namespace parallax::intent {
namespace {

int unit(Piece pc) { return std::min(10,value[type(pc)]/100); }

int cheapest(const Position& p, Bits b) {
    if (!b) return 0;
    int t = Pawn;
    while (!(p.byType[t] & b)) ++t;
    return std::min(10,value[t]/100);
}

int highest(const Position& p, Bits b) {
    if (!b) return 0;
    int t = Queen;
    while (t && !(p.byType[t] & b)) --t;
    return value[t]/100;
}

} // namespace

Features::Features(const notice::Context& ctx, Move m) {
    const auto& p = ctx.p;
    auto us = p.turn, them = ~us;
    const int f = m.from(), t = m.to();
    int a = relative(us,f), b = relative(us,t), pc = type(p.board[f])-1;
    index[0] = Origin + 64*pc + a;
    index[1] = Destination + 64*pc + b;
    index[2] = Route + 64*a + b;
    index[3] = Capture + 6*pc + p.victim(m);
    index[4] = Last + (ctx.last ? relative(us,ctx.last.to()) : 64);
    index[5] = Kind + pc;
    const auto q = p.after(m);
    notice::Features prior(ctx,m,q);
    std::copy_n(prior.x,notice::Dense,x);
    int i = notice::Dense;
    auto add = [&](int y) { assert(i < Dense); x[i++] = std::int8_t(y); };
    const Bits occ = q.occupied();
    const auto k = q.king(them), own = q.king(us);
    const Bits ours = q.byColor[us], theirs = q.byColor[them];
    const Bits major = q.byType[Queen] | q.byType[Rook];
    const Bits minor = q.byType[Knight] | q.byType[Bishop];
    const Bits valuable = major | minor;
    const Bits old = attacks(type(p.board[f]),f,p.occupied(),us);
    const Bits now = attacks(type(q.board[t]),t,occ,us);
    const Bits added = now & ~old;
    const Bits lost = old & ~now;
    const Bits supports = q.attackers(t,us,occ), defenders = q.attackers(t,them,occ);
    const Bits atRisk = ctx.threatened & ~bit(f);
    const Bits targets = added & theirs & valuable;
    const Bits mates = added & ours & valuable;
    const Bits nearKing = geo.king[k] | bit(k);
    const Bits nearOwn = geo.king[own] | bit(own);
    int usCost = unit(q.board[t]);
    int theirCost = cheapest(q,defenders);
    add(1);
    add(ctx.opening);
    add((p.population-16)/4);
    add((features::phase(p)-12)/4);
    add(std::clamp((us == White ? p.material : -p.material)/160,-6,6));
    add(std::min(6,p.fullmove/5));
    add(p.check());
    add(!p.byType[Queen]);
    add(usCost);
    add(ctx.last ? unit(p.board[ctx.last.to()]) : 0);
    add(count(ctx.threatened));
    add(highest(p,atRisk));
    add(count(supports));
    add(count(defenders));
    add(cheapest(q,supports));
    add(theirCost);
    add(theirCost && theirCost < usCost);
    add(!supports && defenders);
    add(multiple(defenders) && !multiple(supports));
    add(bool(p.attackers(f,us,p.occupied())));
    add(bool(p.attackers(f,them,p.occupied())));
    add(count(nearKing & added));
    add(count(nearKing & lost));
    add(count(nearOwn & added));
    add(count(nearOwn & lost));
    add(count(targets));
    add(highest(q,targets));
    add(highest(q,mates));
    add(highest(q,now & atRisk));
    add(highest(q,lost & atRisk));
    add(highest(q,atRisk & ~now));
    add(count(added & ours));
    add(count(lost & ours));
    add(count(added & ~occ)/2);
    add(count(now & ~ours & ~ctx.hazards)/2);
    add(features::distance(t,k));
    add(features::distance(t,own));
    add(ctx.last ? features::distance(t,ctx.last.to()) : 0);
    add(bool(ctx.last && (old & bit(ctx.last.to()))));
    add(bool(ctx.last && (added & bit(ctx.last.to()))));
    add(bool(geo.between[own][k] & bit(t)));
    add(bool(geo.line[k][1] & bit(t)));
    add(bool(geo.line[k][0] & bit(t)));
    add(bool(geo.through[k][t] & (major | q.byType[Bishop]) & ours & ~bit(t)));
    add(bool(bit(t) & (Rank1 | Rank8)));
    add(bool(ctx.last && (q.byType[Pawn] & bit(ctx.last.to()))));
    add(bool(q.checkers() & ~bit(t)));
    add(bool(now & theirs & q.byType[Pawn] & ~pawnAttacks(them,q.pieces(them,Pawn))));
    assert(i == Dense);
}

Coefficients condition(const Position& p, int rating) {
    float t = (rating-1550)/1100.f;
    float phase = (p.population-17)/15.f;
    return {1.f,t,phase,phase*t,t*t-.2f,std::clamp((11-p.fullmove)/7.f,0.f,1.f)};
}

Mid combine(const Network& w, const Coefficients& mix) {
    Mid y{};
    for (int i = 0; i < Channels; ++i) for (int j = 0; j < Hidden; ++j) y[j] += mix[i]*w.output[i][j];
    return y;
}

static void embed(const Network& w, const Features& f, Vector& a) {
    a.fill(0);
    for (int i = 0; i < Dense; ++i) {
        if (!f.x[i]) continue;
        for (int j = 0; j < Width; ++j) a[j] += float(f.x[i])*w.embedding[i][j];
    }
    for (auto key : f.index) for (int j = 0; j < Width; ++j) a[j] += w.embedding[key][j];
    for (auto& v : a) v = std::clamp(v,0.f,4.f);
}

float Forward::compute(const Network& w, const Features& f, const Mid& output) {
    embed(w,f,a);
    float value = 0;
    for (int i = 0; i < Hidden; ++i) {
        float h = w.offset[i];
        for (int j = 0; j < Width; ++j) h += w.projection[i][j]*a[j];
        b[i] = std::clamp(h,0.f,6.f);
        value += output[i]*b[i];
    }
    return value;
}

#ifndef PARALLAX_TRAIN_INTENT
namespace {
alignas(64) constexpr Network weights = {
#ifdef PARALLAX_INTENT
#include PARALLAX_INTENT
#else
#include "intent.inc"
#endif
};

// Inference is frequent during a scan: project all hidden channels in
// parallel. Each channel keeps the trainer's original accumulation order.
alignas(64) constexpr auto columns = [] {
    std::array<Mid,Width> out{};
    for (int j = 0; j < Width; ++j) for (int k = 0; k < Hidden; ++k)
        out[j][k] = weights.projection[k][j];
    return out;
}();
} // namespace

void logits(const notice::Context& context, const MoveList& moves, int rating, float* scores) {
    Mid output = combine(weights,condition(context.p,rating));
    for (int i = 0; i < moves.n; ++i) {
        Vector a;
        embed(weights,Features(context,moves[i]),a);
        Mid b = weights.offset;
        for (int j = 0; j < Width; ++j) for (int k = 0; k < Hidden; ++k)
            b[k] += a[j]*columns[j][k];
        float score = 0;
        for (int k = 0; k < Hidden; ++k) score += output[k]*std::clamp(b[k],0.f,6.f);
        scores[i] = score;
    }
}
#endif
} // namespace parallax::intent
