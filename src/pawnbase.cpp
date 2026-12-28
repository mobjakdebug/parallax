#include "pawnbase.hpp"
#include "kpk.hpp"
#include "matebase.hpp"
#include "symmetry.hpp"

#include <algorithm>
#include <array>
#include <mutex>

namespace parallax::pawnbase {
namespace {

// A slice fixes one pawn. Each word is a set of defending kings; the other
// piece and the attacking king index the words. A promotion or capture exits
// the slice, as does a pawn push to a previously solved rank. Only reversible
// moves participate in the fixed point, so its layers also give exact DTZ.
constexpr int Size = 64*64;
using Grid = std::array<Bits,Size>;
struct Slice {
    Grid lost{};
    std::uint8_t dtz[2][Size][64]{};
    void record(int index, Color turn, Bits states, int d) {
        while (states) dtz[turn][index][pop(states)] = d+1;
    }
};

using endgame::expand;

bool pawnWins(int pawn, int strong, int weak) {
    int flip = fileOf(pawn) >= 4 ? 7 : 0;
    return kpk::distance(pawn^flip,strong^flip,weak^flip,White);
}

// Only captures that save the defender block a win. Taking either pawn can
// concede a won KPK, and taking a promoted piece can leave a winning rook.
bool remainingWins(Type unit, int sq, int strong, int weak) {
    if (unit == Pawn) return pawnWins(sq,strong,weak);
    return unit == Rook || unit == Queen;
}

// With two minors the defending king can fork them even when neither is
// en prise on promotion. For the restricted set of positions where both
// major promotions stalemate, checking if the attacker can save the pair
// on the very next move suffices (exhaustively checked in tests/pawnbase).
// This avoids constructing an entire second mate base to solve one slice.
bool savePair(Type unit, int a, Type promoted, int b, int k, int w) {
    const Bits occ = bit(a) | bit(b) | bit(k);
    auto safe = [&](int x, int y, int z) {
        Bits danger = geo.king[w] & (bit(x) | bit(y));
        Bits next = bit(x) | bit(y) | bit(z);
        return !(danger & ~(geo.king[z] | attacks(unit,x,next,White) | attacks(promoted,y,next,White)));
    };
    Bits king = geo.king[k] & ~(geo.king[w] | occ | bit(w));
    while (king) if (safe(a,b,pop(king))) return true;
    Bits piece = attacks(unit,a,occ,White) & ~occ;
    while (piece) if (safe(pop(piece),b,k)) return true;
    piece = attacks(promoted,b,occ,White) & ~occ;
    while (piece) if (safe(a,pop(piece),k)) return true;
    return false;
}

// A knight or bishop can be the only winning promotion when *both* major
// pieces stalemate. This is rare enough to resolve only those bits left over
// by the two bit-parallel tests. This is an existence test for DTZ = 1,
// never a selector for an individual promotion at the root.
bool minorWins(Type unit, int to, int other, int king, int weak) {
    for (Type t : {Knight,Bishop}) {
        Bits occ = bit(to) | bit(other) | bit(king);
        Bits cover = geo.king[king] | attacks(unit,other,occ,White) | attacks(t,to,occ,White);
        Bits moves = geo.king[weak] & ~cover;
        if (!moves) {
            if (cover & bit(weak)) return true;
            continue;
        }
        if (moves & bit(other)) continue; // A lone minor cannot mate.
        // In the two-pawn case we have already excluded winning ordinary
        // pushes. In the remaining double stalemates a promotion that frees
        // the king without losing the other pawn suffices. This restricted
        // test avoids building KP+N and KP+B slices for unrelated files.
        if (unit == Pawn || unit >= Rook) return true;
        if (moves & bit(to)) continue;
        if (unit == t && (t == Knight || !((fileOf(to)+rankOf(to)+fileOf(other)+rankOf(other)) & 1)))
            continue;
        bool canKeep = true;
        while (moves && canKeep) canKeep = savePair(unit,other,t,to,king,pop(moves));
        if (canKeep) return true;
    }
    return false;
}

Bits promotion(Type unit, int to, int other, int king, Bits alreadyWon) {
    Bits occ = bit(to) | bit(other) | bit(king);
    Bits covered = geo.king[king] | attacks(unit,other,occ,White);
    Bits free = ~(geo.king[king] | occ);
    Bits capture = bit(to) & ~covered;
    if (capture && !remainingWins(unit,other,king,to)) free &= ~geo.king[to];
    Bits wins = 0;
    for (Type t : {Queen,Rook}) {
        Bits controlled = covered | attacks(t,to,occ,White);
        // A legal capture of the companion leaves KQK or KRK. Stalemate
        // depends on the slider chosen, hence both promotion choices.
        Bits targets = ~(controlled | bit(king));
        wins |= controlled | expand(targets);
    }
    const int from = to-8;
    const Bits before = bit(from) | bit(other) | bit(king);
    Bits stale = free & ~(wins | alreadyWon | before | geo.pawn[White][from] | attacks(unit,other,before,White));
    while (stale) {
        int weak = pop(stale);
        if (minorWins(unit,to,other,king,weak)) wins |= bit(weak);
    }
    return free & wins;
}

struct Row {
    Bits legal, forced, kingMoves, unitMoves, pushes;
    int id;
};

struct Builder {
    const Type unit;
    const int pawn;
    Slice& out;
    const Slice *next, *twice;
    Grid won{}, moreWins{}, moreLosses{};
    std::vector<Row> rows;

