#include "search.hpp"
#include "book.hpp"
#include "endgame.hpp"
#include "evaluate.hpp"
#include "fourbase.hpp"
#include "fivebase.hpp"
#include "intent.hpp"
#include "kpk.hpp"
#include "matebase.hpp"
#include "ordering.hpp"
#include "pawnbase.hpp"
#include "pawnmate.hpp"
#include "perception.hpp"
#include "table.hpp"
#include "syzygy.hpp"
#include "threebase.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numeric>
#include <thread>

namespace parallax {
namespace {

using Clock = std::chrono::steady_clock;
using Score = std::int16_t;
constexpr int MaxHistory = 16384;

bool ratingSearch(const Options& opts, const Limits& limits) {
    return opts.limitStrength && !limits.infinite && !limits.mate;
}

struct Budget {
    Clock::time_point start = Clock::now();
    std::atomic<bool>& external;
    std::atomic<bool> finished{false};
    std::atomic<std::uint64_t> total{0};
    std::atomic<std::uint64_t> tbHits{0};
    std::uint64_t nodeLimit;
    bool solo = true;
    bool pawnMates = kpk::matesReady();
    bool ratingMinors = false;
    std::int64_t soft = -1, hard = -1;
    const std::atomic<bool>* pondering;
    std::atomic<std::int64_t> hit{-1};

    Budget(const Limits& l, const Options& opts, Color us, std::atomic<bool>& stop)
        : external(stop), nodeLimit(l.nodes), pondering(l.pondering) {
        if (l.infinite) return;
        if (l.moveTime >= 0) {
            hard = std::max<std::int64_t>(1, l.moveTime - std::min<std::int64_t>(opts.overhead, l.moveTime/5));
        } else if (l.time[us] >= 0) {
            const auto available = std::max<std::int64_t>(1, l.time[us] - opts.overhead);
            auto target = available / (l.movesToGo > 0 ? std::min(42,l.movesToGo+1) : 32) + 3*l.inc[us]/4;
            soft = std::clamp<std::int64_t>(target, 1, available);
            hard = std::min(available, std::max(soft, std::min(5*soft, available/3)));
        }
    }
    std::int64_t elapsed() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    }
    bool stopped() const {
        return finished.load(std::memory_order_relaxed) || external.load(std::memory_order_relaxed);
    }
    std::int64_t spent() {
        if (!pondering) return elapsed();
        if (pondering->load(std::memory_order_relaxed)) return 0;
        auto first = hit.load(std::memory_order_relaxed);
        if (first < 0) {
            auto now = elapsed();
            if (hit.compare_exchange_strong(first, now, std::memory_order_relaxed)) return 0;
        }
        return elapsed()-first;
    }
    bool checkTime() {
        if (hard >= 0 && spent() >= hard) finished.store(true, std::memory_order_relaxed);
        return stopped();
    }
    bool stopProof() { return stopped() || (hard >= 0 && spent() >= hard); }
};

// Keep the history arrays between searches. A bounded update gives recently
// useful moves more weight, while a run of cutoffs cannot overflow the table.
struct History {
    Score quiet[2][4][4096]{};
    Score captures[1024][7]{};
    // Only quiet moves update continuation history. Read missing rows
    // through the immutable no-predecessor row until their first update.
    struct Continuation {
        static constexpr int Size = (piece(Black,King)+1)*64;
        alignas(64) Score rows[Size][Size];
        std::uint16_t index[Size]{};

        Continuation() { std::fill_n(rows[0],Size,0); }
        const Score* operator[](int previous) const { return rows[index[previous]]; }
        Score& cell(int previous, int next) {
            assert(previous > 0 && previous < Size && next >= 0 && next < Size);
            if (!index[previous]) {
                std::fill_n(rows[previous],Size,0);
                index[previous] = previous;
            }
            return rows[previous][next];
        }
    } continuation;
    Score correction[2][16384]{};
    Score pieceCorrection[2][2][8192]{};
    Score sequenceCorrection[2][16384]{};
    Move counter[1024]{};

    static void adjust(Score& entry, int delta) {
        delta = std::clamp(delta, -MaxHistory, MaxHistory);
        entry += delta - int(entry)*std::abs(delta)/MaxHistory;
    }
    static int structure(const Position& p, Color c) {
        Bits pieces = p.byColor[c] & ~p.byType[Pawn];
        return int((pieces * 0x9e3779b97f4a7c15ULL) >> 51);
    }
    int corrected(const Position& p, int raw, int sequence) const {
        int bias = 2*correction[p.turn][p.pawnKey & 16383];
        for (Color c : {White, Black}) bias += pieceCorrection[p.turn][c][structure(p,c)];
        if (sequence) bias += sequenceCorrection[p.turn][sequence];
        return raw + bias/454;
    }
    void correct(const Position& p, int d, int error, int sequence) {
        auto update = [&](Score& term) {
            term += std::min(16, d+1) * (std::clamp(error, -120, 120)*128 - term) / 128;
        };
        update(correction[p.turn][p.pawnKey & 16383]);
        for (Color c : {White, Black}) update(pieceCorrection[p.turn][c][structure(p,c)]);
        if (sequence) update(sequenceCorrection[p.turn][sequence]);
    }
};

struct Frame {
    Position pos;
    bool valid = false;
    Move incoming{};
    Bits checks = 0;
    int previous = 0, sequence = 0, sincePass = 0;
    int eval = Infinity;
    Bits danger = 0;
    Move killers[2]{};
    Move pv[MaxPly];
    int length = 0;

    void prepend(Move best, const Frame& child) {
        pv[0] = best;
        length = 1 + child.length;
        std::copy_n(child.pv, child.length, pv + 1);
    }
};

inline int indexOf(const Position& p, Move m) { return p.board[m.from()]*64 + m.to(); }
inline int butterfly(Move m) { return m.raw & 4095; }
// Keep repetition keys independent of the reversible halfmove count. Late
// endgame evaluations, however, must not leak into a fresh position in the TT.
inline Bits tableKey(const Position& p) {
    return p.halfmove < 70 ? p.key : p.key ^ (Bits(p.halfmove) * 0x9e3779b97f4a7c15ULL);
}

// Learning one history for a square pair confuses a retreat under attack
// with the same retreat in a safe position. Split by danger at both ends.
inline int risk(Bits d, Move m) { return ((d >> m.from()) & 1) | (((d >> m.to()) & 1) << 1); }

Bits danger(const Position& p) {
    Color them = ~p.turn;
    Bits b = pawnAttacks(them, p.pieces(them, Pawn));
    Bits pieces = p.pieces(them, Knight);
    while (pieces) b |= geo.knight[pop(pieces)];
    pieces = p.pieces(them, Bishop);
    while (pieces) b |= bishopAttacks(pop(pieces), p.occupied());
    pieces = p.pieces(them, Rook);
    while (pieces) b |= rookAttacks(pop(pieces), p.occupied());
    return b;
}

struct Ordered {
    struct Item {
        Move m;
        bool safe;
        int score;
        Item() = default;
        Item(Move m_, int s) : m(m_), safe(false), score(s) {}
    };
    Item items[256];
    int n = 0;
    // Between the good captures/killers and the losing captures. Quiet
    // moves are not ordered at all when the first stage produces a cutoff.
    static constexpr int Pending = 59999;
    bool scored = false;

