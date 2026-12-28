// Exact four-piece mate under the fifty-move rule. A layer contains all
// reversible moves for fixed material and pawn squares. Give the players
// one more reversible ply per sweep. A capture or pawn move resets the
// clock, so its successor is constant throughout a layer.
#include "solve.hpp"
#include "matebase.hpp"
#include "pawnmate.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace parallax::four {
namespace {

constexpr Placement empty = [] { Placement v{}; v.fill(Illegal); return v; }();
constexpr Values absent{empty,empty};

// Change perspective and charge one ply, keeping a draw at zero.
inline int backUp(int child) { return (child > 0) - (child < 0) - child; }

struct Dictionary {
    Curves& curves;
    std::unordered_map<Bits,unsigned> index;
    // Most positions have a single transition. Avoid hashing this case.
    std::array<std::array<unsigned,256>,101> firstStep{};
    explicit Dictionary(Curves& out) : curves(out) {}

    unsigned append(unsigned previous, int remaining, int value) {
        auto& cached = firstStep[remaining][Byte(value)];
        if (!previous && cached) return cached;
        auto& steps = curves.steps;
        const Bits key = (Bits(previous)<<16) | (remaining<<8) | Byte(value);
        auto [it,added] = index.emplace(key,unsigned(steps.size()));
        if (added) {
            auto prev = steps[previous];
            if (!value || value == Illegal || (value == Mated) != (remaining == 0) ||
                (127-std::abs(value))%2 != (value > 0) ||
                (previous && (remaining <= prev.remaining || value*prev.strength <= 0 ||
                              std::abs(value) <= std::abs(prev.strength))))
                throw std::logic_error("inconsistent four-piece mate distance");
            // The first decisive deadline is also the signed distance to
            // the first irreversible move or checkmate under optimal DTZ play.
            int dtz = previous ? prev.dtz : !remaining ? Mated : value > 0 ? remaining : -remaining;
            steps.push_back({previous,remaining,value,dtz});
        }
        if (!previous) cached = it->second;
        return it->second;
    }
};

// Magnitude after leaving a three-piece position. The remaining piece is
// always White in this frame. A last-rank capture must choose a promotion;
// the rook can win where the queen would stalemate.
int strength(Type t, int a, int k, int w, Color turn) {
    if (t == Pawn) {
        if (a >= 56) return std::max(strength(Queen,a,k,w,turn),strength(Rook,a,k,w,turn));
        int flip = fileOf(a) >= 4 ? 7 : 0;
        int d = kpk::mateDistance(a^flip,k^flip,w^flip,turn,100);
        return d ? 127-d : 0;
    }
    if (t < Rook) return 0;
    int d = matebase::distance(t,a,k,w,turn);
    return d < 0 ? 0 : 127-d;
}

struct Row {
    int id, b, k;
    Bits king, first, second;
    Values exits = absent;
    void add(Color side, int w, int child) {
        exits[side][w] = std::min(exits[side][w],Score(child));
    }
    void add(Color side, Bits states, int child) {
        while (states) add(side,pop(states),child);
    }
};

// Each placement holds all possible locations of the black king. Minimize
// the opponent's result, treating an illegal destination (+127) as absent.
void merge(Placement& result, const Placement& source) {
    for (int w = 0; w < 64; ++w) result[w] = std::min(result[w],source[w]);
}
template<int Mask, bool Diagonal>
void reflected(Placement& result, const Placement& source) {
    for (int w = 0; w < 64; ++w) {
        int s = w^Mask;
        if constexpr (Diagonal) s = fileOf(s)*8 + rankOf(s);
        result[w] = std::min(result[w],source[s]);
    }
}
void orient(Placement& result, const Placement& source, const endgame::Symmetry& s) {
    // Use compile-time permutations so the compiler can vectorize them.
    switch (s.mask + s.transpose) {
        case 0: merge(result,source); break;
        case 1: reflected<0,true>(result,source); break;
        case 7: reflected<7,false>(result,source); break;
        case 8: reflected<7,true>(result,source); break;
        case 56: reflected<56,false>(result,source); break;
        case 57: reflected<56,true>(result,source); break;
        case 63: reflected<63,false>(result,source); break;
        case 64: reflected<63,true>(result,source); break;
        default: throw std::logic_error("unknown symmetry");
    }
}

struct Layer {
    const Tables& tables;
    Dictionary& dict;
    Type x, y;
    bool pair;
    std::vector<Values>& out;
    std::vector<Values> current, next;
    std::vector<Row> rows;
    // A vertex is one (row, turn) pair. Record its incoming reversible
    // moves so a changed row only wakes up predecessors in the next sweep.
    std::vector<int> starts, parents, updates;
    std::vector<Byte> due;
    Layer(const Tables& db, Dictionary& paths, Type a, Type b, std::vector<Values>& dest, int n)
        : tables(db), dict(paths), x(a), y(b), pair(db.pair), out(dest), current(n,absent), next(n,absent) {
        rows.reserve(n);
    }