    Bits advance(int from, int other, int king, bool second, Bits alreadyWon = 0) const {
        int to = from+8;
        if (to == other || to == king) return 0;
        if (to >= 56) return promotion(unit,to,other,king,alreadyWon);
        int id = other*64+king;
        Bits wins = second ? out.lost[to*64+king] : next->lost[id];
        if (from < 16) {
            Bits jump = second ? out.lost[(to+8)*64+king] : twice->lost[id];
            wins |= jump & ~bit(to);
        }
        return wins;
    }

    void add(int b) {
        if (b == pawn) return;
        Bits pieces = bit(pawn) | bit(b);
        for (int k = 0; k < 64; ++k) {
            if (pieces & bit(k)) continue;
            int id = 64*b+k;
            Bits occ = pieces | bit(k);
            Bits guard = geo.king[k];
            Bits free = ~(guard | occ);
            Bits second = attacks(unit,b,occ,White);
            Bits check = second | geo.pawn[White][pawn];
            Bits legal = free & ~check;
            Bits capture = pieces & ~(guard | check);
            Bits rescue = capture;
            if ((capture & bit(b)) && pawnWins(pawn,k,b)) rescue ^= bit(b);
            if ((capture & bit(pawn)) && remainingWins(unit,b,k,pawn)) rescue ^= bit(pawn);
            Bits mobile = expand(legal | capture);
            Bits mate = free & check & ~mobile;
            out.lost[id] = mate;
            out.record(id,Black,mate,0);
            // Resolve ordinary pushes before a promotion: either winning
            // push gives the same DTZ of one, including a double step.
            Bits pushes = unit == Pawn && b < 48 ? advance(b,pawn,k,true) : 0;
            pushes |= advance(pawn,b,k,false,pushes);
            if (unit == Pawn && b >= 48) pushes |= advance(b,pawn,k,true,pushes);
            rows.push_back({legal,free & mobile & ~expand(rescue),guard & ~occ,
                            unit == Pawn ? 0 : second & ~occ,pushes,id});
        }
    }

