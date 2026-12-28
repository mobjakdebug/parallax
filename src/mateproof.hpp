#pragma once

#include "search.hpp"
#include "threebase.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>

namespace parallax::endgame {

// A proof may need to find a longer mate after discarding a repeating line.
// A stopped or exhausted proof must remain distinguishable from a draw.
struct ProofBudget {
    using Poll = bool (*)(void*);
    int left = 8192;
    Poll stopped = nullptr;
    void* context = nullptr;
    int steps = 0;

    bool visit() {
        if (!left) return false;
        --left;
        if ((++steps & 127) == 0 && stopped && stopped(context)) {
            left = 0;
            return false;
        }
        return true;
    }
};

// Follow a known shortest table line once no repetition claim can affect it.
template<class Probe>
bool walkMate(Position p, int score, int plies, Move* pv, Probe probe, ProofBudget& work) {
    for (; plies > 0; --plies, ++pv) {
        if (!work.visit()) return false;
        Move m = p.population == 3 ? three::step(p,plies) : Move{};
        const int target = -score + (score > 0 ? -1 : 1);
        if (m) p.play(m);
        else {
            MoveList moves;
            p.generate(moves);
            for (Move v : moves) {
                auto q = p.after(v);
                if (probe(q) != target) continue;
                m = v;
                p = q;
                break;
            }
            if (!m) return false;
        }
        *pv = m;
        score = target;
    }
    return true;
}

// First solve with just the draw claims from the supplied history. Before
// a pawn move or capture, revisiting the same board only tightens the clock.
// A shortest forced mate, however, gets strictly shorter after every reply.
// It therefore never revisits a board on its own path, even if the defender
// deviates. No earlier singleton can become a third occurrence. A reset makes
// all earlier boards unreachable. This lets all root moves share exact results
// for one fixed set of claims, keyed by the full small diagram and clock.
template<class Probe>
class MateProof {
    Probe probe;
    ProofBudget& work;
    struct Claim {
        Position position;
        int fresh;
        int priorLoss = 0; // lower bound on mate length one ply before the claim
    };
    std::vector<Claim> twice;

    static constexpr int TooLong = -1, Draw = -2, Stopped = -3;
    struct Record {
        int distance = TooLong, failed = -1, drawAt = 100;
        Move move{}, resist{};
    };
    std::unordered_map<Bits,Record> saved;

    Bits identity(const Position& p, int limit) const {
        assert(p.population <= 4 && !p.rights && p.halfmove > 0 && p.halfmove < 100);
        // Only share horizon bounds across clocks if the entire horizon
        // fits. A draw beyond that horizon still requires record.drawAt.
        const bool ample = p.halfmove+limit <= std::min(risk.ceiling,100);
        return (p.repetitionKey() << 7) | (ample ? 0 : p.halfmove);
    }
    bool blocked(const Position& p) const {
        if (p.halfmove < 8) return false;
        for (const auto& claim : twice) {
            const auto& old = claim.position;
            if (p.key == old.key && p.repetitionKey() == old.repetitionKey()) return true;
        }
        return false;
    }

    // Bound the earliest possible return without moving a pawn or taking
    // anything. Each king needs at least its Chebyshev distance in turns.
    // An extra piece must reach one of the original squares of its type.
    // For a unique destination, also rule out impossible one-move returns.
    static int earliestReturn(const Position& p, const Position& old) {
        int next = 1;
        for (Color side : {White,Black}) {
            int a = p.king(side), b = old.king(side);
            int moves = std::max(std::abs(rankOf(a)-rankOf(b)),std::abs(fileOf(a)-fileOf(b)));
            for (Bits men = p.nonPawns(side); men;) {
                int from = pop(men);
                Type t = type(p.board[from]);
                Bits targets = old.pieces(side,t);
                if (targets & bit(from)) continue;
                ++moves;
                if (!multiple(targets) && !(attacks(t,from,0,side) & targets)) {
                    ++moves;
                    // A knight changes square color on every move.
                    if (t == Knight && (count((from ^ first(targets)) & 9) & 1)) ++moves;
                }
            }
            next = std::max(next,2*moves - int(side == p.turn));
        }
        next += (next & 1) != (old.turn ^ p.turn);
        // A side cannot spend exactly one turn leaving all its men in place.
        for (Color side : {p.turn,~p.turn})
            if ((next+int(side == p.turn))/2 == 1 && p.byColor[side] == old.byColor[side]) next += 2;
        return next;
    }

