#include "threebase.hpp"
#include "endgame.hpp"
#include "kpk.hpp"
#include "matebase.hpp"
#include "pawnmate.hpp"

namespace parallax::three {
namespace {
int rank(const Game& g, const Position& q) {
    if (q.insufficient() || q.threefold(g.keys)) return 0;
    if (!kpk::applies(q) || kpk::matesReady()) return -score(q,1);
    // Only a cold lightweight build needs DTZ at a three-piece root.
    const int d = kpk::distance(q);
    if (!d || q.halfmove+std::abs(d) > 100) return 0;
    return (d > 0 ? -1 : 1) * (endgame::Win-1-(q.halfmove ? std::abs(d) : 0));
}
} // namespace

// Probe destinations directly during PV recovery. Illegal king placements
// have no winning distance, and taking the last piece can only draw. Keep
// the normal generation order so tied continuations are reproducible.
Move step(const Position& p, int plies) {
    assert(p.population == 3 && !p.rights && plies > 0);
    int unit = first(p.occupied() ^ p.byType[King]);
    Type kind = type(p.board[unit]);
    Color owner = color(p.board[unit]);
    int a = p.king(owner), b = p.king(~owner);
    Color next = p.turn == owner ? Black : White;
    int need = plies - 1;
    int k = p.king(p.turn);
    Bits targets = geo.king[k];
    if (kind == Pawn) {
        int flip = (owner == Black ? 56 : 0) ^ (fileOf(unit) >= 4 ? 7 : 0);
        int pawn = unit ^ flip;
        // Zero means drawn in KPK. Only a promotion can mate in one.
        if (need) while (targets) {
            int to = pop(targets);
            int x = next == Black ? to : a, y = next == Black ? b : to;
            if (kpk::mateDistance(pawn,x^flip,y^flip,next,99-p.halfmove) == need) return Move(k,to);
        }
        if (next == White) return {};
        int advance = owner == White ? 8 : -8;
        if (p.board[unit+advance]) return {};
        if (rankOf(pawn) == 6) {
            for (auto flag : {Move::PromoteQ,Move::PromoteR}) {
                Move m(unit,unit+advance,flag);
                if (matebase::distance(m.promo(),m.to(),a,b,next) == need) return m;
            }
        } else if (need) {
            Bits pushes = bit(unit+advance);
            if (rankOf(pawn) == 1 && !p.board[unit+2*advance]) pushes |= bit(unit+2*advance);
            while (pushes) {
                int to = pop(pushes);
                if (kpk::mateDistance(to^flip,a^flip,b^flip,next,100) == need) return Move(unit,to);
            }
        }
    } else {
        assert(kind == Rook || kind == Queen);
        while (targets) {
            int to = pop(targets);
            int x = next == Black ? to : a, y = next == Black ? b : to;
            if (matebase::distance(kind,unit,x,y,next) == need) return Move(k,to);
        }
        if (next == Black) {
            targets = attacks(kind,unit,p.occupied(),owner) & ~p.occupied();
            while (targets) {
                int to = pop(targets);
                if (matebase::distance(kind,to,a,b,next) == need) return Move(unit,to);
            }
        }
    }
    return {};
}

int score(const Position& p, int ply) {
    if (kpk::applies(p)) {
        int d = kpk::mateDistance(p);
        if (!d) return 0;
        int plies = std::abs(d)+ply;
        return (d > 0 ? 1 : -1) * ((plies < MaxPly ? Mate : endgame::Win)-plies);
    }
    return p.population == 3 && matebase::applies(p) ? matebase::score(p,ply) : 0;
}

std::optional<Result> root(const Game& game, const std::vector<Move>& allowed, int lines, endgame::ProofBudget& work) {
    const auto& p = game.pos;
    if (p.population != 3 || p.rights || !(p.byType[Pawn] | p.byType[Rook] | p.byType[Queen])) return {};
    if (kpk::applies(p) && !kpk::matesReady()) return endgame::ranked(game,allowed,lines,true,rank);
    return endgame::mateRoot(game,allowed,lines,true,work,[](const Position& q) { return score(q,0); });
}
} // namespace parallax::three