    Ordered() = default;
    Ordered(const MoveList& list, Frame* ss, Move hash, const History& hist, int ply = 0) {
        prepare(list,ss,hash,hist);
        if (ss->checks) quietScores(0,ss,hist,ply,0);
    }
    void prepare(const MoveList& list, const Frame* ss, Move hash, const History& hist) {
        const Position& p = ss->pos;
        for (Move m : list) {
            int score;
            if (m == hash) score = 10000000;
            else if (p.tactical(m)) {
                Type v = p.victim(m), t = type(p.board[m.from()]);
                score = 24*value[v] - int(t)*60 + hist.captures[indexOf(p,m)][v];
                if (m.promo()) score += 30*value[m.promo()];
                bool good = value[v] >= value[t] || m.promo() == Queen || p.seeAtLeast(m, -45);
                score += good ? 100000 : -100000;
            } else if (ss->killers[0] == m) score = 74000;
            else if (ss->killers[1] == m) score = 70000;
            else score = Pending;
            items[n++] = {m, score};
        }
    }
    void quietScores(int first, Frame* ss, const History& hist, int ply, int d) {
        static constexpr Score prior[] = {
#include "ordering.inc"
        };
        static_assert(std::size(prior) == ordering::Size);
        const Position& p = ss->pos;
        std::optional<ordering::Map> map;
        if (d >= 2) {
            map.emplace(p);
            ss->danger = map->danger;
        } else if (d) ss->danger = danger(p);
        for (int i = first; i < n; ++i) {
            auto& [m, safe, score] = items[i];
            if (score != Pending) continue;
            int idx = indexOf(p,m);
            const int threat = risk(ss->danger, m);
            score = hist.quiet[p.turn][threat][butterfly(m)] + hist.continuation[ss->previous][idx];
            if (ply >= 2) score += hist.continuation[ss[-1].previous][idx] / 2;
            if (hist.counter[ss->previous] == m) score += 6500;
            if (map) {
                bool check = map->checks.gives(p,m);
                safe = !check;
                int sum = 0;
                for (int key : map->indices(p,m,check)) sum += prior[key];
                score += std::clamp(3*sum/2 + 2800*check,-11000,11000);
            } else {
                int escape = type(p.board[m.from()]) == Queen ? 4800 : type(p.board[m.from()]) == Rook ? 2300 : 650;
                if (threat == 1) score += escape;
                if (threat == 2) score -= escape;
            }
        }
        scored = true;
    }
    Item next(int i) {
        int best = i;
        int high = items[i].score;
        for (int j = i + 1; j < n; ++j) {
            if (items[j].score > high) { best = j; high = items[j].score; }
        }
        if (high == Pending) return items[best];
        std::swap(items[i], items[best]);
        return items[i];
    }
    void onlyForcing(int first, const Position& p) {
        const CheckMap checks(p);
        int end = first;
        for (int i = first; i < n; ++i) {
            const auto& item = items[i];
            if (item.score >= 60000 || p.tactical(item.m) || checks.gives(p,item.m)) items[end++] = item;
        }
        n = end;
    }
};

struct Root {
    Move move;
    int score = -Infinity;
    std::uint64_t effort = 0;
    std::vector<Move> pv;
    float priority = 0;
    bool mate = false;
    int previousScore = 0;
};

struct Reductions {
    int amount[MaxPly][256]{};
    Reductions() {
        for (int d = 1; d < MaxPly; ++d) for (int n = 1; n < 256; ++n)
            amount[d][n] = int(880 + 565*std::log(d)*std::log(n));
    }
};
const Reductions reductions;

class Worker {
    Table& tt;
    History& hist;
    Budget& budget;
    const Game& game;
    const Limits& limits;
    Options opts;
    int id;
    Frame stack[MaxPly + 2];
    // A worker uses exactly one network for its entire lifetime. Keep the
    // large rows away from the frequently accessed position and PV fields.
    net::Accumulator compact[MaxPly + 2];
#ifndef PARALLAX_NO_PLAYNET
    std::unique_ptr<playnet::Accumulator[]> full;
#endif
    std::uint64_t nodes = 0, pending = 0;
    int selective = 0, currentDepth = 0;
    bool abort = false;
    int proofWork = 32768;
    std::vector<Root> roots;
    Line partial;

