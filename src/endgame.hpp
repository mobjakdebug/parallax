#pragma once

#include "mateproof.hpp"

namespace parallax::endgame {

constexpr int Win = 25000;

// The rating model uses the original branch-by-branch proof order and work
// accounting. Changing the fallback point here changes the reply features
// and probabilities, even when the full-strength mate distance agrees.
template<class Probe>
class RatingProof {
    struct Path {
        std::array<Bits,100 + MaxPly> keys;
        int size = 0;
        void push(const Position& p) { keys[size++] = p.repetitionKey(); }
        bool repeats(const Position& p) const { return p.threefold({keys.data(),std::size_t(size)}); }
    } path;
    Probe probe;
    ProofBudget& work;

    struct Attempt {
        int distance = -1; // no proof within the given horizon
        bool draw = false; // a draw can be forced, even beyond the horizon
    };

    Attempt within(const Position& p, int score, int limit, Move* pv) {
        if (!score) return {-1,true};
        const int earliest = Mate-std::abs(score);
        if (!earliest) return {0,false}; // checkmate takes precedence
        if (path.repeats(p)) return {-1,true};
        if (earliest > limit || !work.visit()) return {};
        if (!needsProof(p,earliest)) {
            if (!pv || walkMate(p,score,earliest,pv,probe,work)) return {earliest,false};
            return {};
        }

        MoveList moves;
        p.generate(moves);
        path.push(p);
        const bool winning = score > 0;
        int best = winning ? limit+1 : 0;
        bool allDraw = true, over = false;
        std::array<Move,MaxPly> tail;
        for (Move m : moves) {
            const auto q = p.after(m);
            const int after = probe(q);
            if (winning && after >= 0) {
                // A draw or a loss is no help in a proof of a win. A loss
                // can still be blundered into by this side, so distinguish
                // that from a draw when considering every winning choice.
                continue;
            }
            assert(winning || after > 0);
            const int horizon = winning ? best-2 : limit-1;
            const auto result = within(q,after,horizon,pv ? tail.data() : nullptr);
            if (result.draw && !winning) {
                --path.size;
                return result;
            }
            allDraw &= result.draw;
            if (result.distance < 0) {
                over = true;
                continue;
            }
            const int d = result.distance+1;
            if ((winning && d < best) || (!winning && d > best)) {
                best = d;
                if (pv) {
                    pv[0] = m;
                    std::copy_n(tail.begin(),d-1,pv+1);
                }
            }
            if (winning && best == earliest) break;
        }
        --path.size;
        if (winning && best <= limit) return {best,false};
        if (!winning && !over) return {best,false};
        return {-1,winning && allDraw};
    }

    bool needsProof(const Position& p, int plies) const {
        const int past = std::min(path.size,p.halfmove);
        // Inspect the first relevant occurrence of each possible target.
        // A same-side return takes at least four plies. Ignore positions
        // that can only be reached after the reported mate or clock reset.
        for (int i = 1; i <= past; ++i) {
            const int next = i >= 4 ? i%2 : 4-i;
            if (next >= plies || next+p.halfmove >= 100) continue;
            const Bits key = path.keys[path.size-i];
            for (int j = i+4; j <= past; j += 2)
                if (key == path.keys[path.size-j]) return true;
        }
        return false;
    }

public:
    RatingProof(std::span<const Bits> history, Probe lookup, ProofBudget& budget)
        : probe(lookup), work(budget) {
        std::copy(history.begin(),history.end(),path.keys.begin());
        path.size = int(history.size());
    }

