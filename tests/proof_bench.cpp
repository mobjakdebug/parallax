// Replay the ranked mate distances at production limits. For every main line,
// give the child a separate budget and no results from its parent's proof.
#include "fourbase.hpp"
#include "mateproof.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

using namespace parallax;

namespace {

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Counts {
    int calls = 0, solved = 0, steps = 0, peak = 0;
    void add(const endgame::ProofBudget& work, int limit, bool success) {
        require(work.left >= 0 && work.steps >= 0 && work.left + work.steps == limit, "bad proof accounting");
        ++calls;
        solved += success;
        steps += work.steps;
        peak = std::max(peak,work.steps);
    }
    void report(const char* name) const {
        std::cout << name << ": " << solved << '/' << calls << ", steps " << steps << ", peak " << peak << '\n';
    }
};

Counts roots, supplemental, scores, lines;
int variations = 0, plies = 0;

void replay(Game game, std::span<const Move> moves, bool mate) {
    for (Move m : moves) {
        require(game.outcome().empty() && m && game.pos.legal(m), "illegal continuation");
        game.push(m);
    }
    if (mate) require(game.outcome() == "checkmate", "line did not end in checkmate");
}

void child(Game game, Move move, int parentScore) {
    game.push(move);
    const auto& p = game.pos;
    const auto past = std::min({p.halfmove,99,int(game.keys.size())-1});
    const auto history = std::span<const Bits>(game.keys).first(game.keys.size()-1).last(past >= 5 ? past : 0);
    auto probe = [](const Position& q) { return four::applies(q) ? four::score(q,0) : three::score(q,0); };
    const int fresh = game.threefold() ? 0 : probe(p);
    const int expected = -parentScore + (parentScore < 0) - (parentScore > 0);
    for (bool full : {false,true}) {
        endgame::ProofBudget work{4096};
        endgame::MateProof proof(history,probe,work);
        std::array<Move,MaxPly> tail{};
        auto score = proof.solve(p,fresh,MaxPly-2,full ? tail.data() : nullptr);
        (full ? lines : scores).add(work,4096,score.has_value());
        if (!score) continue;
        require(*score == expected, "child disagrees with root");
        if (full && expected) replay(game,std::span(tail).first(Mate-std::abs(expected)),true);
    }
}

Move parse(const Position& p, const std::string& code) {
    Move m = p.parseUci(code);
    if (!m) throw std::runtime_error("illegal move: " + code);
    return m;
}

void test(const std::string& row, std::unordered_set<std::string>& seen) {
    std::istringstream fields(row);
    std::string suite, id, fen, played, subset, answers;
    for (auto field : {&suite,&id,&fen,&played,&subset})
        require(bool(std::getline(fields,*field,'\t')), "missing field");
    require(seen.insert(suite + ':' + id).second, "duplicate request");
    int count;
    require(bool(fields >> count) && count > 0 && count <= 256, "invalid MultiPV");
    Game game(Position::parse(fen));
    std::istringstream history(played), filter(subset);
    for (std::string code; history >> code;) {
        require(game.outcome().empty(), "move after game over");
        game.push(parse(game.pos,code));
    }
    const auto& p = game.pos;
    require(game.outcome().empty() && !p.rights && p.population <= 4, "invalid root");
    MoveList legal, selected;
    p.generate(legal);
    if (subset != "*") for (std::string code; filter >> code;) {
        Move m = parse(p,code);
        require(!selected.contains(m), "duplicate searchmove");
        selected.add(m);
    }
    std::vector<Move> allowed;
    for (Move m : legal) if (subset == "*" || selected.contains(m)) allowed.push_back(m);
    require(!allowed.empty(), "empty searchmoves");
    const bool extra = suite == "fallback";
    endgame::ProofBudget work{8192};
    auto result = four::applies(p) ? four::root(game,allowed,count,true,work) : three::root(game,allowed,count,work);
    (extra ? supplemental : roots).add(work,8192,result.has_value());
    if (!result) {
        std::cout << "Unresolved: " << suite << ':' << id << '\n';
        return;
    }
    require(result->nodes == 0 && result->tbHits == 1 && int(result->lines.size()) == std::min(count,int(allowed.size())),
            "incomplete result");
    for (const auto& line : result->lines) {
        const auto& pv = line.pv;
        require(!line.lowerBound && !pv.empty(), "missing exact line");
        require(std::find(allowed.begin(),allowed.end(),pv.front()) != allowed.end(), "move outside subset");
        const int d = line.score ? Mate-std::abs(line.score) : 0;
        require(d >= 0 && d < MaxPly && int(pv.size()) == (d ? d : 1) && d%2 == (line.score > 0), "bad length");
        const auto expected = pv.front().uci() + ':' + std::to_string(line.score < 0 ? -d : d);
        require(bool(fields >> answers) && answers == expected, "wrong move, rank or mate distance");
        replay(game,pv,line.score != 0);
        if (!extra) {
            ++variations;
            plies += int(pv.size());
            child(game,pv.front(),line.score);
        }
    }
    require(!(fields >> answers) && result->best == result->lines.front().pv.front(), "wrong best move or line count");
}

} // namespace

int main() {
    std::string row;
    std::unordered_set<std::string> seen;
    try {
        require(std::getline(std::cin,row) && row == "suite\tid\tfen\tmoves\tsearchmoves\tmultipv\tsigned_plies", "wrong header");
        while (std::getline(std::cin,row)) test(row,seen);
        require(std::cin.eof() && roots.calls == 16560 && supplemental.calls == 461, "incomplete benchmark");
        roots.report("Main roots");
        std::cout << variations << " main lines, " << plies << " plies\n";
        scores.report("Child scores");
        lines.report("Child continuations");
        supplemental.report("Supplemental roots");
    } catch (const std::exception& e) {
        std::cerr << e.what() << " at " << row << '\n';
        return 1;
    }
}