    void flush() {
        if (budget.solo) budget.total.store(nodes,std::memory_order_relaxed);
        else if (pending) {
            budget.total.fetch_add(pending, std::memory_order_relaxed);
            pending = 0;
        }
    }
    bool visit(int ply) {
        if (budget.stopped() || ((nodes & 127) == 0 && budget.checkTime())) return !(abort = true);
        if (budget.solo) {
            if (budget.nodeLimit && nodes >= budget.nodeLimit) return !(abort = true);
        } else if (budget.nodeLimit) {
            auto prev = budget.total.fetch_add(1, std::memory_order_relaxed);
            if (prev >= budget.nodeLimit) {
                budget.total.fetch_sub(1, std::memory_order_relaxed);
                budget.finished.store(true, std::memory_order_relaxed);
                return !(abort = true);
            }
        } else if (++pending >= 256) flush();
        ++nodes;
        selective = std::max(selective, ply);
        return true;
    }
    void push(int ply, Move m, bool safe = false) {
        const Frame& parent = stack[ply];
        Frame& child = stack[ply+1];
#ifdef EARLY_KEY
        tt.prefetch(parent.pos.prefetchKey(m));
#endif
        child.pos = parent.pos;
        child.incoming = m;
        child.valid = false;
        child.eval = Infinity;
        child.danger = 0;
        child.length = 0;
        if (m) {
            child.previous = indexOf(parent.pos, m);
            child.sequence = parent.previous ? (parent.previous*2179 ^ child.previous) & 16383 : 0;
            child.pos.play(m);
            child.sincePass = parent.sincePass + 1;
        } else {
            child.previous = child.sequence = 0;
            child.pos.pass();
            child.sincePass = 0;
        }
#ifndef EARLY_KEY
        tt.prefetch(tableKey(child.pos));
#else
        if (m.flag() || !m || child.pos.halfmove >= 70 || child.pos.rights != parent.pos.rights)
            tt.prefetch(tableKey(child.pos));
#endif
        child.checks = m && !safe ? child.pos.checkers() : 0;
    }
    // Lazy refresh: TT cutoffs and many pruned moves avoid all network work.
    template<class Accumulator>
    const Accumulator& accumulator(int ply, Accumulator* rows) {
        auto& f = stack[ply];
        // The neural root is initialized by the constructor. Make the
        // recursion boundary explicit even under profile-guided inlining.
        assert(ply || f.valid);
        if (ply && !f.valid) {
            const auto& prev = accumulator(ply-1,rows);
            // A null move only exchanges which side reads the first output.
            if (!f.incoming) return prev;
            rows[ply].update(prev, stack[ply-1].pos, f.incoming, f.pos);
            f.valid = true;
        }
        return rows[ply];
    }
    int rawEval(int ply) {
        const auto& p = stack[ply].pos;
#ifndef PARALLAX_NO_PLAYNET
        if (full) return evaluate(p, accumulator(ply,full.get()));
#endif
        return evaluate(p, opts.neural ? &accumulator(ply,compact) : nullptr);
    }
    template<class Probe>
    std::optional<int> exactMate(int ply, bool pv, Probe probe) {
        auto& ss = stack[ply];
        const auto& p = ss.pos;
        const int score = probe(p);
        if (!score) return 0;
        const int distance = Mate-std::abs(score);
        if (!distance) return ply-Mate;
        const int ceiling = MaxPly-1-ply;
        auto adjusted = [ply](int v) {
            const int d = Mate-std::abs(v)+ply;
            return (v > 0 ? 1 : -1)*((d < MaxPly ? Mate : endgame::Win)-d);
        };
        // A singleton history cannot produce a third occurrence against
        // a distance-decreasing mate strategy. Stop the key walk at a null
        // move or irreversible board change.
        const int past = std::min({p.halfmove,ss.sincePass,99});
        if (past < 5 && !pv) return adjusted(score);
        std::array<Bits,99> keys;
        int n = 0;
        if (past >= 5) for (int at = ply-past; at < ply; ++at) {
            keys[n++] = at >= 0 ? stack[at].pos.repetitionKey() : game.keys[game.keys.size()-1+at];
        }
        const std::span<const Bits> history(keys.data(),n);
        endgame::ProofBudget work{std::clamp(proofWork,MaxPly,4096),[](void* ptr) {
            return static_cast<Budget*>(ptr)->stopProof();
        },&budget};
        // Recover the complete line whenever this is a PV node. Unfinished
        // proof work falls back to ordinary search with no table mate score.
        std::optional<int> v;
        if (ratingSearch(opts,limits)) {
            const int start = work.left;
            endgame::RatingProof<Probe> proof(history,probe,work);
            v = proof.solve(p,score,ceiling,pv ? ss.pv : nullptr);
            if (proof.searched) proofWork = std::max(0,proofWork-(start-work.left));
        } else {
            endgame::MateProof<Probe> proof(history,probe,work);
            v = proof.solve(p,score,ceiling,pv ? ss.pv : nullptr,proofWork);
            if (proof.searched) proofWork -= work.steps;
        }
        if (!v || !*v) return v;
        if (pv && Mate-std::abs(*v) <= ceiling) ss.length = Mate-std::abs(*v);
        return adjusted(*v);
    }
#ifdef PARALLAX_FIVE
    static constexpr int NativeLimit = 5;
#else
    static constexpr int NativeLimit = 4;
#endif
    std::optional<int> endgame(int ply, bool pv) {
        const auto& p = stack[ply].pos;
#ifdef PARALLAX_FIVE
        if (p.population == 5) {
            if (!opts.nativeFive || opts.limitStrength || limits.mate || p.halfmove || !five::applies(p)) return {};
            budget.tbHits.fetch_add(1,std::memory_order_relaxed);
            return five::scoreAfterReset(p,ply);
        }
#endif
        if (kpk::applies(p)) {
            if (opts.limitStrength || !budget.pawnMates) return kpk::score(p);
            if (auto v = exactMate(ply,pv,[](const Position& q) { return three::score(q,0); })) {
                budget.tbHits.fetch_add(1,std::memory_order_relaxed);
                return v;
            }
            return {};
        }
        // The legacy two-minor solver is process-wide. Rating searches may
        // use it only if this root requested it. A capture or promotion must
        // not start reporting mate because an earlier analysis warmed it.
        if (p.population == 4 && (!opts.nativeFour || (opts.limitStrength && !budget.ratingMinors))) return {};
        if (p.population == 4 && !opts.limitStrength) {
#ifdef PARALLAX_FOUR
            if (four::applies(p)) {
                auto v = exactMate(ply,pv,[](const Position& q) {
                    return four::applies(q) ? four::score(q,0) : three::score(q,0);
                });
                if (v) budget.tbHits.fetch_add(1,std::memory_order_relaxed);
                return v;
            }
#else
            if (!limits.mate && pawnbase::ready(p)) return pawnbase::score(p,ply);
#endif
        }
        if (matebase::applies(p)) return exactMate(ply,pv,[](const Position& q) {
            return matebase::applies(q) ? matebase::score(q,0) : 0;
        });
        return {};
    }
#ifdef PARALLAX_SYZYGY
    std::optional<int> externalEndgame(int ply) {
        const auto& ss = stack[ply];
        const auto& p = ss.pos;
        // WDL is sufficient immediately after a capture or a pawn move. A
        // quiescence capture can cross into a solved class on the last node.
        if (opts.limitStrength || limits.mate || p.halfmove || p.population > 7) return {};
        if (auto v = syzygy::probe(p,ply)) {
            budget.tbHits.fetch_add(1,std::memory_order_relaxed);
            if (ss.checks && !p.hasMove(ss.checks)) return -Mate+ply;
            return *v;
        }
        return {};
    }
#endif
    bool draw(int ply) const {
        const Frame& ss = stack[ply];
        const auto& p = ss.pos;
        if (p.insufficient()) return true;
        bool bishop = true;
#ifdef PARALLAX_FOUR
        bishop = opts.limitStrength || !opts.nativeFour || p.rights;
#endif
        if (bishop && p.population == 4 && p.byType[Pawn] && p.byType[Bishop] && p.wrongBishopDraw()) return true;
        if (p.halfmove >= 100) return !ss.checks || p.hasMove(ss.checks);
        int count = 0;
        int end = std::min(p.halfmove, ss.sincePass);
        if (end < 4) return false;
        const Bits key = p.repetitionKey();
        for (int i = 4; i <= end; i += 2) {
            int index = ply - i;
            Bits past = index >= 0 ? stack[index].pos.repetitionKey() : game.keys[game.keys.size()-1 + index];
            if (past == key && ((index >= 0 && opts.limitStrength) || ++count >= 2)) return true;
        }
        return false;
    }
    void reward(Frame* ss, Move m, int delta) {
        const auto& p = ss->pos;
        int idx = indexOf(p,m);
        if (p.tactical(m)) History::adjust(hist.captures[idx][p.victim(m)], delta);
        else {
            History::adjust(hist.quiet[p.turn][risk(ss->danger,m)][butterfly(m)], delta);
            if (ss->previous) History::adjust(hist.continuation.cell(ss->previous,idx), delta);
            if (ss > stack && ss[-1].previous) History::adjust(hist.continuation.cell(ss[-1].previous,idx), delta/2);
        }
    }
    void cutoff(Frame* ss, Move m, int d, const MoveList& tried) {
        if (!ss->pos.tactical(m)) {
            if (m != ss->killers[0]) {
                ss->killers[1] = ss->killers[0];
                ss->killers[0] = m;
            }
            if (ss->previous) hist.counter[ss->previous] = m;
        }
        int bonus = std::min(2100, 45*d*d + 120*d);
        reward(ss, m, bonus);
        for (Move other : tried) if (ss->pos.tactical(m) == ss->pos.tactical(other)) reward(ss, other, -bonus);
    }
    static bool cuts(const Hit& h, int alpha, int beta) {
        return h.bound == Exact || (h.bound == Upper && h.score <= alpha) || (h.bound == Lower && h.score >= beta);
    }
    int quiet(int ply, int alpha, int beta, bool pv) {
        Frame* ss = &stack[ply];
        ss->length = 0;
        if (!visit(ply) || draw(ply)) return 0;
        const auto& p = ss->pos;
        if (p.population <= NativeLimit) if (auto v = endgame(ply,pv)) return *v;
#ifdef PARALLAX_SYZYGY
        if (auto v = externalEndgame(ply)) return *v;
#endif
        const bool check = ss->checks;
        if (ply >= MaxPly - 1) return check ? 0 : rawEval(ply);
        alpha = std::max(alpha, -Mate + ply);
        beta = std::min(beta, Mate - ply - 1);
        if (alpha >= beta) return alpha;
        const int original = alpha;
        const auto key = tableKey(p);
        Hit h = tt.probe(key, ply);
        if (!pv && p.halfmove < 90 && cuts(h, alpha, beta)) return h.score;
        int best = -Infinity, raw = Infinity, stand = -Infinity;
        if (!check) {
            raw = h.eval == Infinity ? rawEval(ply) : h.eval;
            stand = hist.corrected(p, raw, ss->sequence);
            if (!pv && p.halfmove < 90 && !mateScore(h.score) &&
                ((h.bound == Upper && h.score < stand) || (h.bound == Lower && h.score > stand)))
                stand = h.score;
            best = stand;
            if (stand >= beta) {
                if (!p.hasMove(0)) return 0;
                stand = (stand + beta)/2;
                if (h.bound == None && p.halfmove < 90) tt.save(key, ply, 0, stand, raw, Lower, {});
                return stand;
            }
            alpha = std::max(alpha, stand);
        }
        MoveList list;
        p.generate(list, true, ss->checks);
        if (list.n == 0) {
            if (check) return -Mate + ply;
            return p.hasMove(0) ? best : 0;
        }
        Ordered moves(list, ss, h.move, hist);
        Move bestMove{};
        int captures = 0;
        for (int i = 0; i < moves.n; ++i) {
            auto [m, safe, priority] = moves.next(i);
            push(ply, m);
            // In a full-strength scout, a check alone needn't justify a
            // losing capture. Keep mates, evasions and promotions, and keep
            // checking sacrifices in PV searches and the rating reply scan.
            if (!check && !m.promo() && priority < -50000 &&
                (!ss[1].checks || (!pv && !opts.limitStrength && ss[1].pos.hasMove(ss[1].checks)))) continue;
            if (!check && !m.promo() && !ss[1].checks) {
                if (!ss->incoming || m.to() != ss->incoming.to()) {
                    if (++captures > 3 && !pv) continue;
                    const int floor = stand + 125;
                    const int ceiling = floor + value[p.victim(m)];
                    if (ceiling < alpha) {
                        best = std::max(best,ceiling);
                        continue;
                    }
                    if (floor < alpha && !p.seeAtLeast(m,alpha-floor)) {
                        best = std::max(best,floor);
                        continue;
                    }
                }
            }
            int score;
            if (pv && alpha > original) {
                score = -quiet(ply+1,-alpha-1,-alpha,false);
                if (score > alpha && score < beta && !abort) score = -quiet(ply+1,-beta,-alpha,true);
            } else score = -quiet(ply+1, -beta, -alpha, pv);
            if (abort) return 0;
            if (score > best) {
                best = score;
                bestMove = m;
                if (score > alpha) {
                    alpha = score;
                    if (pv) ss->prepend(m, ss[1]);
                    if (score >= beta) break;
                }
            }
        }
        if (p.halfmove < 90) tt.save(key, ply, 0, best, raw,
            best >= beta ? Lower : best > original ? Exact : Upper, bestMove);
        return best;
    }