    bool needsProof(const Position& p, int score) const {
        return needsProof(p,score > 0,Mate-std::abs(score));
    }
    bool needsProof(const Position& p, bool winning, int distance) const {
        if (!p.halfmove) return false;
        for (const auto& claim : twice) {
            const auto& old = claim.position;
            const bool winnerToMove = winning == (old.turn == p.turn);
            const int fresh = winnerToMove ? claim.fresh : -claim.fresh;
            if (fresh <= Mate-distance || (winnerToMove && claim.priorLoss > distance)) continue;
            const int next = earliestReturn(p,old);
            const int remaining = distance-next;
            if (fresh < Mate-remaining || p.halfmove+next >= 100) continue;
            if (winnerToMove && claim.priorLoss > remaining+1) continue;
            if (p.halfmove+next+Mate-fresh > 100) {
                Position target = old;
                target.halfmove = p.halfmove+next;
                const int v = probe(target);
                if ((winnerToMove ? v : -v) < Mate-remaining) continue;
            }
            return true;
        }
        return false;
    }

    // Bound the clock on a shortest table strategy. Before the first reset,
    // clock + distance is constant on an optimal line and can only decrease
    // if the defender errs. Work out which of the repeated diagrams could
    // affect a position inside this bound, starting at the shorter mates.
    struct Influence {
        // depth counts fully proved layers. No partial layer can certify a
        // continuation, even when reverse work pauses in the middle of it.
        int depth = 0, left = 4100, ceiling = 0, start = 0;
        Bits origin = 0;
        std::size_t cursor = 0, pending = 0;
        struct Test { Bits parent, child; };
        std::vector<std::vector<Test>> wait;
        std::unordered_map<Bits,int> escape;
        int spent = 0;
        int choices = 0;
        std::array<Move,4> candidates{};
        std::vector<Position> starts;
        Position root;
        std::vector<std::vector<Bits>> levels;
        // Positive: smallest distance at risk. Negative: last level excluded.
        std::unordered_map<Bits,int> affected;
    } risk;

    bool marked(const Position& p, int d) const {
        auto it = risk.affected.find(p.repetitionKey());
        return it != risk.affected.end() && it->second > 0 && it->second <= d;
    }
    // Project the marked diagrams onto each side's (king, piece) pair.
    // With one non-pawn per king, every reversible move changes exactly
    // one square of one pair. Grow the projections backwards, ignoring
    // blockers and allowing passes. If either side cannot reach its set
    // even under these relaxed rules, no marked diagram can be reached.
    struct Frontier {
        static constexpr int Turns = 3;
        // For each king square, the possible squares of the other piece.
        Bits pieces[2][Turns+1][64]{};

