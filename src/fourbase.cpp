#include "fourbase.hpp"

#ifdef PARALLAX_FOUR
#include "endgame.hpp"
#include "fourformat.hpp"
#include "kpk.hpp"
#include "pawnmate.hpp"
#include "threebase.hpp"

namespace parallax::four {
namespace {
extern "C" const Byte parallax_four[];

template<bool MateProbe>
int lookup(const Position& p) {
    // Use the owner of the smaller piece as White. For equal opposing
    // pieces fold both turns into the side-to-move stream.
    Bits men = p.occupied() ^ p.byType[King];
    int a = pop(men), b = first(men);
    Type x = type(p.board[a]), y = type(p.board[b]);
    bool pair = color(p.board[a]) == color(p.board[b]);
    if (x > y || (!pair && x == y && color(p.board[a]) != p.turn)) {
        std::swap(x,y);
        std::swap(a,b);
    }
    Color owner = color(p.board[a]);
    int k = p.king(owner), w = p.king(~owner);
    if (x == Pawn && owner == Black) { a ^= 56; b ^= 56; k ^= 56; w ^= 56; }
    Diagram d{a,b,k,w,x,y,pair,Color(p.turn ^ owner)};
    d.reduce();
    int slot = 2*Index::material(pair,x,y) + d.turn;
    auto start = offset(parallax_four+4*slot);
    assert(start >= 8*Groups);
    Stream stream(parallax_four+start);
    auto id = stream.read(d.address(stream.mode));
    if constexpr (MateProbe) return stream.mate(id,100-p.halfmove);
    return stream.distance(id);
}

} // namespace

int distance(const Position& p) {
    assert(applies(p));
    int d = lookup<false>(p);
    if (p.ep != NoSquare) {
        if (Bits from = p.epSources()) {
            auto q = p.after(Move(first(from),p.ep,Move::EnPassant));
            return kpk::score(q) ? 1 : std::max(d,0);
        }
    }
    return d;
}

int score(const Position& p, int ply) {
    assert(applies(p));
    // Signed proximity is zero for a draw, -127 for immediate checkmate.
    int s = lookup<true>(p);
    if (p.ep != NoSquare) {
        if (Bits from = p.epSources()) {
            auto q = p.after(Move(first(from),p.ep,Move::EnPassant));
            // The capturer owns the remaining pawn. Its distance is
            // negative from the next player's perspective, or zero.
            int d = kpk::mateDistance(q);
            s = std::max(s,d ? 126+d : 0);
        }
    }
    if (!s) return 0;
    int plies = ply + 127-std::abs(s);
    return (s > 0 ? 1 : -1) * ((plies < MaxPly ? Mate : endgame::Win)-plies);
}

std::optional<Result> root(const Game& game, const std::vector<Move>& allowed, int lines, bool practical,
                           endgame::ProofBudget& work) {
    if (!applies(game.pos)) return {};
    return endgame::mateRoot(game,allowed,lines,practical,work,[](const Position& q) {
        return applies(q) ? score(q,0) : three::score(q,0);
    });
}
} // namespace parallax::four
#endif