    int search(int ply, int depth, int alpha, int beta, bool pv, bool cutNode = false, bool allowPass = true, Move excluded = {}) {
        if (depth <= 0) return quiet(ply, alpha, beta, pv);
        Frame* ss = &stack[ply];
        ss->length = 0;
        if (!visit(ply) || draw(ply)) return 0;
        const auto& p = ss->pos;
        if (p.population <= NativeLimit && !excluded) if (auto v = endgame(ply,pv)) return *v;
#ifdef PARALLAX_SYZYGY
        if (!excluded) if (auto v = externalEndgame(ply)) return *v;
#endif
        const bool check = ss->checks;
        if (ply >= MaxPly - 1) return check ? 0 : rawEval(ply);
        alpha = std::max(alpha, -Mate + ply);
        beta = std::min(beta, Mate - ply - 1);
        if (alpha >= beta) return alpha;
        int original = alpha;
        const auto key = tableKey(p);
        auto h = tt.probe(key, ply);
        if (!pv && !excluded && p.halfmove < 90 && h.depth >= depth && cuts(h, alpha, beta)) {
            if (h.move && h.score >= beta && !p.tactical(h.move) && depth >= 2) {
                ss->danger = danger(p);
                reward(ss,h.move,std::min(1600, 35*depth*depth + 55*depth));
            }
            return h.score;
        }
        int raw = Infinity, eval = Infinity;
        if (!check) {
            raw = h.eval == Infinity ? rawEval(ply) : h.eval;
            eval = hist.corrected(p, raw, ss->sequence);
        }
        // Give a quiet move a small history update even if its child is
        // pruned below. Compare static scores from the mover's perspective,
        // allowing for the change of tempo. Leave sparse endings, PVs,
        // singular verification and the rating model on their usual path.
        if (!opts.limitStrength && !excluded && !check && !pv && ss->incoming && ss[-1].eval != Infinity &&
            !ss[-1].pos.tactical(ss->incoming) && p.population >= 13) {
            const auto& before = ss[-1];
            const auto m = ss->incoming;
            const int gain = std::clamp(-eval-before.eval+14,-100,100);
            History::adjust(hist.quiet[~p.turn][risk(before.danger,m)][butterfly(m)], 2*gain);
        }
        ss->eval = eval;
        const bool improving = !check && ply >= 2 && ss[-2].eval != Infinity && eval > ss[-2].eval;
        if (!pv && !excluded && !check && !mateScore(beta) && p.nonPawns(p.turn)) {
            // A search bound is stronger evidence than a static estimate in
            // the direction it constrains. Keep the original eval for history.
            if (p.halfmove < 90 && !mateScore(h.score) && (h.bound == Exact ||
                (h.bound == Lower && h.score > eval) || (h.bound == Upper && h.score < eval))) eval = h.score;
            if (depth <= 8 && eval - 73*depth + 55*improving >= beta) return p.hasMove(0) ? (eval + beta) / 2 : 0;
            if (depth <= 2 && eval + 260*depth < alpha) {
                int v = quiet(ply, alpha, beta, false);
                if (v <= alpha || abort) return v;
            }
            if (allowPass && depth >= 3 && eval >= beta && ss->eval >= beta - 20*depth && ss->incoming &&
                !(h.bound == Upper && h.score < beta) && p.halfmove < 90 && p.hasMove(0)) {
                int r = 3 + depth/4 + std::min(3, (eval-beta)/190);
                push(ply, {});
                int v = -search(ply+1, depth-r, -beta, 1-beta, false, !cutNode, false);
                if (abort) return 0;
                if (v >= beta) {
                    if (depth < 11) return mateScore(v) ? beta : v;
                    int verified = search(ply, depth-r, beta-1, beta, false, cutNode, false);
                    if (verified >= beta || abort) return verified;
                }
            }
        }
        MoveList list;
        // A positive-depth hit has already recorded the number of legal
        // alternatives (one or many). At shallow nodes check only the hash
        // move first. A cutoff then needs neither generation nor ordering.
        bool lazy = !excluded && h.depth > 0 && depth < 5 && h.move && p.legal(h.move);
        if (!lazy) {
            p.generate(list, false, ss->checks);
            if (!list.n) return check ? -Mate + ply : 0;
        }
        const bool forced = lazy ? h.forced : list.n == 1;
        // Confirm a tactical cutoff twice: first resolve the exchange, then
        // search the position at reduced depth with an extra safety margin.
        if (!pv && !excluded && !check && depth >= 5 && std::abs(beta) < 20000) {
            int cut = beta + 190 - 45*improving;
            if (!(h.depth >= depth-3 && (h.bound == Upper || h.bound == Exact) && h.score < cut)) {
                MoveList good;
                for (Move m : list) if (p.tactical(m) && p.seeAtLeast(m, cut - ss->eval)) good.add(m);
                Ordered captures(good, ss, h.move, hist);
                for (int i = 0; i < std::min(3,good.n); ++i) {
                    Move m = captures.next(i).m;
                    push(ply,m);
                    int score = -quiet(ply+1,-cut,1-cut,false);
                    if (!abort && score >= cut) score = -search(ply+1,depth-4,-cut,1-cut,false,!cutNode);
                    if (abort) return 0;
                    if (score < cut) continue;
                    if (p.halfmove < 90) tt.save(key, ply, depth-3, score, raw, Lower, m, forced);
                    return mateScore(score) ? beta : score - (cut-beta);
                }
            }
        }
        if (!h.move && depth >= 5 && !check && !excluded) --depth;
        Ordered moves;
        bool defer = lazy || (h.move && h.move != excluded && list.contains(h.move));
        int singular = 0;
        if (!excluded && h.move && depth >= 6 && h.depth >= depth-3 && (h.bound == Lower || h.bound == Exact) &&
            !mateScore(h.score) && ply < 2*currentDepth && p.halfmove < 90 && list.n > 1) {
            // Can any other move preserve the transposition's lower bound?
            // This verification cannot reuse or overwrite the root entry.
            int threshold = h.score - 2*depth;
            int alternative = search(ply, (depth-1)/2, threshold-1, threshold, false, cutNode, false, h.move);
            if (abort) return 0;
            if (alternative < threshold) singular = 1 + int(!pv && alternative < threshold - 55 && ply < currentDepth);
            else if (!pv && threshold >= beta) return threshold;
            else if (!pv && h.score >= beta) singular = -1;
        }
        int best = -Infinity, searched = 0;
        Move bestMove{};
        MoveList tried;
        ss[1].killers[0] = ss[1].killers[1] = {};
        const int late = !pv && !check && depth <= 6 ? (3 + depth*depth) * (1 + improving) / 2 : 256;
        bool forcing = false;
        int end = lazy ? (forced ? 1 : 2) : list.n;
        for (int i = 0; i < end; ++i) {
            if (i == int(defer)) {
                if (lazy) {
                    p.generate(list, false, ss->checks);
                    end = list.n;
                    if (i >= end) break;
                }
                moves.prepare(list, ss, h.move, hist);
                if (defer) moves.next(0);
            }
            if (!forcing && searched >= late && best > -Mate + MaxPly) {
                forcing = true;
                moves.onlyForcing(i,p);
                end = moves.n;
                if (i == end) break;
            }
            auto item = defer && !i ? Ordered::Item{h.move,10000000} : moves.next(i);
            if (item.score == Ordered::Pending) {
                moves.quietScores(i,ss,hist,ply,depth);
                item = moves.next(i);
            }
            auto [m, safe, priority] = item;
            if (m == excluded) continue;
            const bool tactical = p.tactical(m);
            if (!safe) push(ply, m);
            const bool givesCheck = !safe && ss[1].checks;
            if (searched && !check && !givesCheck && best > -Mate + MaxPly && !pv) {
                if (!tactical && priority < 60000) {
                    if (depth <= 3 && eval + 100 + 100*depth <= alpha && priority <= 0) continue;
                    if (depth <= 5 && !p.seeAtLeast(m, -80 * depth)) continue;
                }
                if (tactical && depth <= 5 && priority < -50000 && !p.seeAtLeast(m, -40*depth*depth)) continue;
            }
            if (safe) push(ply,m,true);
            int extension = m == h.move ? singular : 0;
            if (!extension && ply < 2*currentDepth && (forced || (givesCheck && (pv || p.seeAtLeast(m, 0))))) ++extension;
            int d = depth - 1 + extension;
            int score;
            if (!searched) {
                score = -search(ply+1, d, -beta, -alpha, pv, !pv && !cutNode);
            } else {
                int reduce = 0;
                if (depth >= 3 && searched >= 1 + int(pv) && !givesCheck) {
                    int scaled = reductions.amount[std::min(depth,MaxPly-1)][std::min(255,searched+1)];
                    scaled += 720*cutNode - 850*pv - 575*check - 525*improving;
                    if (tactical) {
                        scaled -= priority > 0 ? 2050 : 910;
                        scaled -= hist.captures[indexOf(p,m)][p.victim(m)] / 6;
                    } else if (priority >= 60000) scaled -= 1200;
                    else {
                        scaled -= std::clamp(priority/6, -2000, 2500);
                        if (h.move && p.tactical(h.move)) scaled += 480;
                    }
                    reduce = std::clamp(scaled/1024, 0, d - 1);
                }
                score = -search(ply+1, d-reduce, -alpha-1, -alpha, false, true);
                if (reduce && score > alpha && !abort) {
                    if (reduce >= 2 && score > best + 60 + 2*depth && ply < currentDepth) ++d;
                    score = -search(ply+1, d, -alpha-1, -alpha, false, !cutNode);
                    if (!abort && !tactical && ss->previous)
                        History::adjust(hist.continuation.cell(ss->previous,indexOf(p,m)),
                                        std::min(1600,80*depth)*(score > alpha ? 1 : -1));
                }
                if (pv && score > alpha && score < beta && !abort)
                    score = -search(ply+1, d, -beta, -alpha, true);
            }
            if (abort) return 0;
            ++searched;
            if (score > best) {
                best = score;
                bestMove = m;
                if (score > alpha) {
                    alpha = score;
                    if (pv) ss->prepend(m, ss[1]);
                    if (score >= beta) {
                        if (!excluded) {
                            if (!moves.scored && !tactical) ss->danger = danger(p);
                            cutoff(ss, m, depth, tried);
                        }
                        break;
                    }
                }
            }
            tried.add(m);
        }
        if (excluded) return best;
        Bound bound = best >= beta ? Lower : best > original ? Exact : Upper;
        if (!check && !mateScore(best) && !p.tactical(bestMove) &&
            (bound == Exact || (bound == Lower && best > eval) || (bound == Upper && best < eval)))
            hist.correct(p, depth, best - raw, ss->sequence);
        if (p.halfmove < 90) tt.save(key, ply, depth, best, raw, bound, bestMove, forced);
        return best;
    }