        bool reachable(const Position& p, Color side, int plies) const {
            int turns = (plies + int(side == p.turn))/2;
            return pieces[side][turns][p.king(side)] & p.nonPawns(side);
        }
        bool expand(Color side, Type t, ProofBudget& work) {
            for (int n = 1; n <= Turns; ++n) {
                const auto& before = pieces[side][n-1];
                for (int k = 0; k < 64; ++k) {
                    if (k%32 == 0 && !work.visit()) return false;
                    Bits squares = before[k];
                    for (Bits b = geo.king[k]; b;) squares |= before[pop(b)];
                    for (Bits b = before[k]; b && squares != ~Bits(0);)
                        squares |= attacks(t,pop(b),0,side);
                    pieces[side][n][k] = squares;
                }
            }
            return true;
        }
    };
    std::unique_ptr<Frontier> frontier;
    void freezeFrontier(const Position& p) {
        if (risk.left || !risk.depth || frontier || !p.nonPawns(White) || !p.nonPawns(Black)) return;
        auto next = std::make_unique<Frontier>();
        int scanned = 0;
        for (auto [key,d] : risk.affected) {
            if (scanned++ % 32 == 0 && !work.visit()) return;
            if (d <= 0) continue;
            const auto target = Position::fromSmallKey(key);
            for (Color side : {White,Black}) next->pieces[side][0][target.king(side)] |= target.nonPawns(side);
        }
        for (Color side : {White,Black})
            if (!next->expand(side,type(p.board[first(p.nonPawns(side))]),work)) return;
        frontier = std::move(next);
    }
    bool covered(const Position& p, int d) const {
        if (p.halfmove+d > risk.ceiling) return false;
        if (d <= risk.depth) return !marked(p,d);
        // A shortest strategy reaches a completed layer in at most this
        // many plies, possibly sooner after a defensive error. A reset
        // already puts the claims out of reach. Never use partial masks.
        const int plies = d-risk.depth;
        return frontier && p.halfmove && plies <= 2*Frontier::Turns &&
               (!frontier->reachable(p,White,plies) || !frontier->reachable(p,Black,plies));
    }
    bool reverseStep() {
        if (!risk.left || !work.visit()) return false;
        --risk.left;
        ++risk.spent;
        return true;
    }
    // The queried diagram can only occur after the root. Lower-bound the
    // travel in plies. Castling before the first query can move two pieces.
    int arrival(const Position& p) const {
        if (risk.choices <= 1 && p.repetitionKey() == risk.origin) return risk.start;
        if (risk.root.rights || !risk.origin) return risk.start + 1;
        if (risk.starts.empty()) return risk.start + earliestReturn(risk.root,p);
        int first = 100;
        for (const Position& q : risk.starts) {
            if (q.key == p.key) return risk.start+1;
            first = std::min(first,earliestReturn(q,p));
        }
        return risk.start+1+first;
    }
    // Monotone in the clock, including positions whose shortest
    // clock-aware mate is longer than on a fresh board. The caller has
    // already checked that the first reachable clock fits the ceiling.
    int lastClock(Position& p, int minimum) {
        int lo = p.halfmove;
        int hi = std::min(99,risk.ceiling-minimum);
        assert(lo <= hi);
        auto fits = [&](int clock) {
            p.halfmove = clock;
            int v = probe(p);
            return v && clock+Mate-std::abs(v) <= risk.ceiling;
        };
        if (lo == hi || fits(hi)) return hi;
        while (lo+1 < hi) {
            int clock = (lo+hi)/2;
            (fits(clock) ? lo : hi) = clock;
        }
        return lo;
    }
    bool vulnerable(Position& p, int d, int best) {
        if (risk.ceiling > 100) {
            p.halfmove = lastClock(p,std::max(best,d+1));
            if (probe(p) > Mate-d-1) return false;
        } else if (best < d+1) return false;
        if (best > d+1) return true;
        if (!reverseStep()) return false;
        MoveList moves;
        p.generate(moves);
        for (Move m : moves) {
            auto q = p.after(m);
            int v = probe(q);
            if (v <= d-Mate && (!q.halfmove || !marked(q,Mate+v))) return false;
        }
        return true;
    }
    bool predecessors(Position child, int d, int* priorLoss = nullptr) {
        if (!reverseStep()) return false;
        const Bits source = child.repetitionKey();
        child.pass();
        for (Bits men = child.byColor[child.turn] & ~child.byType[Pawn]; men;) {
            int from = pop(men);
            Type t = type(child.board[from]);
            Bits to = attacks(t,from,child.occupied(),child.turn) & ~child.occupied();
            while (to) {
                auto p = child.after(Move(from,pop(to)));
                if (p.check()) continue;
                p.pass();
                p.halfmove = arrival(p);
                if (p.halfmove >= 100) continue;
                const int v = probe(p);
                if (d & 1 ? v >= 0 : v <= 0) continue;
                const int best = Mate-std::abs(v);
                if (priorLoss) *priorLoss = std::min(*priorLoss,best);
                int level = std::max(d+1,best);
                if (level >= MaxPly || p.halfmove+level > risk.ceiling) continue;
                if (risk.ceiling <= 100 && best < level) continue;
                Bits id = p.repetitionKey();
                auto& bound = risk.affected[id];
                if (bound > 0 || bound == -d-1) continue;
                if (!priorLoss && v < 0 && level > d+1) {
                    // A suboptimal defense can delay mate only if there
                    // is no other win within the extra time it concedes.
                    // Defer that check until all shorter layers are ready.
                    risk.wait[level-1].push_back({id,source});
                    continue;
                }
                if (v > 0 && !vulnerable(p,d,best)) {
                    if (!risk.left || !work.left) return false;
                    bound = -d-1;
                    continue;
                }
                bound = level;
                risk.levels[level].push_back(id);
            }
        }
        return true;
    }
    // The fastest choice might repeat. Look for any safe win before the
    // defender's deadline, at the latest possible arrival clock.
    bool alternative(Bits key, Bits parent, int limit) {
        assert(limit == risk.depth);
        int clock = 0;
        if (risk.ceiling > 100) {
            auto p = Position::fromSmallKey(parent);
            p.halfmove = arrival(p);
            clock = lastClock(p,limit+1)+1;
        }
        int& bound = risk.escape[(key << 7) | clock];
        if (bound > 0) return true;
        if (bound == -limit) return false;
        if (!reverseStep()) return false;
        auto p = Position::fromSmallKey(key);
        p.halfmove = clock;
        MoveList moves;
        p.generate(moves);
        for (Move m : moves) {
            auto q = p.after(m);
            const int v = probe(q);
            if (v < limit-Mate && (!q.halfmove || !marked(q,Mate+v))) {
                bound = Mate+v+1;
                return true;
            }
        }
        bound = -limit;
        return false;
    }