    bool searched = false;
    // Call with room for any continuation within the chosen
    // ceiling. A distance beyond the ceiling is only returned when it is
    // known without a history search, and no continuation is written.
    std::optional<int> solve(const Position& p, int score, int ceiling, Move* pv = nullptr) {
        if (!score) return 0;
        const int distance = Mate-std::abs(score);
        if (!distance) return score;
        if (path.repeats(p)) return 0;
        if (!needsProof(p,distance)) {
            if (distance > ceiling) return score;
            if (!pv || walkMate(p,score,distance,pv,probe,work)) return score;
            return {};
        }
        searched = true;
        for (int limit = distance; limit <= ceiling && work.left; limit += 2) {
            const Attempt result = within(p,score,limit,pv);
            if (result.distance >= 0)
                return (score > 0 ? 1 : -1) * (Mate-result.distance);
            if (result.draw) return 0;
        }
        return {};
    }
};

// Rank is the exact score of a legal successor from its parent's point of
// view. Keep the same convention when counting replies or following a line.
template<class Rank>
int chances(const Game& game, Move m, Rank rank) {
    Game child = game;
    child.push(m);
    const auto& q = child.pos;
    if (q.population != game.pos.population || q.halfmove >= 100 || q.insufficient() || child.threefold()) return 0;
    MoveList replies;
    q.generate(replies);
    int mistakes = 0;
    for (Move reply : replies) mistakes += rank(child,q.after(reply)) < 0;
    return 1024*mistakes/(1+replies.n);
}

template<class Rank>
void continueLine(const Game& game, Line& line, Rank rank) {
    Game path = game;
    const bool mate = mateScore(line.score);
    const int base = mate ? Mate : Win;
    int left = base-std::abs(line.score)-1;
    const int capacity = mate ? left+1 : 8;
    path.keys.reserve(path.keys.size()+capacity);
    line.pv.reserve(capacity);
    path.push(line.pv[0]);
    int sign = line.score > 0 ? -1 : 1;
    // Mate paths run to completion. For DTZ, stop at the first irreversible
    // move or eight plies, whichever comes first. Promotions can change a
    // pawn win into a known rook or queen mate on the last ply of a DTZ line.
    while (left > 0 && (mate || line.pv.size() < 8)) {
        if (mate && path.pos.population == 3) {
            auto m = three::step(path.pos,left);
            if (m && !path.pos.after(m).threefold(path.keys)) {
                line.pv.push_back(m);
                path.push(m);
                --left;
                sign = -sign;
                continue;
            }
        }
        MoveList moves;
        path.pos.generate(moves);
        Move next{};
        for (Move m : moves) {
            int s = rank(path,path.pos.after(m));
            if (s == sign*(base-left) || (!mate && left == 1 && sign > 0 && s >= Mate-MaxPly)) {
                next = m;
                break;
            }
        }
        if (!next) break; // The preceding game history may allow a draw claim.
        line.pv.push_back(next);
        path.push(next);
        --left;
        sign = -sign;
    }
}

template<class Rank>
std::optional<Result> ranked(const Game& game, const std::vector<Move>& allowed, int lines, bool detail, Rank rank) {
    if (allowed.empty() || game.pos.halfmove >= 100 || game.threefold()) return {};
    Result result;
    result.tbHits = 1;
    // Sort small records. Allocate continuations only for requested lines.
    struct Ranked { Move move; int score, index; };
    std::array<Ranked,256> choices;
    if (allowed.size() > choices.size()) return {};
    int size = 0;
    for (Move m : allowed) {
        choices[size] = {m,rank(game,game.pos.after(m)),size};
        ++size;
    }
    auto better = [](const Ranked& a, const Ranked& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.move.promo() != b.move.promo()) return a.move.promo() > b.move.promo();
        return a.index < b.index;
    };
    auto first = choices.begin(), last = first + size;
    lines = std::clamp(lines,1,size);
    if (lines == 1) std::iter_swap(first,std::min_element(first,last,better));
    else std::sort(first,last,better);
    // Among draws, prefer giving the opponent more opportunities to err.
    // A guaranteed better result always takes priority.
    if (detail && !first->score) {
        int highest = -1;
        auto pick = first;
        // In single-PV mode only the first entry is in sorted order.
        for (auto i = first; i != last; ++i) if (!i->score) {
            int n = chances(game,i->move,rank);
            if (n > highest || (n == highest && better(*i,*pick))) { highest = n; pick = i; }
        }
        std::rotate(first,pick,pick+1);
    }
    result.best = first->move;
    result.lines.reserve(lines);
    for (int i = 0; i < lines; ++i) result.lines.push_back({choices[i].score,{choices[i].move}});
    if (detail) for (auto& line : result.lines)
        if (line.score && line.score != Mate-1) continueLine(game,line,rank);
    return result;
}