    Bits validBlack(int b, int k, Bits occ) const {
        // A black slider might attack White's king. Only a black king
        // between the two endpoints can then obstruct the check.
        if (pair || !(attacks(y,b,occ,Black) & bit(k))) return ~Bits(0);
        return geo.between[b][k];
    }
    void captures(Row& r, int a, Bits white, Bits black, Bits fromA, Bits fromB) const {
        int b = r.b, k = r.k;
        if (pair) {
            Bits loose = ~(geo.king[k] | fromA | fromB);
            if (loose & bit(a)) r.add(Black,black & geo.king[a],strength(y,b,k,a,White));
            if (loose & bit(b)) r.add(Black,black & geo.king[b],strength(x,a,k,b,White));
            return;
        }
        if (geo.king[k] & bit(b)) {
            Bits states = white & ~geo.king[b];
            while (states) {
                int w = pop(states);
                r.add(White,w,-strength(x,a,b,w,Black));
            }
        }
        if (fromA & bit(b)) {
            Bits states = white;
            while (states) {
                int w = pop(states);
                r.add(White,w,-strength(x,b,k,w,Black));
            }
        }
        if (!(geo.king[k] & bit(a))) r.add(Black,black & geo.king[a],-strength(y,b^56,a^56,k^56,Black));
        if (fromB & bit(a)) {
            Bits states = black & ~geo.between[b][a];
            while (states) {
                int w = pop(states);
                r.add(Black,w,-strength(y,a^56,w^56,k^56,Black));
            }
        }
    }
    void pushes(Row& r, Color side, int from, Type other, int b, Bits occ, Bits states, bool second = false) const {
        int step = side == White ? 8 : -8, k = r.k;
        int n = rankOf(relative(side,from)) == 1 ? 2 : 1;
        for (int i = 1; i <= n; ++i) {
            int to = from+i*step;
            if (occ & bit(to)) break;
            states &= ~bit(to);
            Bits valid = states;
            if (side == White) valid &= validBlack(b,k,(occ ^ bit(from)) | bit(to));
            while (valid) {
                int w = pop(valid);
                auto result = [&](Type t) {
                    if (second) return tables.probe(other,b,t,to,k,w,~side);
                    return tables.probe(t,to,other,b,k,w,~side);
                };
                if (rankOf(relative(side,to)) == 7) {
                    for (Type t : {Queen,Rook,Bishop,Knight}) r.add(side,w,result(t));
                } else {
                    int child = result(Pawn);
                    // The normal entry for two pawns omits en passant. Add
                    // that legal alternative for the opponent on a double push.
                    if (i == 2 && !pair && other == Pawn && (geo.pawn[side][to-step] & bit(b))) {
                        int ep = side == White ? strength(Pawn,(to-step)^56,w^56,k^56,Black)
                                               : strength(Pawn,to-step,k,w,Black);
                        child = std::max(child,backUp(-ep));
                    }
                    r.add(side,w,child);
                }
            }
        }
    }
    void add(int id, int a, int b, int k) {
        if (a == b || a == k || b == k) return;
        Bits occ = bit(a) | bit(b) | bit(k), free = ~(occ | geo.king[k]);
        Bits fromA = attacks(x,a,occ,White), fromB = attacks(y,b,occ,pair ? White : Black);
        Bits white = free & ~fromA & ~(pair ? fromB : 0), black = free & validBlack(b,k,occ);
        Bits states = white;
        while (states) current[id][White][pop(states)] = 0;
        states = black;
        while (states) current[id][Black][pop(states)] = 0;
        Row& r = rows.emplace_back();
        r.id = id;
        r.k = k;
        r.b = b;
        r.king = geo.king[k] & ~occ;
        r.first = x == Pawn ? 0 : fromA & ~occ;
        r.second = y == Pawn ? 0 : fromB & ~occ;
        captures(r,a,white,black,fromA,fromB);
        if (x == Pawn) pushes(r,White,a,y,b,occ,white);
        if (y == Pawn) {
            if (pair) pushes(r,White,b,x,a,occ,white,true);
            else pushes(r,Black,b,x,a,occ,black & ~fromA,true);
        }
    }

    Placement reach(const Row& r, Color side) const {
        Placement v = r.exits[side];
        if (side == White) {
            Bits m = r.king;
            while (m) merge(v,current[(r.id & ~63)+pop(m)][Black]);
            m = r.first;
            while (m) {
                int a = pop(m);
                orient(v,current[Index::orbit(a,r.b,r.k)][Black],endgame::symmetry(a));
            }
            m = pair ? r.second : 0;
            while (m) merge(v,current[(r.id & ~(63*64))+64*pop(m)][Black]);
        } else {
            // Take the minimum over eight adjacent king squares, with a
            // horizontal pass followed by one rank up and one rank down.
            const auto& here = current[r.id][White];
            Placement sides;
            for (int rank = 0; rank < 64; rank += 8) {
                sides[rank] = here[rank+1];
                sides[rank+7] = here[rank+6];
                for (int f = 1; f < 7; ++f) sides[rank+f] = std::min(here[rank+f-1],here[rank+f+1]);
            }
            merge(v,sides);
            merge(sides,here);
            for (int w = 8; w < 64; ++w) v[w] = std::min(v[w],sides[w-8]);
            for (int w = 0; w < 56; ++w) v[w] = std::min(v[w],sides[w+8]);
            Bits m = pair ? 0 : r.second;
            while (m) {
                int s = pop(m);
                const auto& other = current[(r.id & ~(63*64))+64*s][White];
                Bits blocked = geo.between[r.b][s];
                if (!blocked) merge(v,other);
                else {
                    Placement tmp = other;
                    while (blocked) tmp[pop(blocked)] = Illegal;
                    merge(v,tmp);
                }
            }
        }
        return v;
    }