    void advance(const Position& p, int distance) {
        if (work.steps < 48 || !risk.left) return;
        if (risk.levels.empty()) {
            risk.left = std::min(work.left/2,risk.ceiling > 100 ? 2600 : 4100);
            if (!reverseStep()) return;
            if (risk.origin) risk.root = Position::fromSmallKey(risk.origin);
            if (risk.choices >= 2 && risk.choices <= int(risk.candidates.size()))
                for (int i = 0; i < risk.choices; ++i)
                    risk.starts.push_back(risk.root.after(risk.candidates[i]));
            risk.levels.resize(MaxPly);
            risk.wait.resize(MaxPly);
            for (auto& claim : twice) {
                const auto& old = claim.position;
                const int v = claim.fresh;
                if (!v) continue;
                const int d = Mate-std::abs(v);
                if (v < 0) {
                    // An earlier seed may already have reached this claim
                    // at a later clock. The claim itself has precedence.
                    int& mark = risk.affected[old.repetitionKey()];
                    if (mark != d) risk.levels[d].push_back(old.repetitionKey());
                    mark = d;
                } else {
                    risk.affected[old.repetitionKey()] = d;
                    int firstLoss = MaxPly;
                    if (!predecessors(old,d,&firstLoss)) return;
                    claim.priorLoss = firstLoss;
                }
            }
        }
        if (p.halfmove+distance > risk.ceiling) return;
        // Grow the reverse allowance only if the remaining forward
        // search actually looks expensive. The total is still bounded by
        // the same proof budget, including every completed reverse step.
        const int target = 320 + 3*(work.steps-risk.spent);
        while (risk.depth < distance) {
            const auto& edges = risk.wait[risk.depth];
            while (risk.pending < edges.size()) {
                if (risk.spent >= target) return;
                const auto& test = edges[risk.pending++];
                auto& level = risk.affected.at(test.parent);
                if (level > 0 || alternative(test.child,test.parent,risk.depth)) continue;
                if (!risk.left || !work.left) return;
                level = risk.depth+1;
                risk.levels[level].push_back(test.parent);
            }
            const auto& level = risk.levels[risk.depth];
            while (risk.cursor < level.size()) {
                if (risk.spent >= target) return;
                Bits key = level[risk.cursor++];
                if (risk.affected.at(key) != risk.depth) continue;
                if (!predecessors(Position::fromSmallKey(key),risk.depth)) return;
            }
            risk.cursor = risk.pending = 0;
            ++risk.depth;
        }
    }