    // Search the remaining root moves for one PV. Upper bounds stay behind
    // proven winners; later MultiPV passes exclude the already ranked lines.
    int rootPass(int first, int alpha, int beta) {
        int best = -Infinity;
        for (int i = first; i < int(roots.size()); ++i) {
            auto& r = roots[i];
            std::uint64_t before = nodes;
            push(0, r.move);
            int d = currentDepth - 1;
            int score;
            if (i == first) score = -search(1, d, -beta, -alpha, true);
            else {
                int reduce = currentDepth >= 5 && i >= first + 5 && !game.pos.tactical(r.move) && !stack[1].checks;
                score = -search(1, d-reduce, -alpha-1, -alpha, false, true);
                if (reduce && score > alpha && !abort) score = -search(1, d, -alpha-1, -alpha, false, true);
                // A full-depth scout has beaten the other candidates so far.
                // Small fail-soft improvements are often overturned by the PV
                // search. Insist on a margin if that search is interrupted,
                // but keep an aspiration fail-high throughout the retry.
                if (!abort && score > alpha) {
                    const bool clearGain = score >= alpha + 10;
                    if (score < beta) score = -search(1, d, -beta, -alpha, true);
                    // Only alpha+1 is guaranteed. Never report a speculative
                    // mate distance or a continuation from a null window.
                    if (!first && (abort ? clearGain : score >= beta) && !mateScore(alpha+1))
                        partial = {alpha+1, {r.move}, 0, true};
                }
            }
            if (abort) return 0;
            if (!first && score <= alpha && partial.lowerBound && score < partial.score && partial.pv[0] == r.move)
                partial = {};
            r.effort += nodes - before;
            r.score = score;
            if (i == first || score > alpha) {
                r.pv.assign(1, r.move);
                r.pv.insert(r.pv.end(), stack[1].pv, stack[1].pv + stack[1].length);
                if (!first && score > alpha && score < beta) partial = {score, r.pv};
            }
            best = std::max(best, score);
            alpha = std::max(alpha, score);
            if (alpha >= beta) break;
        }
        return best;
    }