    template<class Link>
    void edges(Link link) const {
        for (const Row& r : rows) {
            int white = 2*r.id, black = white+1;
            Bits m = r.king;
            while (m) link(2*((r.id & ~63)+pop(m))+Black,white);
            m = r.first;
            while (m) link(2*Index::orbit(pop(m),r.b,r.k)+Black,white);
            m = r.second;
            while (m) {
                int child = (r.id & ~(63*64)) + 64*pop(m);
                link(2*child+(pair ? Black : White),pair ? white : black);
            }
            link(white,black); // Black's king moves within a row.
        }
    }
    void connect() {
        int n = 2*int(current.size());
        starts.assign(n+1,0);
        due.assign(n,1);
        edges([&](int child, int) { ++starts[child+1]; });
        for (int i = 0; i < n; ++i) starts[i+1] += starts[i];
        parents.resize(starts.back());
        auto cursor = starts;
        edges([&](int child, int parent) { parents[cursor[child]++] = parent; });
    }

    void solve(int base) {
        // Checkmate on the last permissible move takes precedence over a
        // draw. A check is an illegal position with the other side to move.
        for (const auto& r : rows) for (Color c : {White,Black}) {
            auto moves = reach(r,c);
            auto& start = current[r.id];
            for (int w = 0; w < 64; ++w) {
                if (start[c][w] == Illegal || moves[w] != Illegal || start[~c][w] != Illegal) continue;
                start[c][w] = Mated;
                dict.curves.ids[base+r.id][c][w] = dict.append(0,0,Mated);
            }
        }
        connect();
        for (int left = 1; left <= 100; ++left) {
            updates.clear();
            for (const auto& r : rows) for (Color c : {White,Black}) {
                int key = 2*r.id+c;
                if (due[key] != left) continue;
                auto moves = reach(r,c);
                auto& old = current[r.id][c];
                auto& fresh = next[r.id][c];
                for (int w = 0; w < 64; ++w)
                    fresh[w] = old[w] == Illegal || moves[w] == Illegal ? old[w] : Score(backUp(moves[w]));
                if (fresh == old) continue;
                updates.push_back(key);
                auto& ids = dict.curves.ids[base+r.id][c];
                for (int w = 0; w < 64; ++w) if (fresh[w] != old[w])
                    ids[w] = dict.append(ids[w],left,fresh[w]);
            }
            if (updates.empty()) break;
            // Do not let a later row see two plies in a single sweep.
            for (int key : updates) {
                current[key/2][key%2] = next[key/2][key%2];
                for (int i = starts[key]; i < starts[key+1]; ++i) due[parents[i]] = Byte(left+1);
            }
        }
        for (const auto& r : rows) {
            out[base+r.id] = current[r.id];
            current[r.id] = next[r.id] = absent;
        }
        rows.clear();
    }
};
} // namespace

Curves Tables::build(Type x, Type y) {
    int n = Index::rows(x,y);
    auto& dest = material[Index::material(pair,x,y)];
    dest.resize(n,absent);
    Curves result(n);
    Dictionary dict(result);
    if (x != Pawn) {
        Layer layer(*this,dict,x,y,dest,n);
        for (int a = 0; a < 32; ++a) if (fileOf(a) <= rankOf(a))
            for (int b = 0; b < 64; ++b) for (int k = 0; k < 64; ++k)
                layer.add(Index::orbit(a,b,k),a,b,k);
        layer.solve(0);
    } else {
        Layer layer(*this,dict,x,y,dest,y == Pawn ? 64 : 4096);
        for (int a = 55; a >= 8; --a) if (fileOf(a) < 4) {
            if (y == Pawn) {
                for (int j = 8; j < 56; ++j) {
                    int b = pair ? 63-j : j;
                    if (a == b) continue;
                    for (int k = 0; k < 64; ++k) layer.add(k,a,b,k);
                    layer.solve(Index::pawns(a,b,0,y));
                }
            } else {
                for (int b = 0; b < 64; ++b) for (int k = 0; k < 64; ++k)
                    layer.add(64*b+k,a,b,k);
                layer.solve(Index::pawns(a,0,0,y));
            }
        }
    }
    return result;
}

} // namespace parallax::four