    // A defender can sometimes keep the attacker in a cycle until a draw
    // claim. Check this using a fresh clock at every step. A tighter clock
    // cannot create a win. At a winning turn we need to contain *every*
    // winning move, at a defending turn just one reply. A winning reset or
    // checkmate escapes the defense and can never be accepted as a cycle.
    std::unordered_set<Bits> defense;
    bool defended(const Position& p) const {
        if (!p.halfmove) return false;
        if (defense.contains(p.repetitionKey())) return true;
        // The hypothetical clock is just one here, but these are claims
        // from the actual game, still reachable through reversible moves.
        for (const auto& old : twice) if (old.position.key == p.key &&
                old.position.repetitionKey() == p.repetitionKey()) return true;
        return false;
    }
    bool defend(Position p, int score, std::vector<Bits>& trail, int depth, int& left) {
        if (defended(p)) return true;
        if (!p.halfmove || std::abs(score) == Mate || depth >= 72 || !left || !work.visit()) return false;
        --left;
        // Tentatively accept back edges to ancestors. If any assumption
        // fails, discard all its descendants, including successful siblings
        // that might have depended on it. Only a whole strategy survives.
        const auto mark = trail.size();
        trail.push_back(p.repetitionKey());
        defense.insert(trail.back());
        const bool choose = score < 0;
        auto holds = [&] {
            p.halfmove = 0;
            MoveList moves;
            p.generate(moves);
            struct Option { Move move; int value; };
            std::array<Option,64> options{};
            assert(moves.n <= int(options.size()));
            int n = 0;
            for (Move m : moves) {
                const auto q = p.after(m);
                int after = probe(q);
                if ((choose ? after <= 0 : after >= 0) || defended(q)) {
                    if (choose) return true;
                    continue;
                }
                if (!needsProof(q,after) || covered(q,Mate-std::abs(after))) {
                    if (!choose) return false;
                    continue;
                }
                options[n++] = {m,after};
            }
            std::sort(options.begin(),options.begin()+n,[](auto a, auto b) { return a.value < b.value; });
            for (int i = 0; i < n; ++i) {
                const auto [m,v] = options[i];
                if (defend(p.after(m),v,trail,depth+1,left) == choose) return choose;
            }
            return !choose;
        };
        if (holds()) return true;
        while (trail.size() > mark) {
            defense.erase(trail.back());
            trail.pop_back();
        }
        return false;
    }