    bool iteration(int count) {
        partial = {};
        for (auto& r : roots) r.effort = 0;
        for (int k = 0; k < count; ++k) {
            int window = currentDepth >= 5 ? 28 : Infinity;
            int center = roots[k].score;
            if (center <= -Infinity || mateScore(center)) window = Infinity;
            while (true) {
                int alpha = window == Infinity ? -Infinity : std::max(-Infinity, center - window);
                int beta = window == Infinity ? Infinity : std::min(Infinity, center + window);
                for (int i = k+1; i < int(roots.size()); ++i) roots[i].score = -Infinity;
                int score = rootPass(k, alpha, beta);
                if (abort) return false;
                std::stable_sort(roots.begin()+k, roots.end(), [](const Root& a, const Root& b) {
                    return a.score > b.score;
                });
                if (score > alpha && score < beta) break;
                window = window > 1500 || mateScore(score) ? Infinity : 2*window;
                center = score;
            }
        }
        // A later pass can improve a line through a deeper transposition or
        // a changed reduction. Rank the completed, full-window lines again.
        std::stable_sort(roots.begin(), roots.begin()+count, [](const Root& a, const Root& b) {
            return a.score > b.score;
        });
        return true;
    }
    void stamp(Result& result) {
        flush();
        result.nodes = budget.total.load(std::memory_order_relaxed);
        result.tbHits = budget.tbHits.load(std::memory_order_relaxed);
        result.ms = budget.elapsed();
        result.selective = selective;
        result.hashfull = tt.hashfull();
    }
    bool scan(std::vector<human::Observation>& observations) {
        std::array<human::Reply, 256> replies;
        for (auto& obs : observations) {
            push(0, obs.move);
            const auto& p = stack[1].pos;
            MoveList list;
            p.generate(list);
            if (draw(1)) list.n = 0;
            float probs[256];
            intent::logits(notice::Context(p, obs.move),list,opts.elo,probs);
            notice::softmax(probs, list.n);
            for (int j = 0; j < list.n; ++j) {
                push(1, list[j]);
                int v = quiet(2, -Infinity, Infinity, true);
                if (abort) return false;
                replies[j] = {list[j], v, probs[j]};
            }
            human::summarize(obs, {replies.data(), std::size_t(list.n)}, !list.n && p.check() && !p.hasMove() ? Mate-1 : 0);
        }
        return true;
    }
public:
    Worker(Table& table, History& history, Budget& timeBudget, const Game& g, const Limits& l, const Options& o,
           int workerId, const std::vector<Move>& moves)
        : tt(table), hist(history), budget(timeBudget), game(g), limits(l), opts(o), id(workerId) {
        stack[0].pos = game.pos;
        stack[0].sincePass = int(game.keys.size())-1;
        stack[0].incoming = game.last;
        if (game.last) stack[0].previous = indexOf(game.pos, Move(game.last.to(), game.last.to()));
        if (opts.neural) {
#ifndef PARALLAX_NO_PLAYNET
            if (!ratingSearch(opts,limits)) {
                full = std::make_unique_for_overwrite<playnet::Accumulator[]>(MaxPly+2);
                full[0].init(game.pos);
            } else
#endif
                compact[0].init(game.pos);
            stack[0].valid = true;
        }
        roots.reserve(moves.size());
        for (Move m : moves) roots.push_back(Root{m, -Infinity, 0, {m}});
        // Even an immediate stop must have a useful legal fallback. Check
        // for mate before a large capture tree can exhaust the first ply.
        if (!id) {
            const auto w = notice::weights(2400);
            notice::Context ctx(game.pos, game.last);
            for (auto& root : roots) {
                const auto child = game.pos.after(root.move);
                root.mate = child.check() && !child.hasMove();
                root.priority = notice::Features(ctx, root.move, child).score(w);
            }
            std::stable_sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) {
                return a.mate != b.mate ? a.mate : a.priority > b.priority;
            });
        }
        if (id && !roots.empty()) std::rotate(roots.begin(), roots.begin() + id % roots.size(), roots.end());
    }

    Result run(const Report& report) {
        Result result;
        if (roots.empty()) {
            result.lines.push_back({game.pos.check() && !game.pos.hasMove() ? -Mate : 0, {}});
            stamp(result);
            return result;
        }
        result.best = roots.front().move;
        if (roots.front().mate) result.lines.push_back({Mate-1, {result.best}});
        std::vector<human::Observation> observations;
        bool complete = false;
        const bool limited = ratingSearch(opts,limits);
        int count = std::clamp(opts.multiPV, 1, int(roots.size()));
        int maxDepth = limits.depth ? limits.depth : MaxPly - 3;
        if (limits.mate) maxDepth = std::min(maxDepth, 2*limits.mate);
        if (limited) {
            std::vector<Move> moves;
            for (const auto& root : roots) moves.push_back(root.move);
            observations = human::observe(game, moves, opts.elo);
            count = int(roots.size());
            maxDepth = std::min(maxDepth, int(std::ceil(human::horizon(opts.elo))));
        }
        int stable = 0;
        for (currentDepth = 1; !abort && currentDepth <= maxDepth; ++currentDepth) {
            if (budget.checkTime()) break;
            if (limited && currentDepth == 2) {
                // A completed first ply remains usable if the reply scan is
                // interrupted. Never rank partial scans against full scans.
                complete = scan(observations);
                if (!complete) break;
                result.scanned = true;
                for (auto& root : roots) {
                    const auto& obs = *std::find_if(observations.begin(), observations.end(),
                        [&](const auto& o) { return o.move == root.move; });
                    root.previousScore = root.score;
                    root.score = obs.worst;
                    root.pv.assign(1, root.move);
                    if (obs.reply) root.pv.push_back(obs.reply);
                }
                std::stable_sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) { return a.score > b.score; });
            } else if (limited) {
                // Every candidate needs a comparable, full-window score.
                for (auto& root : roots) {
                    push(0, root.move);
                    root.previousScore = root.score;
                    root.score = -search(1, currentDepth-1, -Infinity, Infinity, true);
                    if (abort) break;
                    root.pv.assign(1, root.move);
                    root.pv.insert(root.pv.end(), stack[1].pv, stack[1].pv + stack[1].length);
                }
                if (abort) break;
                std::stable_sort(roots.begin(), roots.end(), [](const Root& a, const Root& b) { return a.score > b.score; });
            } else if (!iteration(count)) break;
            int lastScore = result.lines.empty() ? 0 : result.lines.front().score;
            stable = result.best == roots.front().move ? stable + 1 : 0;
            result.best = roots.front().move;
            result.depth = currentDepth;
            result.lines.clear();
            for (int i = 0; i < count; ++i) result.lines.push_back({roots[i].score, roots[i].pv, roots[i].previousScore});
            stamp(result);
            if (!id && !limited && report) report(result);
            // The rating model uses its existing endgame horizon. In full
            // strength reaching this loop can mean a table proof ran out of
            // work. Keep deepening so ordinary search can resolve the node.
            if (limited && currentDepth >= 2 && (kpk::applies(game.pos) ||
                ((game.pos.population == 3 || budget.ratingMinors) && matebase::applies(game.pos)))) break;
            if (limits.mate && roots[0].score >= Mate - 2*limits.mate) break;
            if (!limits.infinite && (!limited || currentDepth >= 2) && mateScore(roots[0].score) &&
                (Mate-std::abs(roots[0].score) <= currentDepth)) break;
            if (budget.soft >= 0) {
                if (roots.size() == 1) break;
                // Time left after easy decisions is worth more than a fixed
                // fraction of each move. Measure how much of the work went
                // into the current best move, including aspiration retries.
                double factor = 1;
                if (!limited) {
                    std::uint64_t spent = 0;
                    for (const auto& candidate : roots) spent += candidate.effort;
                    double share = double(roots.front().effort) / std::max<std::uint64_t>(1,spent);
                    double uncertainty = 1.42 - 1.04*share;
                    factor = std::clamp(uncertainty * (1.46 - .135*std::min(stable,6)), .38, 1.85);
                    factor *= 1 + std::clamp((lastScore - roots[0].score)/95., -.14, .75);
                }
                if (opts.perspective && !limited && roots[0].pv.size() > 1) {
                    auto& r = roots.front();
                    factor *= .91 + .45 * human::surprise(game.pos.after(r.move), r.move, r.pv[1]);
                }
                if (budget.spent() >= budget.soft * factor) break;
            }
        }
        if (limited) {
            human::choose(result, game, opts, observations, complete);
            if (opts.multiPV == 1) {
                // Rating mode samples a move. Its evaluation, PV and ponder
                // reply must describe the move actually sent to the GUI.
                auto chosen = std::find_if(result.lines.begin(),result.lines.end(),[&](const Line& line) {
                    return !line.pv.empty() && line.pv.front() == result.best;
                });
                if (chosen == result.lines.end()) result.lines.clear();
                else if (chosen != result.lines.begin()) std::iter_swap(chosen,result.lines.begin());
            }
            if (int(result.lines.size()) > opts.multiPV) result.lines.resize(opts.multiPV);
            stamp(result);
            if (report && !result.lines.empty()) report(result);
        } else if (abort && count == 1 && !partial.pv.empty() && partial.pv[0] != result.best &&
                   (result.lines.empty() || result.lines.front().score < Mate-MaxPly || partial.score > result.lines.front().score)) {
            // Never mix the provisional leader with completed MultiPV lines.
            result.best = partial.pv[0];
            result.lines.assign(1, partial);
            stamp(result);
            if (!id && report) report(result);
        }
        // Even a one-node search has a legal fallback. If an exchange tree
        // consumed the budget before the first full line, report its static
        // score at depth zero so the protocol never omits the PV altogether.
        if (result.lines.empty() && result.best) {
            push(0,result.best);
            auto& pos = stack[1].pos;
            int estimate = !pos.hasMove(stack[1].checks) ? (stack[1].checks ? Mate-1 : 0) :
                           draw(1) ? 0 : -rawEval(1);
            result.lines.push_back({estimate,{result.best}});
        }
        stamp(result);
        return result;
    }
};

} // namespace

