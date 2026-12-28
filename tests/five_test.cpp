// Exact five-piece rook endings: both orientations of the image, the last
// legal ply before a draw, and moves into the four-piece tables.
#include "endgame.hpp"
#include "fivebase.hpp"

#include <iostream>
#include <stdexcept>

using namespace parallax;

namespace {
void require(bool ok, const Position& p) {
    if (!ok) throw std::runtime_error("wrong rook ending: " + p.fen());
}

void distances(Engine& engine) {
    // Signed distances independently checked against unrounded Syzygy.
    // One side of each material class is reconstructed from its successors.
    struct Case { const char* fen; int dtz; };
    constexpr Case cases[] = {
        {"8/1R6/8/6r1/2K5/8/8/k1B5 b - - 0 1", -100},
        {"8/8/8/4R3/2K5/r7/8/Bk6 w - - 0 1", 99},
        {"8/8/8/8/R7/K2k4/1r6/2N5 b - - 0 1", -22},
        {"Kn6/8/k7/r7/1R6/8/8/8 b - - 0 1", 35},
        {"1r6/8/8/8/8/8/3k4/KRR5 b - - 0 1", -38},
        {"8/8/8/4k3/8/r7/8/KRR5 w - - 0 1", 31},
        {"8/1r6/8/8/8/8/3k4/KQ2R3 b - - 0 1", -16},
        {"kqr5/3K4/8/8/R7/8/8/8 b - - 0 1", 11},
        {"8/5r2/7k/8/8/2P5/8/KR6 b - - 0 1", -30},
        {"kr6/5R2/2p4K/8/8/8/8/8 b - - 0 1", 17},
    };
    std::atomic<bool> stop{false};
    Limits limits;
    limits.nodes = 1;
    Options opts;
    opts.nativeFour = false;
    for (auto [fen,d] : cases) {
        auto p = Position::parse(fen);
        require(five::applies(p) && five::distance(p) == d,p);
        const int sign = d > 0 ? 1 : -1;
        require(five::scoreAfterReset(p,3) == sign*(endgame::Win-3),p);
        const int last = 100-std::abs(d);
        for (int clock : {last,last+1}) {
            p.halfmove = clock;
            auto result = engine.search(Game(p),limits,opts,stop);
            const int expected = clock == last ? sign*(endgame::Win-std::abs(d)) : 0;
            require(!result.nodes && result.tbHits == 1 && result.lines.size() == 1,p);
            const auto& line = result.lines.front();
            require(line.score == expected && !line.lowerBound && line.pv.size() == (expected ? 8u : 1u),p);
            require(result.best == line.pv.front(),p);
            Game game(p);
            int remaining = d;
            for (Move m : line.pv) {
                require(game.outcome().empty() && game.pos.legal(m),game.pos);
                game.push(m);
                if (!expected) break;
                remaining = (remaining > 0 ? 1 : -1)-remaining;
                require(game.pos.halfmove && five::applies(game.pos) && five::distance(game.pos) == remaining,game.pos);
            }
        }
    }
}

void lastPly(Engine& engine) {
    // Only the rook wins among promotions in the first position, and only
    // the knight in the second. Check all four promotion scores via MultiPV.
    struct Case { const char* fen; const char* move; int score; };
    constexpr Case cases[] = {
        {"6R1/5P1k/4K3/8/8/8/5r2/8 w - - 99 1", "f7f8r", 24999},
        {"R2K4/r3P1k1/8/8/8/8/8/8 w - - 99 1", "e7e8n", 24999},
        {"8/7k/8/8/5Rr1/8/6Q1/7K w - - 99 1", "f4g4", 24999},
        {"8/2R5/8/8/1k3Kr1/3q4/8/8 w - - 99 1", "f4g4", -24999},
        {"5k1K/8/1r6/5P2/8/8/8/2R5 b - - 99 1", "b6h6", Mate-1},
    };
    std::atomic<bool> stop{false};
    Options opts;
    opts.multiPV = 4;
    for (auto [fen,code,score] : cases) {
        Game game(Position::parse(fen));
        const auto& p = game.pos;
        const auto best = p.parseUci(code);
        require(best && five::applies(p),p);
        MoveList moves;
        p.generate(moves);
        Limits limits;
        limits.nodes = 1;
        auto& allowed = limits.rootMoves.emplace();
        for (Move m : moves) if (m == best || (best.promo() && m.promo() && m.to() == best.to()))
            allowed.push_back(m);
        auto r = engine.search(game,limits,opts,stop);
        require(r.best == best && r.tbHits == 1 && !r.nodes && r.lines.size() == (best.promo() ? 4u : 1u),p);
        for (const auto& line : r.lines) {
            require(!line.lowerBound && line.pv.size() == 1,p);
            require(line.score == (line.pv.front() == best ? score : 0),p);
        }
    }
}
} // namespace

int main() try {
    Engine engine(1);
    distances(engine);
    lastPly(engine);
    std::cout << "Five-piece rook distances, clock boundaries, underpromotions and captures passed\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