template<class Probe>
std::optional<Result> mateRoot(const Game& game, const std::vector<Move>& allowed, int lines,
                               bool practical, ProofBudget& work, Probe probe) {
    if (allowed.empty() || game.pos.halfmove >= 100 || game.threefold()) return {};
    const std::span<const Bits> keys(game.keys);
    // A quiet child has one more reversible ply than its parent.
    const auto history = keys.last(std::min(keys.size(),std::size_t(game.pos.halfmove+1)));
    MateProof<Probe> proof(history,probe,work);
    struct Entry { Move move; int score, order; };
    std::array<Entry,256> ranked;
    if (allowed.size() > ranked.size()) return {};
    auto first = ranked.begin(), last = first;
    auto better = [](const Entry& a, const Entry& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.move.promo() != b.move.promo()) return a.move.promo() > b.move.promo();
        return a.order < b.order;
    };
    auto parentScore = [](int v) { return v ? -v+(v > 0 ? 1 : -1) : 0; };
    auto childScore = [](int v) { return -v+(v > 0 ? -1 : 1); }; // nonzero only
    lines = std::clamp(lines,1,int(allowed.size()));
    for (Move m : allowed) {
        const int v = probe(game.pos.after(m));
        if (v && Mate-std::abs(v) > MaxPly-2) return {};
        *last = {m,parentScore(v),int(last-first)};
        ++last;
    }
    if (proof.hasClaims()) {
        // Compute the common clock bound before the first branch can start
        // a reverse search, including moves requested only for MultiPV.
        for (auto i = first; i != last; ++i) proof.include(game.pos,i->move,i->score);
        // A claim may delay or draw a table win. It can never accelerate
        // one. Keep proven wins in order and stop once even the best
        // remaining table move cannot enter the requested set of lines.
        std::sort(first,last,better);
        for (auto i = first; i != last; ++i) {
            if (i-first >= lines && first[lines-1].score > 0 && !better(*i,first[lines-1])) {
                last = i;
                break;
            }
            if (!i->score) continue;
            auto v = proof.solve(game.pos.after(i->move),childScore(i->score),MaxPly-2);
            if (!v || (*v && Mate-std::abs(*v) > MaxPly-2)) return {};
            i->score = parentScore(*v);
            if (i->score > 0)
                for (auto j = i; j != first && better(*j,j[-1]); --j) std::iter_swap(j,j-1);
        }
    }
    if (lines == 1) std::iter_swap(first,std::min_element(first,last,better));
    else std::sort(first,last,better);
    if (practical && !first->score) {
        // Single-PV selection used to swap the best move (often a promotion)
        // with the first generated move, then scan that order for chances.
        // Reproduce the swap in the tie indices after any proof reordering.
        if (lines == 1 && first->order) {
            auto original = std::find_if(first+1,last,[](const Entry& e) { return !e.order; });
            assert(original != last); // a draw requires examining every move
            std::swap(first->order,original->order);
        }
        auto historyRank = [&probe](const Game& g, const Position& q) {
            return q.threefold(g.keys) ? 0 : -probe(q);
        };
        int highest = -1;
        auto pick = first;
        for (auto i = first; i != last; ++i) if (!i->score) {
            const int n = chances(game,i->move,historyRank);
            if (n > highest || (n == highest && better(*i,*pick))) { highest = n; pick = i; }
        }
        std::rotate(first,pick,pick+1);
    }
    Result result;
    result.tbHits = 1;
    result.best = first->move;
    result.lines.reserve(lines);
    for (int i = 0; i < lines; ++i) {
        const auto& [m,score,order] = ranked[i];
        result.lines.push_back({score,{m}});
        if (!score || score == Mate-1) continue;
        auto& pv = result.lines.back().pv;
        pv.resize(Mate-std::abs(score));
        if (!proof.line(game.pos.after(m),childScore(score),pv.data()+1)) return {};
    }
    return result;
}

} // namespace parallax::endgame