    void solve() {
        for (int d = 1; ; ++d) {
            bool changed = false;
            for (const auto& row : rows) {
                int id = row.id;
                Bits open = row.legal & ~won[id];
                Bits reach = d == 1 ? row.pushes : 0;
                if (open & ~reach) {
                    Bits king = row.kingMoves;
                    while (king) reach |= out.lost[(id & ~63)+pop(king)];
                    // A legal defending king cannot be on a ray that the
                    // companion could traverse: it would already be in check.
                    Bits piece = row.unitMoves;
                    while (piece) reach |= out.lost[(id & 63)+64*pop(piece)];
                }
                moreWins[id] = open & reach;
                Bits escape = expand(open);
                moreLosses[id] = row.forced & ~escape & ~out.lost[id];
                changed |= bool(moreWins[id] | moreLosses[id]);
            }
            if (!changed) break;
            for (const auto& row : rows) {
                int id = row.id;
                won[id] |= moreWins[id];
                out.lost[id] |= moreLosses[id];
                out.record(id,White,moreWins[id],d);
                out.record(id,Black,moreLosses[id],d);
            }
        }
        rows.clear();
    }

    void run() {
        if (unit == Pawn) {
            // With two pawns the second also moves in only one direction.
            // Complete its higher ranks before considering a lower one.
            rows.reserve(64);
            for (int b = 55; b >= 8; --b) { add(b); solve(); }
        } else {
            rows.reserve(Size);
            for (int b = 0; b < 64; ++b) add(b);
            solve();
        }
    }
};

struct Entry {
    std::once_flag once;
    std::unique_ptr<Slice> data;
    std::atomic<bool> published{false};
};
Entry cache[5][24];

Entry& entry(Type unit, int pawn) {
    assert(unit >= Pawn && unit <= Queen && fileOf(pawn) < 4 && pawn >= 8 && pawn < 56);
    return cache[unit-1][(rankOf(pawn)-1)*4+fileOf(pawn)];
}

const Slice* get(Type unit, int pawn) {
    auto& e = entry(unit,pawn);
    if (!e.published.load(std::memory_order_acquire)) std::call_once(e.once,[&] {
        const auto* next = pawn < 48 ? get(unit,pawn+8) : nullptr;
        const auto* twice = pawn < 16 ? get(unit,pawn+16) : nullptr;
        auto data = std::make_unique<Slice>();
        Builder builder{unit,pawn,*data,next,twice,{},{},{},{}};
        builder.run();
        e.data = std::move(data);
        e.published.store(true,std::memory_order_release);
    });
    return e.data.get();
}

struct Index {
    Color strong;
    Type unit;
    int pawn, other, flip;
    explicit Index(const Position& p) {
        assert(ending(p));
        strong = p.pieces(White,Pawn) ? White : Black;
        int a = first(p.byType[Pawn]);
        int b = first(p.occupied() ^ p.byType[King] ^ bit(a));
        unit = type(p.board[b]);
        // Keep the fixed pawn on the same file after *either* pawn pushes.
        // On a shared file the leading pawn can never be overtaken.
        if (unit == Pawn && (fileOf(b) < fileOf(a) ||
            (fileOf(b) == fileOf(a) && relative(strong,b) > relative(strong,a)))) std::swap(a,b);
        flip = (strong == White ? 0 : 56) ^ (fileOf(a) >= 4 ? 7 : 0);
        pawn = a^flip;
        other = b^flip;
    }
    int lookup(const Position& p) const {
        return distance(unit,pawn,other,p.king(strong)^flip,p.king(~strong)^flip,Color(p.turn^strong));
    }
};

// A promotion resets the fifty-move counter. Classify its actual successor:
// stalemate, a hanging piece, or a drawn pair of minors can overturn the win.
std::optional<bool> promotedWin(const Position& q, bool build) {
    if (q.insufficient() || !q.hasMove()) return false; // Mate handled by the caller.
    if (q.byType[Queen] | q.byType[Rook]) {
        // A surviving major wins against the bare king. If it can be taken
        // immediately, probe what remains, including a possible winning KPK.
        MoveList replies;
        q.generate(replies, true);
        for (Move m : replies) if (q.tactical(m)) {
            auto next = q.after(m);
            if (next.insufficient() || (kpk::applies(next) && !kpk::score(next))) return false;
        }
        return true;
    }
    if (ending(q)) {
        if (!build && !ready(q)) return {};
        return Index(q).lookup(q) >= 0;
    }
    if (!build && !matebase::ready(q)) return {};
    matebase::prepare(q);
    return matebase::score(q,1) != 0;
}

} // namespace

int distance(Type unit, int pawn, int other, int strong, int weak, Color turn) {
    if (fileOf(pawn) >= 4) { pawn ^= 7; other ^= 7; strong ^= 7; weak ^= 7; }
    return int(get(unit,pawn)->dtz[turn][64*other+strong][weak])-1;
}

void prepare(const Position& p) {
    if (!ending(p)) return;
    Index idx(p);
    get(idx.unit,idx.pawn);
}

bool ready(const Position& p) {
    if (!ending(p)) return false;
    Index idx(p);
    return entry(idx.unit,idx.pawn).published.load(std::memory_order_acquire);
}

int score(const Position& p, int ply) {
    Index idx(p);
    auto side = idx.strong;
    int d = idx.lookup(p);
    if (d < 0 || (d && d + p.halfmove > 100)) return 0;
    if (!d) return -Mate+ply;
    int progress = rankOf(idx.pawn);
    if (idx.unit == Pawn) progress += rankOf(idx.other);
    return (p.turn == side ? 1 : -1) * (1200 + value[idx.unit] + 64*progress - d);
}

std::optional<Result> root(const Game& game, const std::vector<Move>& allowed, int lines, bool build) {
    const auto& p = game.pos;
    if (!ending(p) || allowed.empty() || p.halfmove >= 100 || game.threefold())
        return {};
    const int sign = p.turn == Index(p).strong ? 1 : -1;
    // Distance to the next irreversible move or mate, not distance to mate.
    // In particular do not announce a mate just because promotion is forced.
    constexpr int Win = 25000;
    Result result;
    result.tbHits = 1;
    // Mate takes priority over progress, even on the hundredth ply. A safe
    // major promotion often needs no table construction at all.
    if (lines == 1) {
        for (Move m : allowed) {
            const Position q = p.after(m);
            if (q.check() && !q.hasMove()) {
                result.best = m;
                result.lines.push_back({Mate-1,{m}});
                return result;
            }
            if (!result.best && m.promo() >= Rook && promotedWin(q,false).value_or(false))
                result.best = m;
        }
        if (result.best) {
            result.lines.push_back({Win-1,{result.best}});
            return result;
        }
    }
    if (!build && !ready(p)) return {};
    if (build) prepare(p);
    for (Move m : allowed) {
        Position q = p.after(m);
        int v = 0;
        if (lines != 1 && q.check() && !q.hasMove()) v = Mate-1;
        else if (q.halfmove < 100 && !q.threefold(game.keys)) {
            if (m.promo()) {
                auto win = promotedWin(q,build);
                if (!win) return {};
                if (*win) v = Win-1;
            } else if (q.population == 3) {
                // Only the bare king can capture. A surviving minor draws.
                if ((q.byType[Queen] | q.byType[Rook]) || (kpk::applies(q) && kpk::score(q))) v = 1-Win;
            } else {
                const int d = Index(q).lookup(q);
                if (d >= 0 && d + q.halfmove <= 100) v = sign * (Win - (q.halfmove ? d+1 : 1));
            }
        }
        result.lines.push_back({v,{m}});
    }
    std::stable_sort(result.lines.begin(), result.lines.end(), [](const Line& a, const Line& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.pv[0].promo() > b.pv[0].promo();
    });
    result.best = result.lines.front().pv.front();
    result.lines.resize(std::clamp(lines,1,int(result.lines.size())));
    return result;
}

} // namespace parallax::pawnbase
