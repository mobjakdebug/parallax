#include "evaluate.hpp"
#include "features.hpp"
#include "kpk.hpp"

namespace parallax {
namespace {
struct Pair { int mg, eg; };
constexpr Pair weights[] = {
#include "linear.inc"
};
static_assert(std::size(weights) == features::Size);

struct Sum {
    int mg = 0, eg = 0;
    void add(int f, int n) {
        mg += weights[f].mg * n;
        eg += weights[f].eg * n;
    }
};

// Force progress in a won bare-king ending. The learned models rarely see
// these positions because players typically resign before that point.
int conversion(const Position& p, Color strong) {
    int a = p.king(strong), b = p.king(~strong);
    int edge = 6 - features::wing(b) - features::wing(b >> 3);
    if (p.pieces(strong, Bishop) && p.pieces(strong, Knight) && !(p.byType[Queen] | p.byType[Rook])) {
        int bsq = first(p.pieces(strong, Bishop));
        int corner = (fileOf(bsq) + rankOf(bsq)) % 2 ? 7 : 0;
        edge = 7 - std::min(features::distance(b, corner), features::distance(b, 63 - corner));
    }
    return (strong == p.turn ? 1 : -1) *
           (1200 + std::abs(net::material(p)) + 35*edge - 12*features::distance(a, b));
}

// Against a bare king, a rook, a queen, or a pair of complementary minor
// pieces still wins with extra pawns on the board. Quiet positions of this
// kind are scarce in analysis archives because they are mostly mate scores.
bool matingMaterial(const Position& p) {
    if (p.byType[Queen] | p.byType[Rook]) return true;
    if (p.byType[Bishop] && p.byType[Knight]) return true;
    constexpr Bits dark = 0xaa55aa55aa55aa55ULL;
    return (p.byType[Bishop] & dark) && (p.byType[Bishop] & ~dark);
}
} // namespace

int linear(const Position& p) {
    Sum total;
    features::extract(p, total);
    int phase = features::phase(p);
    int score = (total.mg * phase + total.eg * (24 - phase)) / (24 * 8);
    return p.turn == White ? score : -score;
}

template<class Value>
static int evaluateWith(const Position& p, Value valueOfPosition) {
    if (kpk::applies(p)) return kpk::score(p);
    if (p.population == 4 && p.wrongBishopDraw()) return 0;
    if (!p.byType[Pawn] && p.insufficient()) return 0;
    if (!multiple(p.byColor[White]) || !multiple(p.byColor[Black])) {
        Color strong = multiple(p.byColor[White]) ? White : Black;
        if (matingMaterial(p)) return conversion(p,strong);
        if (!p.byType[Pawn]) return count(p.byType[Knight]) >= 3 ? conversion(p,strong) : 0;
    }
    int score = valueOfPosition();
    if (p.halfmove > 70) score = score * std::max(0, 110 - p.halfmove) / 40;
    return std::clamp(score, -20000, 20000);
}

int evaluate(const Position& p, const net::Accumulator* acc) {
    return evaluateWith(p,[&] { return acc ? acc->score(p) : linear(p); });
}

#ifndef PARALLAX_NO_PLAYNET
int evaluate(const Position& p, const playnet::Accumulator& acc) {
    return evaluateWith(p,[&] { return acc.score(p); });
}
#endif
} // namespace parallax
