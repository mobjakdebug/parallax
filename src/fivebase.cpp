#include "fivebase.hpp"

#ifdef PARALLAX_FIVE
#include "endgame.hpp"
#include "fiveformat.hpp"
#include "fourbase.hpp"

namespace parallax::five {
namespace {
extern "C" const Byte parallax_five[];

// The extra piece, friendly rook and enemy rook occupy a, b and c.
int lookup(const Position& p, Color owner, Type x, int a, int b, int c) {
    int k = p.king(owner), w = p.king(~owner), frame;
    if (x == Pawn) {
        const int flip = (owner == Black ? 56 : 0) ^ (fileOf(a) >= 4 ? 7 : 0);
        a ^= flip; b ^= flip; c ^= flip; k ^= flip; w ^= flip;
        frame = 4*(rankOf(a)-1)+fileOf(a);
        a = k;
    } else {
        const auto& s = endgame::symmetry(k);
        frame = s.index;
        a = s.map[a]; b = s.map[b]; c = s.map[c]; w = s.map[w];
        reduce(x,s.map[k],a,b,c,w);
    }
    const auto start = offset(parallax_five+4*stream(x,frame));
    assert(start >= 4*Streams);
    return Reader(parallax_five+start).read(location(a,b,c,w,stored(x)));
}

int rank(const Game& g, const Position& q) {
    const int d = q.population == 4 ? four::distance(q) : distance(q);
    if (d == Mated) return Mate-1;
    if (!d || q.halfmove+std::abs(d) > 100 || q.threefold(g.keys)) return 0;
    const int plies = q.halfmove ? 1+std::abs(d) : 1;
    return (d > 0 ? -1 : 1) * (endgame::Win-plies);
}

bool hasClaims(const Game& game) {
    const int n = int(game.keys.size());
    const int first = std::max(0,n-1-game.pos.halfmove);
    for (int i = first+4; i < n; ++i)
        for (int j = i-4; j >= first; j -= 2)
            if (game.keys[i] == game.keys[j]) return true;
    return false;
}
} // namespace

int distance(const Position& p) {
    assert(applies(p));
    const auto us = count(p.byColor[White]) == 3 ? White : Black;
    const int b = first(p.pieces(us,Rook)), c = first(p.pieces(~us,Rook));
    const int a = first(p.byColor[us] & ~p.byType[King] & ~bit(b));
    const Type x = type(p.board[a]);
    if (Color(p.turn ^ us) == stored(x)) return lookup(p,us,x,a,b,c);

    // A capture enters the four-piece tables. Every other move is a
    // reversible transition to a stored position of the same material.
    MoveList moves;
    p.generate(moves);
    if (!moves.n) return p.check() ? Mated : 0;
    int best = -101;
    for (Move m : moves) {
        const auto q = p.after(m);
        int d;
        if (q.population == 4) d = four::distance(q);
        else {
            assert(q.halfmove && !m.promo());
            auto next = [&](int s) { return m.from() == s ? m.to() : s; };
            d = lookup(q,us,x,next(a),next(b),next(c));
        }
        if (d == Mated || (d < 0 && !q.halfmove)) return 1;
        // Larger proximity is better. A quiet move into a 100-ply win or
        // loss leaves insufficient time for that result on a fresh clock.
        int proximity = q.halfmove ? 100-std::abs(d) : 100;
        best = std::max(best,((d < 0)-(d > 0))*proximity);
    }
    return best ? (best > 0 ? 101 : -101)-best : 0;
}

int scoreAfterReset(const Position& p, int ply) {
    assert(!p.halfmove);
    int d = distance(p);
    if (d == Mated) return ply-Mate;
    return ((d > 0)-(d < 0)) * (endgame::Win-ply);
}

std::optional<Result> root(const Game& g, const std::vector<Move>& allowed, int lines, bool detail) {
    if (!applies(g.pos) || g.pos.halfmove >= 100 || g.threefold() || allowed.empty()) return {};
    // An optimal DTZ strategy strictly decreases the remaining distance
    // until a reset. A prior singleton therefore cannot be visited twice
    // more. With an existing pair, decline any unproved decisive line:
    // even a defense off the reported PV could claim a draw.
    if (hasClaims(g)) for (Move m : allowed) {
        const auto q = g.pos.after(m);
        if (!q.halfmove) continue;
        const int s = rank(g,q);
        if (s && s != Mate-1) return {};
    }
    return endgame::ranked(g,allowed,lines,detail,rank);
}
} // namespace parallax::five
#endif