struct Engine::Impl {
    Table table;
    struct Policy {
        bool neural = true, nativeFour = true, pawnMates = kpk::matesReady();
        bool limitStrength = false, rating = false, useDTZ = true;
#ifdef PARALLAX_FIVE
        bool nativeFive = true;
#endif
        bool operator==(const Policy&) const = default;
    } policy;
    std::vector<std::unique_ptr<History>> histories;
    explicit Impl(unsigned mb) : table(mb) {}
};

Engine::Engine(unsigned hashMB) : impl(std::make_unique<Impl>(hashMB)) {}
Engine::~Engine() = default;
void Engine::resize(unsigned hashMB) { impl->table.resize(hashMB); }
void Engine::clear() { impl->table.clear(); impl->histories.clear(); }

Result Engine::search(const Game& game, const Limits& limits, const Options& opts,
                      std::atomic<bool>& stop, const Report& report) {
    Budget budget(limits, opts, game.pos.turn, stop);
    endgame::ProofBudget rootProof{8192,[](void* ptr) { return static_cast<Budget*>(ptr)->stopProof(); },&budget};
    const bool limited = ratingSearch(opts,limits);
    const bool useDTZ = !opts.limitStrength && !limits.mate;
    Impl::Policy policy{opts.neural,opts.nativeFour,budget.pawnMates,opts.limitStrength,limited,useDTZ};
#ifdef PARALLAX_FIVE
    policy.nativeFive = opts.nativeFive;
#endif
    if (impl->policy != policy) {
        // Bounds depend on solver availability. Also isolate the rating
        // model's reply scan and histories from mate and infinite searches,
        // even when both modes disable DTZ or keep UCI_LimitStrength set.
        clear();
        impl->policy = policy;
    }
    impl->table.next();
    MoveList list;
    game.pos.generate(list);
    std::vector<Move> moves;
    for (Move m : list) if (!limits.rootMoves || std::find(limits.rootMoves->begin(), limits.rootMoves->end(), m)
                                        != limits.rootMoves->end()) moves.push_back(m);
    if (game.pos.population == 3 && !opts.limitStrength && !limits.infinite) {
        if (kpk::applies(game.pos) && !budget.pawnMates && !moves.empty() &&
            (budget.hard < 0 || budget.hard >= 100) && !budget.stopped()) {
            kpk::prepareMates();
            // This search started with the earlier table availability. If
            // there is no solved root, keep that mode until the next search.
        }
        if (!limits.mate || !kpk::applies(game.pos) || kpk::matesReady()) {
            if (auto exact = three::root(game,moves,opts.multiPV,rootProof)) {
                exact->ms = budget.elapsed();
                return *exact;
            }
        }
    }
    const bool minors = opts.nativeFour && matebase::minorEnding(game.pos);
#ifdef PARALLAX_FOUR
    // The embedded solver has exact clock-dependent mate distances, even
    // when the optional external path only has rounded DTZ files.
    const bool nativeRoot = opts.nativeFour && !opts.limitStrength && !limits.infinite && four::applies(game.pos);
    if (nativeRoot) {
        if (auto exact = four::root(game,moves,opts.multiPV,budget.hard < 0 || budget.hard >= 25,rootProof)) {
            exact->ms = budget.elapsed();
            return *exact;
        }
    }
#endif
#ifdef PARALLAX_FIVE
    const bool nativeRooks = opts.nativeFive && useDTZ && !limits.infinite && five::applies(game.pos);
    if (nativeRooks) {
        if (auto exact = five::root(game,moves,opts.multiPV,budget.hard < 0 || budget.hard >= 25)) {
            exact->ms = budget.elapsed();
            return *exact;
        }
    }
#endif
#ifdef PARALLAX_SYZYGY
    if (useDTZ && !limits.infinite && !kpk::applies(game.pos) && !minors &&
#ifdef PARALLAX_FOUR
        !nativeRoot &&
#endif
#ifdef PARALLAX_FIVE
        !nativeRooks &&
#endif
        !(game.pos.population == 3 && matebase::applies(game.pos))) {
        if (auto exact = syzygy::root(game,moves,opts.multiPV)) {
            exact->ms = budget.elapsed();
            return *exact;
        }
    }
#endif
#ifndef PARALLAX_FOUR
    if (opts.nativeFour && useDTZ && !limits.infinite && pawnbase::ending(game.pos)) {
        if (auto exact = pawnbase::root(game,moves,opts.multiPV,budget.hard < 0 || budget.hard >= 500)) {
            exact->ms = budget.elapsed();
            return *exact;
        }
    }
#endif
    if (minors && !game.pos.insufficient() && !moves.empty()) {
        bool prepareMinor = true;
#ifdef PARALLAX_FOUR
        prepareMinor = opts.limitStrength;
#endif
        if (prepareMinor && (budget.hard < 0 || budget.hard >= 400) && !budget.stopped()) {
            matebase::prepare(game.pos);
            budget.ratingMinors = opts.limitStrength;
        }
#ifndef PARALLAX_FOUR
        if (!opts.limitStrength && !limits.infinite && matebase::ready(game.pos)) {
            auto exact = endgame::mateRoot(game,moves,opts.multiPV,budget.hard < 0 || budget.hard >= 25,
                rootProof,[](const Position& q) { return matebase::applies(q) ? matebase::score(q,0) : 0; });
            if (exact) {
                exact->ms = budget.elapsed();
                return *exact;
            }
        }
#endif
    }
    // A repertoire is useful for clock games. Always honor explicit requests
    // for analysis, depth, node counts and restricted sets of moves.
    if (opts.ownBook && !opts.limitStrength && opts.multiPV == 1 && !limits.rootMoves &&
        limits.time[game.pos.turn] >= 0 && limits.moveTime < 0 && !limits.nodes && !limits.depth &&
        !limits.mate && !limits.infinite && !limits.pondering && std::count(game.keys.begin(), game.keys.end(), game.keys.back()) == 1) {
        if (auto entry = book::probe(game.pos)) {
            Move m;
            m.raw = entry->raw;
            if (list.contains(m)) {
                Result r;
                r.best = m;
                r.bookDepth = entry->depth;
                r.lines.push_back({entry->score, {m}});
                return r;
            }
        }
    }
    int n = limited || moves.size() < 2 ? 1 : std::clamp(opts.threads, 1, 64);
    if (limits.nodes) n = std::min<std::uint64_t>(n,std::max<std::uint64_t>(1,limits.nodes/4096));
    if (budget.hard >= 0) n = std::min<std::int64_t>(n,std::max<std::int64_t>(1,budget.hard/5));
    budget.solo = n == 1;
    // Default initialization keeps the unused continuation rows untouched.
    while (int(impl->histories.size()) < n) impl->histories.push_back(std::make_unique_for_overwrite<History>());
    auto make = [&](int id) {
        return std::make_unique<Worker>(impl->table, *impl->histories[id], budget, game, limits, opts, id, moves);
    };
    auto primary = make(0);
    std::vector<Result> alternatives(n-1);
    std::vector<std::exception_ptr> errors(n-1);
    std::vector<std::jthread> helpers;
    Result result;
    try {
        for (int i = 1; i < n; ++i) {
            helpers.emplace_back([&, worker = make(i), i] {
                try { alternatives[i-1] = worker->run({}); }
                catch (...) { errors[i-1] = std::current_exception(); budget.finished.store(true); }
            });
        }
        result = primary->run(report);
    } catch (...) {
        budget.finished.store(true);
        throw;
    }
    budget.finished.store(true, std::memory_order_relaxed);
    helpers.clear();
    for (const auto& error : errors) if (error) std::rethrow_exception(error);
    result.nodes = budget.total.load();
    result.tbHits = budget.tbHits.load();
    result.ms = budget.elapsed();
    // Independent workers explore different first moves. A vote is weighted
    // by completed depth, with less weight for shallow, optimistic outliers.
    // An actual mate proof takes precedence. MultiPV always keeps the primary
    // worker's complete ranked set.
    if (n > 1 && opts.multiPV == 1 && !limits.mate) {
        const Result* selected = &result;
        int maxDepth = result.depth;
        for (const auto& r : alternatives) maxDepth = std::max(maxDepth,r.depth);
        auto strength = [maxDepth](const Result& r) {
            return r.depth ? 1.0 / (1 + .58*(maxDepth-r.depth)) : 0.;
        };
        auto support = [&](const Result& r) {
            double votes = result.best == r.best ? strength(result) : 0;
            for (const auto& s : alternatives) if (s.best == r.best) votes += strength(s);
            return votes;
        };
        for (const auto& r : alternatives) {
            if (!r.depth || r.lines.empty()) continue;
            int a = r.lines.front().score;
            const auto& old = *selected;
            int b = old.lines.empty() ? -Infinity : old.lines.front().score;
            if (a >= Mate-MaxPly || b >= Mate-MaxPly) {
                if (a > b) selected = &r;
            } else if (!old.depth || (a > -Mate+MaxPly && b <= -Mate+MaxPly) ||
                       ((a <= -Mate+MaxPly) == (b <= -Mate+MaxPly) &&
                        (support(r) > support(old) || (r.best == old.best && r.depth > old.depth)))) {
                selected = &r;
            }
        }
        if (selected != &result) {
            result.lines = selected->lines;
            result.best = selected->best;
            result.selective = selected->selective;
            result.depth = selected->depth;
            if (report) report(result);
        }
    }
    return result;
}

} // namespace parallax