    // Solve a threshold question. Any winning choice inside the horizon
    // suffices, even if it is not the fastest win after a defensive error.
    // Keep both the winning strategy and the move refuting a shorter mate.
    // At the first successful horizon these two bounds meet along the PV.
    int within(const Position& p, bool winning, int earliest, int limit) {
        if (!earliest) return 0;
        if (blocked(p) || (!defense.empty() && defended(p))) return Draw;
        if (earliest > limit) return TooLong;
        if (!work.visit()) return Stopped;
        if (!needsProof(p,winning,earliest)) return earliest;
        advance(p,earliest);
        freezeFrontier(p);
        if (!work.left) return Stopped;
        if (covered(p,earliest)) return earliest;

        auto& record = saved[identity(p,limit)];
        if (p.halfmove >= record.drawAt) return Draw;
        auto drawn = [&] {
            record.drawAt = std::min(p.halfmove,record.drawAt);
            return Draw;
        };
        if (record.failed >= limit) return TooLong;
        if (record.distance >= 0 && record.distance <= limit) return record.distance;
        MoveList moves;
        p.generate(moves);
        struct Choice { Move move; int plies, rank; };
        std::array<Choice,64> trials{};
        assert(moves.n <= int(trials.size()));
        int n = 0;
        bool allDraw = true;
        Move longest{};
        int upper = winning ? 0 : earliest;
        for (Move m : moves) {
            auto q = p.after(m);
            if (blocked(q) || (!defense.empty() && defended(q))) {
                if (!winning) return drawn();
                continue;
            }
            const int v = probe(q);
            if (winning && v >= 0) continue;
            assert(winning || v > 0);
            const int d = winning ? Mate+v : Mate-v;
            if (d >= limit) {
                assert(winning);
                allDraw = false;
                continue;
            }
            if (!winning && d+1 == earliest && !longest) longest = m;
            // Discharge easy branches before sorting, even while the reverse
            // search is still dormant. The direct table bound takes precedence:
            // a reset makes every earlier repetition claim unreachable.
            int known = TooLong;
            if (covered(q,d) || !needsProof(q,!winning,d)) known = d;
            else if (auto it = saved.find(identity(q,limit-1)); it != saved.end()) {
                const Record& child = it->second;
                if (q.halfmove >= child.drawAt) {
                    if (!winning) return drawn();
                    continue;
                }
                if (child.failed >= limit-1) {
                    // A refuted horizon still admits a longer mate. Preserve
                    // the defender's witness for the next iteration's PV.
                    if (winning) {
                        allDraw = false;
                        continue;
                    }
                    record.failed = limit;
                    record.resist = m;
                    return TooLong;
                }
                if (child.distance >= 0 && child.distance < limit) known = child.distance;
            }
            if (known >= 0) {
                if (!winning) {
                    upper = std::max(upper,known+1);
                    continue;
                }
                record.move = m;
                return record.distance = known+1;
            }
            const int rank = winning ? d : -d;
            int j = n++;
            for (; j && rank < trials[j-1].rank; --j) trials[j] = trials[j-1];
            trials[j] = {m,d,rank};
        }
        for (int i=0; i<n; ++i) {
            const auto [m,plies,rank] = trials[i];
            const int d = within(p.after(m),!winning,plies,limit-1);
            if (d == Stopped) return Stopped;
            if (winning) {
                if (d >= 0) {
                    record.move = m;
                    return record.distance = d+1;
                }
                allDraw &= d == Draw;
            } else {
                if (d == Draw) return drawn();
                if (d == TooLong) {
                    record.failed = limit;
                    record.resist = m;
                    return TooLong;
                }
                upper = std::max(upper,d+1);
            }
        }
        if (!winning) {
            assert(longest && upper >= earliest);
            record.move = longest;
            return record.distance = upper;
        }
        if (allDraw) return drawn();
        record.failed = limit;
        return TooLong;
    }

public:
    bool searched = false;

