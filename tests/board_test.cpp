#include "board.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>
#include <tuple>

using namespace parallax;

namespace {
void require(bool ok, std::string what) {
    if (!ok) throw std::runtime_error(std::move(what));
}

// Slow independent reference: enumerate *legal* recaptures on the target,
// picking the same least valuable piece and using square order for ties.
int referenceExchange(const Position& p, Move move) {
    int gain = value[p.victim(move)] + (move.promo() ? value[move.promo()]-value[Pawn] : 0);
    Position q = p.after(move);
    MoveList list;
    q.generate(list,true);
    Move next{};
    auto priority = [&](Move m) { return 64*type(q.board[m.from()]) + m.from(); };
    for (Move m : list) if (m.to() == move.to() && (!m.promo() || m.promo() == Queen) &&
                             (!next || priority(m) < priority(next))) next = m;
    return next ? gain - std::max(0,referenceExchange(q,next)) : gain;
}

void roundtrip(const Position& p) {
    auto fen = p.fen();
    Position q = Position::parse(fen);
    require(p.key == q.key && p.pawnKey == q.pawnKey && p.occupied() == q.occupied(), fen);
    require(p.population == count(p.occupied()) && p.material == q.material, "material: " + fen);
    for (int i = Pawn; i <= King; ++i) require(p.byType[i] == q.byType[i], fen);
    if (p.population <= 4) {
        auto copy = Position::fromSmallKey(p.repetitionKey());
        require(copy.repetitionKey() == p.repetitionKey() && p.key == copy.key && p.pawnKey == copy.pawnKey &&
                copy.turn == p.turn && copy.rights == p.rights && copy.ep == (p.epSources() ? p.ep : NoSquare) &&
                copy.material == p.material && copy.population == p.population &&
                std::equal(p.board,p.board+64,copy.board), "small diagram: " + fen);
    } else require(p.repetitionKey() == p.key, "ordinary repetition key: " + fen);
    MoveList moves, noisy;
    p.generate(moves);
    p.generate(noisy, true);
    CheckMap checks(p);
    require(p.hasMove() == (moves.n > 0), fen);
    for (Move m : moves) {
        require(p.legal(m), "single move validation: " + fen + " " + m.uci());
        require(p.parseSan(p.san(m)) == m && p.parseUci(m.uci()) == m, fen + " " + m.uci());
        require(noisy.contains(m) == (p.check() || p.tactical(m)), "noisy: " + fen + " " + m.uci());
        Position child = p.after(m);
        if (checks.gives(p,m) != child.check()) throw std::runtime_error("check map: " + fen + " " + m.uci());
        require(!child.attacked(child.king(p.turn), child.turn, child.occupied()), "illegal move: " + fen);
        int exchange = p.see(m);
        if (exchange != referenceExchange(p,m))
            throw std::runtime_error("illegal exchange: " + fen + " " + m.uci());
        for (int bound : {exchange, exchange+1, -50, 0, 1, 100})
            if (p.seeAtLeast(m, bound) != (exchange >= bound))
                throw std::runtime_error("exchange threshold: " + fen + " " + m.uci());
    }
    for (Move m : noisy) require(moves.contains(m), "extra noisy move: " + fen);
}

void testBoard(bool longTest) {
    // Standard perft positions 1–6, Chess Programming Wiki.
    const struct Fixture { const char* fen; int depth; int nodes; int extra; } fixtures[] = {
        {StartFen, 5, 4865609, 119060324},
        {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603, 193690690},
        {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624, 11030083},
        {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333, 15833292},
        {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487, 89941194},
        {"r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594, 164075551},
    };
    auto start = std::chrono::steady_clock::now();
    std::uint64_t nodes = 0;
    for (auto fixture : fixtures) {
        Position p = Position::parse(fixture.fen);
        roundtrip(p);
        auto n = perft(p, fixture.depth + longTest);
        require(n == std::uint64_t(longTest ? fixture.extra : fixture.nodes),
                "perft: got " + std::to_string(n) + " for " + fixture.fen);
        nodes += n;
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "perft: " << nodes << " leaves, " << nodes / secs / 1e6 << " M/s\n";

    Position pinned = Position::parse("8/8/8/4KPpr/8/8/8/4k3 w - g6 0 2");
    require(!pinned.epSources() && !pinned.parseUci("f5g6"), "ep horizontal pin");
    require(pinned.key == Position::parse("8/8/8/4KPpr/8/8/8/4k3 w - - 0 2").key, "unusable ep key");
    Position ep = Position::parse("8/8/8/4KPp1/8/8/8/4k3 w - g6 0 2");
    require(ep.epSources() && ep.parseUci("f5g6"), "legal ep");
    require(ep.key != Position::parse("8/8/8/4KPp1/8/8/8/4k3 w - - 0 2").key, "legal ep key");
    require(ep.see(ep.parseUci("f5g6")) == 100, "ep exchange");
    require(!ep.parseSan("g6") && ep.parseSan("fxg6") == ep.parseUci("f5g6"), "ep SAN capture");
    auto ambiguity = Position::parse("3k4/8/8/8/8/8/8/1N2KN2 w - -");
    require(!ambiguity.parseSan("Nd2") && !ambiguity.parseSan("Nbxd2") &&
            ambiguity.parseSan("Nbd2") == ambiguity.parseUci("b1d2"), "ambiguous SAN");
    require(!Position::parse(StartFen).parseSan("e4=X"), "invalid promotion");
    for (auto [fen, move, gain] : {
            std::tuple{"4k3/4n3/8/5p2/8/3B4/8/K3R3 w - -", "d3f5", 100},
            std::tuple{"4k3/6n1/8/5p2/4B3/8/8/K3R3 w - -", "e4f5", 100},
            std::tuple{"4k3/4r3/4p3/8/8/8/4R3/K7 w - -", "e2e6", -410}}) {
        auto p = Position::parse(fen);
        auto m = p.parseUci(move);
        require(m && p.see(m) == gain && p.seeAtLeast(m,gain) && !p.seeAtLeast(m,gain+1), "pinned exchange");
    }
    require(Position::parse("4kb2/8/8/8/8/8/8/2B1K3 w - -").insufficient(), "same bishops");
    require(!Position::parse("2b1k3/8/8/8/8/8/8/2B1K3 w - -").insufficient(), "opposite bishops");
    require(!Position::parse("4k3/8/8/8/8/8/8/2N1K1N1 w - -").insufficient(), "two knights");
    Game g;
    for (int i = 0; i < 2; ++i) {
        require(!g.threefold(), "early repetition");
        for (auto move : {"g1f3", "g8f6", "f3g1", "f6g8"}) g.push(g.pos.parseUci(move));
    }
    require(g.threefold(), "missed repetition");
    auto cycles = [](const char* fen, std::array<const char*,4> moves, int lastChange) {
        Game game(Position::parse(fen));
        for (int i = 0; i < 8+lastChange; ++i) {
            roundtrip(game.pos);
            auto m = game.pos.parseUci(moves[i%4]);
            require(m && !game.threefold(), "unexpected repetition: " + game.pos.fen());
            bool claim = game.pos.after(m).threefold(game.keys);
            game.push(m);
            require(game.threefold() == claim,"pre-move repetition test");
        }
        require(game.threefold(), "missed small ending repetition: " + game.pos.fen());
    };
    // A return after a legal en-passant right expires or a rook moves off
    // its starting square is a different position. A phantom target is not.
    cycles("8/8/8/4KPp1/8/8/8/4k3 w - g6 0 2", {"e5d5","e1d1","d5e5","d1e1"}, 1);
    cycles("8/8/8/4K1p1/8/8/8/4k3 w - g6 0 2", {"e5d5","e1d1","d5e5","d1e1"}, 0);
    // The two rooks lose their castling rights on different plies.
    cycles("4k2r/8/8/8/8/8/8/R3K3 w Qk - 0 1", {"a1a2","h8h7","a2a1","h7h8"}, 2);
    for (auto fen : {"", "8/8/8/8/8/8/8/8 w - -", "4k3/8/8/8/8/8/8/4K3 w K -",
                     "4k3/44/8/8/8/8/8/4K3 w - -", "4k3/8/8/3p4/8/8/8/4K3 w - d6 1 2",
                     "4k3/8/8/8/8/8/PPPPPPPP/B1B1K3 w - -", "4k3/8/8/8/8/3n1n2/8/4K3 w - -",
                     "4k3/8/8/8/8/8/8/4K3 w - e6", "4k3/8/8/8/8/8/8/4K2P w - -",
                     "4k3/8/8/8/8/8/8/4K3 w - - 0 -1", "4k3/4K3/8/8/8/8/8/8 w - -"}) {
        try { (void)Position::parse(fen); }
        catch (const std::invalid_argument&) { continue; }
        throw std::runtime_error(std::string("accepted invalid FEN: ") + fen);
    }
    std::mt19937 rng(503);
    for (int game = 0; game < (longTest ? 200 : 12); ++game) {
        Position p = Position::parse(StartFen);
        for (int ply = 0; ply < 160; ++ply) {
            roundtrip(p);
            MoveList moves;
            p.generate(moves);
            if (ply % 20 == 0 && (game < 4 || longTest)) {
                std::array<bool,65536> legal{};
                for (Move m : moves) legal[m.raw] = true;
                for (unsigned i = 0; i < legal.size(); ++i) {
                    Move m{};
                    m.raw = i;
                    if (p.legal(m) != legal[i])
                        throw std::runtime_error("single move mismatch: " + p.fen() + " raw=" + std::to_string(i));
                }
            }
            if (!moves.n) break;
            p.play(moves[rng() % moves.n]);
        }
    }
    std::cout << "board tests passed\n";
}
} // namespace

int main(int argc, char** argv) try {
    testBoard(argc > 1 && std::string_view(argv[1]) == "--long");
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