    MateProof(std::span<const Bits> history, Probe lookup, ProofBudget& budget)
        : probe(lookup), work(budget) {
        if (!history.empty()) risk.origin = history.back();
        // The caller stops at the last reset or null move. A repeated
        // position with rights cannot be reached from a castling-free table.
        for (int i = 4; i < int(history.size()); ++i) {
            for (int j = i-4; j >= 0; j -= 2) if (history[i] == history[j]) {
                auto old = Position::fromSmallKey(history[i]);
                if (!old.rights) twice.push_back({old,probe(old)});
                break;
            }
        }
    }
    // All root moves share a retrograde search. Before any promotions
    // or captures, include enough clock for each shortest continuation.
    void include(const Position& root, Move move, int score) {
        if (!score || root.tactical(move) || type(root.board[move.from()]) == Pawn) return;
        if (risk.choices < int(risk.candidates.size())) risk.candidates[risk.choices] = move;
        ++risk.choices;
        risk.ceiling = std::max(risk.ceiling,root.halfmove+Mate-std::abs(score));
    }
    bool hasClaims() const { return !twice.empty(); }

    // The selected moves were saved while proving their exact distances.
    // Switch to the fast table walk as soon as no proof was needed.
    bool line(Position p, int score, Move* pv) {
        int left = Mate-std::abs(score);
        while (left && p.halfmove && (!saved.empty() || risk.depth)) {
            const int next = -score + (score > 0 ? -1 : 1);
            Move move{};
            if (covered(p,left)) {
                // The reverse proof guarantees at least one safe fastest
                // continuation. A tied table move can still hit a claim.
                MoveList moves;
                p.generate(moves);
                for (Move m : moves) {
                    const auto q = p.after(m);
                    if (probe(q) == next && (!q.halfmove || !marked(q,left-1))) { move = m; break; }
                }
            } else {
                auto it = saved.find(identity(p,left));
                if (it == saved.end()) break;
                if (it->second.distance != left) return false;
                const Record& proof = it->second;
                // A tight AND bound has a witness for its lower bound too:
                // a fresh longest defense, or the move that refuted the
                // preceding horizon. The latter can be off the table PV.
                move = proof.move;
                if (!(left & 1) && probe(p) != score) {
                    auto refutation = saved.find(identity(p,left-2));
                    if (refutation == saved.end() || refutation->second.failed != left-2) return false;
                    move = refutation->second.resist;
                }
            }
            if (!move || !work.visit()) return false;
            *pv++ = move;
            p.play(move);
            score = next;
            --left;
        }
        return walkMate(p,score,left,pv,probe,work);
    }

    std::optional<int> solve(const Position& p, int score, int ceiling, Move* pv = nullptr,
                             int allowance = 8192) {
        if (!score || std::abs(score) == Mate) return score;
        if (blocked(p) || (!defense.empty() && defended(p))) return 0;
        const int distance = Mate-std::abs(score);
        if (!needsProof(p,score)) {
            if (distance > ceiling || !pv || walkMate(p,score,distance,pv,probe,work)) return score;
            return {};
        }
        if (!searched) {
            risk.start = p.halfmove - 1;
            if (risk.choices <= 1) {
                risk.origin = p.repetitionKey();
                risk.start = p.halfmove;
            }
            searched = true;
            risk.ceiling = std::max(risk.ceiling,p.halfmove+distance);
            if (risk.ceiling < 100) risk.ceiling = std::min(100,risk.ceiling+4);
        }
        // Only a branching proof draws on the shared search allowance.
        // A direct table walk above remains available after it runs out.
        work.left = std::min(work.left,allowance);
        for (int limit = distance; limit <= ceiling; limit += 2) {
            const int d = within(p,score > 0,distance,limit);
            if (d == Stopped) return {};
            if (d == Draw) return 0;
            if (d == TooLong) {
                if (limit == distance && p.byType[Pawn] && p.byType[Queen]) {
                    std::vector<Bits> trail;
                    int left = 512;
                    const bool draw = defend(p,score,trail,0,left);
                    if (!work.left) return {};
                    if (draw) return 0;
                }
                continue;
            }
            if (d != limit) return {};
            int exact = (score > 0 ? 1 : -1) * (Mate-d);
            if (pv && !line(p,exact,pv)) return {};
            return exact;
        }
        return {};
    }
};

} // namespace parallax::endgame
