#include "evaluate.hpp"
#include "endgame.hpp"
#include "fourbase.hpp"
#include "kpk.hpp"
#include "matebase.hpp"
#include "pawnbase.hpp"
#include "pawnmate.hpp"
#include "perception.hpp"
#include "table.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>
#include <thread>

using namespace parallax;

namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void verifyUpdates(const Position& pos) {
    net::Accumulator root, delta, refresh;
    root.init(pos);
    MoveList list;
    pos.generate(list);
    for (Move m : list) {
        Position next = pos.after(m);
        delta.update(root, pos, m, next);
        refresh.init(next);
        for (auto c : {White, Black}) require(delta.sum[c] == refresh.sum[c], "accumulator " + pos.fen() + " " + m.uci());
        require(delta.score(next) == refresh.score(next), "network score");
    }
}

void networkTests() {
    for (auto fen : {"r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1", "8/8/8/4KPp1/8/8/8/4k3 w - g6 0 2",
                     "r3k3/1P6/8/8/8/8/8/4K3 w - - 0 1", "8/8/8/8/8/4K3/6p1/1k5R b - - 0 1"})
        verifyUpdates(Position::parse(fen));
    std::mt19937 rng(41);
    for (int i = 0; i < 10; ++i) {
        Position pos = Position::parse(StartFen);
        for (int j = 0; j < 80; ++j) {
            verifyUpdates(pos);
            MoveList list;
            pos.generate(list);
            if (!list.n) break;
            pos.play(list[rng() % list.n]);
        }
    }
    for (auto fen : {"rnb1kbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
                     "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNB1KBNR b KQkq - 0 1"}) {
        const auto p = Position::parse(fen);
        net::Accumulator acc;
        acc.init(p);
        require(acc.score(p) > 400 && linear(p) > 400, "score orientation");
    }
    for (auto fen : {"4k3/8/8/8/8/2Q5/8/4K3 w - - 0 1", "4k3/8/2q5/8/8/8/8/4K3 b - - 0 1",
                     "4k3/8/8/8/8/2Q5/4P3/4K3 w - - 0 1", "4k3/4p3/2q5/8/8/8/8/4K3 b - - 0 1"}) {
        const auto p = Position::parse(fen);
        net::Accumulator acc;
        acc.init(p);
        require(evaluate(p,&acc) > 1500 && evaluate(p) > 1500, "bare king conversion");
    }
    auto wrong = Position::parse("k7/8/P1K5/8/8/8/1B6/8 w - -");
    require(wrong.wrongBishopDraw() && Game(wrong).outcome().empty(), "wrong rook-pawn bishop");
    require(!Position::parse("k7/8/P1K5/8/8/8/2B5/8 w - -").wrongBishopDraw(), "winning bishop color");
    std::cout << "incremental network tests passed\n";
}

void tableTests() {
    Table tt(1);
    tt.next();
    Move m(8, 24);
    tt.save(15, 5, 7, Mate-11, 100, Exact, m);
    auto h = tt.probe(15, 2);
    require(h.move == m && h.depth == 7 && h.score == Mate-8 && h.eval == 100 && h.bound == Exact, "mate normalization");
    tt.save(16, 1, 2, 8-Mate, -325, Lower, {});
    h = tt.probe(16, 4);
    require(!h.move && h.score == 11-Mate && h.eval == -325 && h.bound == Lower, "mated normalization");
    Move promotion(49,57,Move::PromoteQ);
    tt.save(17, 2, 3, 1400, 600, Lower, promotion, true);
    h = tt.probe(17, 1);
    require(h.move == promotion && h.forced && h.depth == 3 && h.score == 1400, "forced TT move");
    tt.save(17, 0, 4, 1100, 575, Exact, {});
    h = tt.probe(17, 0);
    require(h.move == promotion && !h.forced, "TT move preservation");
    tt.clear();
    require(tt.probe(15, 2).bound == None && tt.hashfull() == 0, "clear TT");
    // All four entries share a bucket. An update and a replacement must
    // leave the last slot reachable, even after the generation changes.
    constexpr Bits stride = 1 << 14;
    for (int i = 0; i < 4; ++i) tt.save(15+i*stride, 0, 2+i, i, 0, Exact, m);
    tt.save(15+stride, 0, 7, 51, 0, Exact, promotion);
    tt.next();
    tt.save(15+4*stride, 0, 8, 52, 0, Lower, m);
    require(tt.probe(15,0).bound == None && tt.probe(15+stride,0).move == promotion &&
            tt.probe(15+3*stride,0).score == 3 && tt.probe(15+4*stride,0).score == 52, "TT bucket replacement");
    tt.clear();
    require(tt.probe(15+3*stride,0).bound == None, "stale TT entry after clear");
    // Include the ends of tables before and after the allocation crosses
    // two MiB. Non-power-of-two sizes round down to the last full table.
    for (unsigned mb : {2, 7, 4, 1}) {
        tt.save(15, 2, 3, 57, -93, Exact, m);
        tt.resize(mb);
        require(!tt.hashfull() && tt.probe(15, 2).bound == None, "resize retained TT entry");
        tt.save(~Bits{0}, 1, 3, -112, -98, Lower, promotion);
        require(tt.probe(~Bits{0}, 1).move == promotion, "last TT bucket after resize");
    }
    int wins = 0;
    for (int rank = 1; rank < 7; ++rank) for (int f = 0; f < 4; ++f)
        for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b)
            for (Color c : {White, Black}) wins += kpk::distance(rank*8+f, a, b, c) != 0;
    require(wins == 111282, "KPK winning positions: " + std::to_string(wins));
    require(kpk::score(Position::parse("8/4P3/8/8/4K3/8/8/4k3 w - - 99 90")) > 0, "winning promotion");
    require(kpk::score(Position::parse("k7/P7/K7/8/8/8/8/8 w - - 0 1")) == 0, "rook pawn draw");
    require(kpk::score(Position::parse("4K3/8/8/4k3/8/8/4p3/8 b - - 99 90")) > 0, "black promotion");
    for (Type t : {Queen, Rook}) {
        int deepest = 0;
        for (int s = 0; s < 64; ++s) for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b)
            for (Color c : {White, Black}) {
                int d = matebase::distance(t, s, a, b, c);
                if (d < 0) continue;
                deepest = std::max(d, deepest);
                require((d & 1) == (c == White), "mate parity");
                require(d == matebase::distance(t,s^7,a^7,b^7,c), "mate reflection");
            }
        require(deepest == (t == Queen ? 20 : 32), "mate lengths: " + std::to_string(deepest));
    }
    std::cout << "transposition and endgame tests passed\n";
}

void perceptionTests() {
    human::Observation obs;
    std::array<human::Reply, 3> replies = {{{Move(1,5), 300, .5f}, {Move(2,6), -100, .25f}, {Move(5,7), 0, .25f}}};
    human::summarize(obs, replies, 0);
    require(obs.worst == -100 && obs.reply == Move(2,6) && obs.mass == .25f, "worst reply");
    int i = 0;
    for (int k : {1,3,12}) {
        double exact = 100*std::pow(.75, k) + 300*std::pow(.5, k);
        require(std::abs(obs.blindSpot[i++] - exact) < .0001, "expected minimum");
    }
    human::summarize(obs, {}, Mate-1);
    require(obs.worst == Mate-1 && !obs.reply && obs.mass == 1 && obs.blindSpot[0] == 0, "terminal model");
    human::summarize(obs, std::span(replies).first(1), 0);
    require(obs.blindSpot[2] == 0, "forced reply");
    // Compare the O(6n) suffix integrals to explicit subset enumeration.
    std::array<human::Reply,8> tree{};
    for (int n = 1; n <= int(tree.size()); ++n) {
        for (int j = 0; j < n; ++j)
            tree[j] = {Move(1,2+j),j%3 == 1 ? -700 : 57*j,float(1 << j)/((1 << n)-1)};
        human::summarize(obs,std::span(tree).first(n),0);
        for (int k : {3,6}) {
            double norm = 0, total = 0, visible = 0;
            for (int mask = 1; mask < (1 << n); ++mask) {
                if (count(mask) != std::min(k,n)) continue;
                int val = 600;
                double weight = 1;
                for (int j = 0; j < n; ++j) if (mask & (1 << j)) {
                    val = std::min(val,tree[j].score-obs.worst);
                    weight *= tree[j].probability;
                }
                norm += weight;
                total += val*weight;
                if (val <= 55) visible += weight;
            }
            require(std::abs(total/norm-obs.distinct[k/3-1]) < 1e-4, "distinct reply integral");
            require(std::abs(visible/norm-obs.visibility[k/3-1]) < 1e-6, "distinct reply visibility");
        }
    }
    std::cout << "perception tests passed\n";
}

void checkResult(const Game& g, const Result& r) {
    MoveList list, seen;
    g.pos.generate(list);
    require(list.contains(r.best), "illegal best move: " + r.best.uci());
    int prev = Infinity;
    for (const auto& l : r.lines) {
        require(l.score <= prev && !l.pv.empty() && !seen.contains(l.pv.front()), "PV order or duplicate");
        require(!l.lowerBound || (r.lines.size() == 1 && l.pv.size() == 1 && !mateScore(l.score)),
                "a scout cannot prove a mate, continuation or MultiPV ranking");
        prev = l.score;
        seen.add(l.pv.front());
        auto p = g.pos;
        for (Move m : l.pv) {
            require(p.parseUci(m.uci()) == m, "illegal PV " + p.fen() + " " + m.uci());
            p.play(m);
        }
    }
}

void checkMateLine(const Game& game, const Line& line, int plies) {
    require(int(line.pv.size()) == plies, "complete mate line: " + game.pos.fen());
    auto replay = game;
    for (Move m : line.pv) {
        require(replay.outcome().empty(), "mate line passes a game-ending move: " + replay.pos.fen());
        replay.push(m);
    }
    require(replay.outcome() == "checkmate", "mate line must end in checkmate: " + game.pos.fen());
}

void interruptionTests() {
    Engine engine(1);
    std::atomic<bool> stop{false};
    Options opts;
    // Use the fixed linear evaluator so training a network cannot move the
    // node at which the second candidate beats the first one.
    opts.neural = false;
    Game game(Position::parse("8/8/p3k3/P1p1P1pp/4K3/6PP/8/8 b - - 0 36"));
    Limits l;
    auto run = [&](int n) {
        engine.clear();
        l.nodes = n;
        Result last;
        Result r = engine.search(game,l,opts,stop,[&](const Result& info) { last = info; });
        checkResult(game,r);
        require(r.nodes == l.nodes && !r.lines.empty() && r.best == r.lines.front().pv.front(), "interrupted search");
        if (r.lines.front().lowerBound)
            require(last.best == r.best && last.nodes == r.nodes && last.lines.front().lowerBound,
                    "report must reflect interrupted leader");
        return r;
    };
    auto before = run(9), during = run(10), after = run(11);
    require(before.best.uci() == "h5h4" && !before.lines[0].lowerBound, "first candidate");
    require(during.best.uci() == "c5c4" && during.lines[0].lowerBound && during.lines[0].score == 33,
            "lost full-depth scout on interrupt");
    require(after.best == during.best && !after.lines[0].lowerBound && after.lines[0].score > during.lines[0].score,
            "exact evaluation must replace the scout");
    opts.multiPV = 3;
    auto multiple = run(100);
    require(multiple.lines.size() == 3 && !multiple.lines.front().lowerBound, "partial MultiPV");
    l.rootMoves = std::vector{before.best};
    require(run(100).best == before.best, "interrupted searchmoves");
    std::cout << "interrupted searches passed\n";
}

void threeTests() {
    Engine engine(1);
    Options opts;
    Limits l;
    l.nodes = 1;
    std::atomic<bool> stop{false};
    auto run = [&](const Game& game) {
        auto r = engine.search(game,l,opts,stop);
        checkResult(game,r);
        require(!r.nodes && r.tbHits == 1 && r.best == r.lines.front().pv.front(), "missing three-piece result");
        for (const auto& line : r.lines) if (mateScore(line.score))
            checkMateLine(game,line,Mate-std::abs(line.score));
        return r;
    };
    Game queen(Position::parse("8/8/8/8/4K3/8/Q7/7k w - - 0 90"));
    opts.multiPV = 256;
    auto mate = run(queen);
    require(mate.best.uci() == "e4f3" && mate.lines.front().score == Mate-3 && mate.lines.back().score == 0,
            "shortest queen mate and hanging queen");
    l.mate = 2;
    require(run(queen).best == mate.best, "queen mate request");
    l.mate = 0;
    Game repeat = queen;
    for (auto text : {"a2a3","h1g1","a3a2","g1h1","a2a3","h1g1","a3a2"})
        repeat.push(repeat.pos.parseUci(text));
    auto save = run(repeat);
    require(save.best.uci() == "g1h1" && !save.lines[0].score && save.lines[1].score == -Mate+4,
            "claim repetition instead of getting mated");
    Game rook(Position::parse("8/8/8/8/4K3/8/R7/7k w - - 93 90"));
    require(run(rook).lines[0].score == Mate-7, "one-node rook mate at rule 50");
    l.rootMoves = std::vector{rook.pos.parseUci("a2f2")};
    require(!run(rook).lines[0].score, "restricted rook move draws before mate");
    l.rootMoves.reset();
    Game promotion(Position::parse("8/k1P5/2K5/8/8/8/8/8 w - - 99 90"));
#ifndef PARALLAX_FOUR
    l.moveTime = 1;
    require(!kpk::matesReady(), "premature pawn mate construction");
    require(run(promotion).best.uci() == "c7c8r" && !kpk::matesReady(),
            "short clock built the pawn mate table");
    l.moveTime = -1;
#endif
    auto under = run(promotion);
    require(under.best.uci() == "c7c8r" && under.lines[0].score == Mate-3 && !under.lines[1].score,
            "only rook promotion avoids stalemate and wins");
    Game pawn(Position::parse("k7/8/1KP5/8/8/8/8/8 w - - 95 90"));
    auto breakthrough = run(pawn);
    require(breakthrough.best.uci() == "b6c7" && breakthrough.lines[0].score == Mate-21,
            "king must clear the way before advancing");
    pawn.pos.halfmove = 93;
    require(run(pawn).lines[0].score == Mate-19, "more time allows a faster conversion");
    pawn.pos.halfmove = 96;
    require(!run(pawn).lines.front().score, "pawn push falls after draw");
    Game curved(Position::parse("8/8/8/8/8/k7/2PK4/8 w - - 99 1"));
    const int mates[] = {43,43,41,35,33,33};
    l.mate = 30;
    for (int i = 0; i < 6; ++i) {
        curved.pos.halfmove = 99-2*i;
        require(run(curved).lines[0].score == Mate-mates[i], "clock-sensitive pawn mate");
        --curved.pos.halfmove;
        require(run(curved).lines[0].score == Mate-mates[i], "extra defender ply changes no deadline");
    }
    l.mate = 0;
    Game deep(Position::parse("8/8/8/7k/8/7K/1P6/8 b - - 0 1"));
    require(run(deep).lines[0].score == -Mate+56, "longest fresh KPK mate");
    Game flipped(Position::parse("8/6p1/k7/8/K7/8/8/8 w - - 0 1"));
    require(run(flipped).lines[0].score == -Mate+56, "mirrored black pawn mate");
    // Enter KPK after a capture, through quiescence and through full search.
    Game capture(Position::parse("8/8/8/7k/8/6Kr/1P6/8 w - - 0 1"));
    opts.nativeFour = false;
    opts.multiPV = 1;
    l.rootMoves = std::vector{capture.pos.parseUci("g3h3")};
    l.nodes = 0;
    for (int depth : {1,2}) {
        l.depth = depth;
        auto r = engine.search(capture,l,opts,stop);
        checkResult(capture,r);
        require(r.tbHits && r.lines[0].score == Mate-57 && r.lines[0].pv.size() == 57,
                "capture enters a proven pawn mate");
    }
    l.rootMoves.reset();
    l.depth = 0;
    l.nodes = 1;
    opts.limitStrength = true;
    require(engine.search(pawn,l,opts,stop).nodes == 1, "rating mode bypasses solved root");
    std::cout << "three-piece one-node ranking, continuation and rule draws passed\n";
}

void historyTests() {
    auto play = [](const char* fen, std::initializer_list<const char*> moves) {
        Game game(Position::parse(fen));
        for (auto code : moves) {
            Move m = game.pos.parseUci(code);
            require(m && game.outcome().empty(), "invalid history fixture: " + game.pos.fen());
            game.push(m);
        }
        require(game.outcome().empty(), "terminal test root");
        return game;
    };
    Engine engine(1);
    std::atomic<bool> stop{false};
    auto check = [&](const Game& game, const char* code, int score) {
        Limits l;
        l.nodes = 1;
        l.depth = 1;
        Move m = game.pos.parseUci(code);
        l.rootMoves = std::vector{m};
        for (bool interior : {false,true}) {
            // Infinite analysis bypasses the solved root. The first node
            // must prove the child with the same game history and clock.
            l.infinite = interior;
            auto r = engine.search(game,l,{},stop);
            checkResult(game,r);
            require(r.nodes == unsigned(interior) && r.best == m && r.lines.size() == 1 &&
                    r.lines.front().score == score && !r.lines.front().lowerBound,
                    "different mate proof at root or child: " + game.pos.fen());
            if (score) checkMateLine(game,r.lines.front(),Mate-std::abs(score));
            else require(r.lines.front().pv.size() == 1, "draw continuation");
        }
    };
    auto queen = play("8/8/2K5/8/5k2/8/Q7/8 w - - 0 1",
                      {"c6d7","f4g4","d7c6","g4f4","a2d2","f4f3","d2c2","f3e3"});
    check(queen,"c2c5",Mate-15);
    check(play("N7/B7/6K1/8/6k1/8/8/8 b - - 0 1", {"g4h4","a7b8","h4g4","b8a7"}),"g4f4",-Mate+58);
    check(play("8/7k/8/8/8/8/6K1/5r2 w - - 55 1",
               {"g2h3","f1d1","h3g2","d1f1","g2h3","f1c1","h3g4"}),"h7g6",Mate-21);
#ifdef PARALLAX_FOUR
    check(play("8/8/8/7p/7R/8/2K2k2/8 w - - 55 1",
               {"c2d2","f2g2","d2c2","g2f2","h4b4","f2g2"}),"c2d2",Mate-33);
    check(play("6K1/2R5/8/6pk/8/8/8/8 w - - 55 1",
               {"g8h7","h5h4","h7g8","h4h5","g8h7","h5h4","h7g8","h4g3","c7c2","g3g4"}),"g8f7",0);
    check(play("3k4/7p/8/6P1/K7/8/8/8 b - - 0 1", {"d8c8","a4b4","c8d8","b4a4","h7h5"}),
          "g5h6",Mate-21);
    auto deep = play("2Q5/6K1/8/8/4k3/4r3/8/8 w - - 0 1",
                     {"c8c5","e3a3","c5c8","a3e3","c8c5","e3a3","c5c8","a3a5"});
    check(deep,"g7g8",Mate-65);
    check(play("2K5/8/8/7k/8/8/R3q3/8 w - - 0 1",
               {"a2d2","e2b5","c8d8","b5b6","d8d7","b6b5","d7d8","b5e2","d8c8","e2e8"}),"c8c7",-Mate+54);
    // A fresh board would mate in 47. The recorded positions let the rook
    // delay that mate by two plies. Both root and interior must prove it.
    check(play("8/8/8/4Q3/8/8/4K1k1/1r6 w - - 0 1",
               {"e5d6","g2h3","d6e5","h3g2","e5d5","g2g3","d5d1","g3g2","d1h1","g2g3",
                "h1d1","g3g2","d1h1","g2g3","h1g1","g3h3","g1c1","b1b6"}),"c1g5",Mate-49);
    check(play("K7/1P6/5q2/8/8/8/8/5k2 b - - 0 1",
               {"f6d6","a8a7","d6f6","a7a8","f6a6","a8b8","a6b6","b8c8","b6g6","c8b8",
                "g6b6","b8c8","b6g6","c8c7"}),"g6f7",0);
    auto rookDefense = {"e6e5","d8d4","e5e6","d4d8","d2d5","d8g8","e6e7","g8g4","d5d1","c4b3",
                        "d1d6","b3c4","d6d1","c4b3","d1f1","g4g8","f1d1","g8d8","e7e6","b3b2"};
    check(play("3Q4/8/4k3/8/2K5/8/3r4/8 b - - 0 1",rookDefense),"d1d6",-Mate+60);

    auto exhausted = [&](const Game& game, const char* code, int fresh) {
        Move restricted = game.pos.parseUci(code);
        require(bool(restricted),"illegal restricted move");
        endgame::ProofBudget directWork, cap;
        auto directResult = four::root(Game(game.pos),{restricted},1,true,directWork);
        require(directResult && directResult->lines.front().score == fresh,"wrong fresh-board mate");
        require(!four::root(game,{restricted},1,true,cap) && !cap.left && cap.steps == 8192,
                "incomplete repetition proof returned a root score");
        Limits l;
        l.nodes = 1;
        l.rootMoves = std::vector{restricted};
        engine.clear();
        auto fallback = engine.search(game,l,{},stop);
        checkResult(game,fallback);
        require(fallback.nodes == 1 && !fallback.tbHits && fallback.best == restricted &&
                fallback.lines.size() == 1 && !mateScore(fallback.lines[0].score) &&
                fallback.lines[0].score * fresh > 0, "incomplete child proof returned a table result");
    };
    exhausted(play("3Q4/8/4k3/8/2K5/8/3r4/8 b - - 28 1",rookDefense),"d1d6",-Mate+64);
    auto choices = play("8/7R/8/k1K1q3/8/8/8/8 w - - 26 1",
                        {"c5c4","e5g3","h7h4","g3g7","h4h7","g7g3","h7h4","g3g7","h4h7","g7g8",
                         "h7f7","g8b8","f7f1","b8g8","f1f7","g8b8","c4c5","b8e5","c5c4","e5e3","f7f1"});
    exhausted(choices,"e3e7",Mate-65);
    // Prove the winning and losing sides with the smaller interior budget.
    // Both used to require an isolated probe beyond 4,096 steps.
    check(choices,"a5a6",Mate-65);
    check(play("1R1K4/6q1/8/8/7k/8/8/8 w - - 20 1",
               {"d8e8","g7d4","b8d8","d4g7","d8b8","g7d4","b8c8","h4g5","c8c1","g5h4","c1c8","h4g5",
                "c8c1","g5g6","c1e1","d4g1","e1e5","g1g2","e5e1","g2g1","e1e5","g6h6","e8f7","g1c1",
                "e5b5","c1g1","b5e5","g1c1","e5b5","c1g1","b5c5","g1g4","f7e7","g4g8"}),"c5c6",-Mate+62);
    // The top two moves can still be proved when the third is too costly
    // in isolation. Check root ordering as well as both mating lines.
    Limits top;
    top.nodes = 1;
    top.rootMoves = std::vector{choices.pos.parseUci("e3e7"), choices.pos.parseUci("e3g5"),
                                choices.pos.parseUci("a5a6")};
    Options pair;
    pair.multiPV = 2;
    auto result = engine.search(choices,top,pair,stop);
    checkResult(choices,result);
    require(!result.nodes && result.tbHits == 1 && result.lines.size() == 2 &&
            result.best.uci() == "e3g5" && result.lines[0].score == Mate-57 &&
            result.lines[1].pv.front().uci() == "a5a6" && result.lines[1].score == Mate-65,
            "incomplete restricted MultiPV ranking");
    checkMateLine(choices,result.lines[0],57);
    checkMateLine(choices,result.lines[1],65);
    // A drained branching allowance cannot mint a result, even if the
    // caller still reserves enough work for direct table continuations.
    auto probe = [](const Position& p) { return four::applies(p) ? four::score(p,0) : three::score(p,0); };
    auto child = deep.pos.after(deep.pos.parseUci("g7g8"));
    endgame::ProofBudget reserve{MaxPly};
    endgame::MateProof proof(deep.keys,probe,reserve);
    require(!proof.solve(child,probe(child),MaxPly-2,nullptr,0) && proof.searched && !reserve.steps,
            "empty branching allowance was ignored");
    endgame::ProofBudget walk{MaxPly};
    endgame::MateProof direct({},probe,walk);
    Move pv[MaxPly];
    require(direct.solve(child,probe(child),MaxPly-2,pv,0) == -Mate+64 && !direct.searched && walk.steps == 64,
            "empty branching allowance disabled the direct walk");
    int interrupted = 0;
    endgame::ProofBudget early{8192,[](void* ptr) { ++*static_cast<int*>(ptr); return true; },&interrupted};
    require(!four::root(deep,{deep.pos.parseUci("g7g8")},1,true,early) && interrupted == 1 && early.steps == 128,
            "canceled branching proof reported a result");
#endif
    // Cancellation in the middle of a MultiPV walk must discard the
    // partially completed ranking. No earlier lines may escape the call.
    MoveList legal;
    queen.pos.generate(legal);
    std::vector<Move> moves(legal.begin(),legal.end());
    int polls = 0;
    endgame::ProofBudget cancel{8192,[](void* ptr) { ++*static_cast<int*>(ptr); return true; },&polls};
    require(!three::root(queen,moves,256,cancel) && polls == 1 && cancel.steps == 128 && !cancel.left,
            "canceled solver returned a partial set of lines");
    endgame::ProofBudget shortLine{13};
    require(!three::root(queen,{queen.pos.parseUci("c2c5")},1,shortLine) && shortLine.steps == 13 && !shortLine.left,
            "exhausted line recovery reported a score");
    std::cout << "history-aware root and interior mates, cancellation and proof limits passed\n";
}

void pawnEndingTests() {
    Engine engine(1);
    Options options;
    Limits limits;
    limits.depth = 1;
    std::atomic<bool> stop{false};
    auto solve = [&](const Game& game) {
        Result r = engine.search(game, limits, options, stop);
        checkResult(game,r);
        require(r.tbHits == 1 && !r.nodes && !r.lines.empty() && r.best == r.lines[0].pv[0],
                "missing native pawn probe: " + game.pos.fen());
        return r;
    };
    const auto castle = Position::parse("6k1/8/8/8/8/8/2P5/4K2R w K - 0 1");
    require(!pawnbase::ending(castle) && !pawnbase::ready(castle), "castling in pawn base");
    require(!pawnbase::ending(Position::parse("7k/8/5p2/8/3P4/8/8/K7 w - -")), "opposing pawns");
    Game cold(Position::parse("8/8/7k/8/8/2R5/3P4/K7 w - - 0 1"));
    limits.moveTime = 1;
    auto fallback = engine.search(cold,limits,options,stop);
    checkResult(cold,fallback);
    require(!pawnbase::ready(cold.pos), "short clock built a cold pawn table");
#ifdef PARALLAX_FOUR
    require(fallback.tbHits == 1 && !fallback.nodes && fallback.lines.front().score > 0,
            "short clock missed an embedded table");
#else
    require(!fallback.tbHits, "cold pawn slice");
#endif
    Game promote(Position::parse("8/3P4/7k/8/8/2R5/8/K7 w - - 99 1"));
    require(solve(promote).best.promo() == Queen && !pawnbase::ready(promote.pos), "instant promotion");
    limits.moveTime = -1;
    // Test both orientations. In each position the rook and queen stalemate,
    // and the only win before the draw boundary is a minor promotion.
    struct Promotion { const char* fen; const char* best; int plies; };
    for (auto [fen,best,plies] : {
         Promotion{"K7/1P6/k7/8/8/1N6/8/8 w - - 99 1", "b7b8b", 61},
         Promotion{"8/8/1n6/8/8/K7/1p6/k7 b - - 99 1", "b2b1b", 61},
         Promotion{"8/P7/1kBK4/8/8/8/8/8 w - - 99 1", "a7a8n", 23},
         Promotion{"8/P6k/7P/6K1/8/8/8/8 w - - 99 1", "a7a8n", 23},
         Promotion{"8/8/8/8/6k1/7p/p6K/8 b - - 99 1", "a2a1n", 23}}) {
        Game game(Position::parse(fen));
        options.multiPV = 256;
        auto r = solve(game);
        MoveList legal;
        game.pos.generate(legal);
        require(int(r.lines.size()) == legal.n && r.best.uci() == best && r.lines[1].score == 0,
                "only winning promotion: " + game.pos.fen());
#ifdef PARALLAX_FOUR
        require(four::distance(game.pos) == 1, "winning pawn base");
        require(r.lines[0].score == Mate-plies, "exact underpromotion mate");
        checkMateLine(game,r.lines[0],plies);
#else
        (void)plies;
        require(r.lines[0].score > 0 && !mateScore(r.lines[0].score), "lightweight pawn score");
        require(pawnbase::ready(game.pos) && pawnbase::score(game.pos,0) > 0, "cached winning pawn base");
#endif
        auto forced = game.pos.parseUci(std::string(best,4) + "q");
        limits.rootMoves = std::vector{forced};
        auto draw = solve(game);
        require(draw.best == forced && draw.lines[0].score == 0, "restricted stalemate");
        limits.rootMoves.reset();
    }
    options.multiPV = 1;
    Game knightMate(Position::parse("8/1P6/kBK5/8/8/8/8/8 w - - 99 1"));
    auto mate = solve(knightMate);
    require(mate.best.uci() == "b7b8n" && mate.lines[0].score == Mate-1, "underpromotion mate");
    Game fork(Position::parse("8/1P6/k1N5/8/8/8/8/K7 w - - 84 1"));
    require(pawnbase::distance(Knight,49,42,0,40,White) == 17 && solve(fork).lines[0].score == 0,
            "king fork after minor promotion");
    fork.pos.halfmove = 83;
    require(solve(fork).lines[0].score > 0, "17-ply win before draw");
    Game conversion(Position::parse("k7/8/P1K5/8/8/8/2B5/8 w - - 97 1"));
    auto win = solve(conversion);
    require(win.best.uci() == "c6b6" && win.lines[0].score > 0, "force progress with king");
#ifdef PARALLAX_FOUR
    require(win.lines[0].score == Mate-11, "clock-dependent mate in six");
    checkMateLine(conversion,win.lines[0],11);
#endif
    conversion.pos.halfmove = 98;
    require(solve(conversion).lines[0].score == 0, "rule 50 before next zeroing move");
    Game repeat(Position::parse("k7/8/PK6/8/8/8/2B5/8 b - - 90 1"));
    for (auto text : {"a8b8", "b6c6", "b8a8", "c6b6", "a8b8", "b6c6", "b8a8"})
        repeat.push(repeat.pos.parseUci(text));
    require(!repeat.threefold() && solve(repeat).lines.front().score == 0, "only win would repeat");
    Game defense(Position::parse("8/8/8/8/8/8/1P6/kB5K b - - 0 1"));
    auto save = solve(defense);
    require(save.best.uci() == "a1b2" && save.lines.front().score == 0, "capture pawn for draw");
    limits.rootMoves = std::vector{defense.pos.parseUci("a1b1")};
    require(solve(defense).lines[0].score < 0, "taking bishop concedes winning KPK");
    limits.rootMoves.reset();
    Game doubled(Position::parse("8/8/k7/8/8/1P6/1P6/4K3 w - - 95 1"));
    require(solve(doubled).best.uci() == "e1d2", "doubled pawn progress");
    std::cout << "four-piece pawn endings passed\n";
}

#ifdef PARALLAX_FOUR
void fourTests() {
    Engine engine(1);
    Options opts;
    Limits l;
    l.nodes = 1;
    std::atomic<bool> stop{false};
    auto run = [&](const Game& g) {
        auto r = engine.search(g,l,opts,stop);
        checkResult(g,r);
        for (const auto& line : r.lines) if (mateScore(line.score))
            checkMateLine(g,line,Mate-std::abs(line.score));
        return r;
    };
    for (auto [fen,move] : {
        std::pair{std::string("3k4/8/8/6Pp/K7/8/8/8 w - h6 0 2"), "g5h6"},
        std::pair{std::string("8/8/8/k7/6pP/8/8/3K4 b - h3 0 2"), "g4h3"}}) {
        Game ep(Position::parse(fen));
        auto result = run(ep);
        require(four::distance(ep.pos) == 1 && result.best.uci() == move && result.lines[0].score == Mate-21,
                "en passant is the only winning move");
        fen.replace(fen.find(move+2),2,"-");
        ep = Game(Position::parse(fen));
        require(four::distance(ep.pos) == -2, "missing en passant reverses the result");
        require(run(ep).lines[0].score == -Mate+32, "without en passant the defender loses");
    }
    Game push(Position::parse("3k4/7p/8/6P1/K7/8/8/8 b - - 0 1"));
    l.rootMoves = std::vector{push.pos.parseUci("h7h5")};
    require(run(push).lines.front().score == -Mate+22, "double push concedes en passant");
    l.rootMoves.reset();
    Game race(Position::parse("K7/8/1p6/8/P7/8/8/5k2 w - - 0 1"));
    opts.multiPV = 256;
    auto lines = run(race);
    require(lines.lines.size() == 4 && lines.lines[0].score == Mate-27 && lines.lines.back().score == -Mate+28 &&
            lines.lines.back().pv.front().uci() == "a4a5", "pawn race: a push loses");
    opts.multiPV = 1;
    Game queen(Position::parse("7k/8/1Q6/8/4K3/8/8/r7 b - - 82 1"));
    auto save = run(queen);
    require(!save.nodes && save.tbHits == 1 && save.best.uci() == "a1h1" && save.lines[0].score == -Mate+28,
             "maximize distance when losing");
    queen.pos.halfmove = 83;
    require(run(queen).lines[0].score == 0, "defend to the fifty-move boundary");
    queen.pos.halfmove = 0;
    require(run(queen).lines[0].score == -Mate+24, "fresh position has a shorter mate");
    // Kf3+ gives Black four replies. Three lose, and only ...Kh3 saves
    // the draw. Every other drawing move leaves at least two easy saves.
    Game practical(Position::parse("8/8/8/8/R3K2k/8/6r1/8 w - - 0 1"));
    auto chance = run(practical);
    require(chance.lines[0].score == 0 && chance.best.uci() == "e4f3", "prefer a drawing move with one defense");
    practical.push(chance.best);
    opts.multiPV = 4;
    auto replies = run(practical);
    require(replies.lines.size() == 4 && replies.lines[0].score == 0 && replies.lines[1].score < 0,
            "unique defensive reply");
    opts.multiPV = 1;
    Game convert(Position::parse("7k/8/1r6/1Q6/4K3/8/8/r7 w - - 0 1"));
    l.rootMoves = std::vector{convert.pos.parseUci("b5b6")};
    for (int mate : {0,13}) {
        l.mate = mate;
        auto r = run(convert);
        require(r.nodes == 1 && r.tbHits == 1 && r.lines[0].score == Mate-25,
                "probe after capture inside search, including a mate request");
    }
    Game entry(Position::parse("8/8/8/8/3p4/8/8/BNK1k3 w - - 0 1"));
    l.rootMoves = std::vector{entry.pos.parseUci("a1d4")};
    for (int mate : {0,26}) {
        l.mate = mate;
        auto proof = run(entry);
        require(proof.nodes == 1 && proof.tbHits == 1 && proof.lines[0].score == Mate-51,
                 "mate after a capture into a two-minor ending");
    }
    l.mate = 0;
    l.rootMoves.reset();
    opts.nativeFour = false;
    require(!run(race).tbHits, "disable embedded tables");
    opts.nativeFour = true;
    opts.limitStrength = true;
    require(!run(race).tbHits, "four-piece table used in rating mode");
    opts.limitStrength = false;
    Game castle(Position::parse("6k1/8/8/8/8/8/2P5/4K2R w K - 0 1"));
    require(!four::applies(castle.pos) && run(castle).nodes, "castling rights require a search");
    std::cout << "embedded four-piece mate distances, en passant and root restrictions passed\n";
}
#endif

void searchTests() {
    Engine engine(4);
    Options opts;
    Limits l;
    l.depth = 6;
    std::atomic<bool> stop{false};
    for (auto fen : {"7k/6Q1/6K1/8/8/8/8/8 b - - 100 70", "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"}) {
        Game game(Position::parse(fen));
        Result r = engine.search(game, l, opts, stop);
        require(!r.best && !r.lines.empty() && r.lines[0].score == (game.pos.check() ? -Mate : 0), "mate/stalemate");
    }
    Game game;
    for (auto text : {"e2e4", "e7e5", "d1h5", "b8c6", "f1c4", "g8f6"}) game.push(game.pos.parseUci(text));
    for (bool neural : {true, false}) {
        opts.neural = neural;
        Result r = engine.search(game, l, opts, stop);
        checkResult(game, r);
        require(r.best.uci() == "h5f7" && r.lines[0].score == Mate-1, "mate in one");
    }
    opts.neural = true;
    for (bool limited : {false, true}) {
        opts.limitStrength = limited;
        opts.elo = 2800;
        l = {};
        l.nodes = 1;
        Result emergency = engine.search(game, l, opts, stop);
        require(emergency.best.uci() == "h5f7" && emergency.nodes == 1, "immediate mate on interrupt");
        require(emergency.lines.size() == 1 && !emergency.lines[0].lowerBound && emergency.lines[0].pv[0] == emergency.best &&
                emergency.lines[0].score == Mate-1, "emergency mate score");
    }
    l.nodes = 90;
    Result partial = engine.search(Game{}, l, opts, stop);
    require(partial.depth == 1 && !partial.scanned && partial.choices.size() == 20, "partial scan fallback");
    require(std::any_of(partial.choices.begin(), partial.choices.end(), [](const auto& c) { return c.score; }),
            "lost shallow scores on interrupt");
    opts = {};
    for (auto fen : {"8/4P3/8/8/4K3/8/8/4k3 w - - 99 90", "4K3/8/8/4k3/8/8/4p3/8 b - - 99 90"}) {
        l = {};
        l.depth = 6;
        auto win = engine.search(Game(Position::parse(fen)), l, opts, stop);
        require(win.best.promo() == Queen && win.lines[0].score > 0, "promote before draw");
    }
    l = {};
    l.time[0] = 30000;
    auto book = engine.search(Game{}, l, opts, stop);
    require(book.bookDepth > 0 && book.best.uci() == "d2d4" && !book.nodes, "clock book");
    l.depth = 3;
    require(!engine.search(Game{}, l, opts, stop).bookDepth, "depth must bypass book");
    for (auto fen : {"8/8/8/8/4K3/8/R7/7k w - - 93 90", "7K/r7/8/4k3/8/8/8/8 b - - 93 90"}) {
        Game krk(Position::parse(fen));
        auto mate = engine.search(krk, l, opts, stop);
        checkResult(krk, mate);
        require(mate.lines[0].score == Mate-7 && mate.lines[0].pv.size() == 7, "rook mate distance");
        auto after = krk;
        for (auto m : mate.lines[0].pv) after.push(m);
        require(after.outcome() == "checkmate", "mate at the draw boundary");
        krk.pos.halfmove = 94;
        require(engine.search(krk, l, opts, stop).lines[0].score == 0, "draw comes before mate");
    }
    l = {};
    l.depth = 2;
    for (auto [fen,plies] : {std::pair{"8/8/8/8/8/8/8/BNK1k3 w - - 0 1",51},
                             std::pair{"bnk1K3/8/8/8/8/8/8/8 b - - 0 1",51},
                             std::pair{"7k/8/8/8/8/8/8/K1BB4 w - - 0 1",27}}) {
        Game ending(Position::parse(fen));
        auto solved = engine.search(ending,l,opts,stop);
        checkResult(ending,solved);
        require(solved.lines.front().score == Mate-plies && int(solved.lines.front().pv.size()) == plies,
                "two-minor distance: " + ending.pos.fen());
        auto after = ending;
        for (Move m : solved.lines.front().pv) after.push(m);
        require(after.outcome() == "checkmate", "complete two-minor mate");
        ending.pos.halfmove = 101-plies;
        require(engine.search(ending,l,opts,stop).lines.front().score == 0, "two-minor rule 50");
    }
    Game twoKnights(Position::parse("7k/8/8/8/8/8/8/K1NN4 w - - 0 1"));
    require(engine.search(twoKnights,l,opts,stop).lines.front().score == 0, "two-knight draw");
    for (int n : {1, 77, 20000}) {
        l = {};
        l.nodes = n;
        Game g;
        Result r = engine.search(g, l, opts, stop);
        checkResult(g,r);
        require(r.nodes == std::uint64_t(n), "node limit");
    }
    opts.multiPV = 5;
    l = {};
    l.depth = 7;
    Game g;
    Result r = engine.search(g, l, opts, stop);
    checkResult(g,r);
    require(r.lines.size() == 5 && r.depth == 7, "MultiPV");
    Move forced = g.pos.parseUci("g1h3");
    l.rootMoves = std::vector{forced};
    r = engine.search(g, l, opts, stop);
    require(r.best == forced && r.lines.size() == 1, "searchmoves");
    opts.multiPV = 1;
    opts.limitStrength = true;
    l = {};
    l.depth = 2;
    double low = -1;
    for (int rating : {400, 1200, 1800, 2800}) {
        opts.elo = rating;
        r = engine.search(g, l, opts, stop);
        checkResult(g,r);
        require(r.choices.size() == 20, "candidate coverage");
        require(r.lines.size() == 1 && r.lines[0].pv[0] == r.best, "reported line must match sampled move");
        double total = 0;
        for (const auto& c : r.choices) {
            if (c.move == r.best) require(c.score == r.lines[0].score, "mismatched rating score");
            require(c.probability >= 0 && c.probability <= 1 && c.replyMass >= 0 && c.replyMass <= 1, "range");
            require(c.gaps[0] >= c.gaps[1] && c.gaps[1] >= c.gaps[2], "monotonic survival");
            total += c.probability;
        }
        require(std::abs(total - 1) < 1e-5, "normalization");
        if (rating == 400) low = r.choices[0].probability;
        if (rating == 2800) require(std::abs(low-r.choices[0].probability) > .001, "rating effect");
        engine.clear();
        require(engine.search(g, l, opts, stop).best == r.best, "reproducible policy");
    }
    // Both mate and rating searches bypass DTZ. Reusing a shared TT or
    // history from either one changes the next fixed-seed rating search.
    engine.clear();
    l.depth = 5;
    opts.seed = 11;
    auto rated = engine.search(g,l,opts,stop);
    for (auto [limit, infinite] : {std::pair{false,false}, std::pair{true,false}, std::pair{true,true}}) {
        Limits solve;
        solve.infinite = infinite;
        solve.mate = infinite ? 0 : 3;
        solve.nodes = 5600;
        opts.limitStrength = limit;
        auto analysis = engine.search(g,solve,opts,stop);
        require(analysis.choices.empty(), "analysis should bypass rating model");
        opts.limitStrength = true;
        auto again = engine.search(g,l,opts,stop);
        require(again.nodes == rated.nodes && again.best == rated.best && again.lines[0].score == rated.lines[0].score &&
                again.lines[0].pv == rated.lines[0].pv && again.choices.size() == rated.choices.size(),
                "analysis changed rating search");
        for (std::size_t i = 0; i < rated.choices.size(); ++i) {
            auto& a = rated.choices[i];
            auto& b = again.choices[i];
            require(a.move == b.move && a.score == b.score && a.probability == b.probability && a.reply == b.reply,
                    "analysis changed rating probabilities");
        }
    }
    // A different position can load the process-wide KBNK solver even if
    // the transposition table and search histories have since been cleared.
    Game entry(Position::parse("8/8/8/8/3p4/8/8/BNK1k3 w - - 0 1"));
    Move capture = entry.pos.parseUci("a1d4");
    Game minors = entry;
    minors.push(capture);
    Limits solve;
    solve.mate = 3;
    solve.nodes = 5600;
    engine.search(minors,solve,opts,stop);
    require(matebase::ready(minors.pos), "two-minor analysis did not load the table");
    Limits single;
    single.depth = 1;
    single.rootMoves = std::vector{capture};
    auto after = engine.search(entry,single,opts,stop);
    require(after.best == capture && !mateScore(after.lines[0].score), "warm table leaked into rating capture");
    auto direct = engine.search(minors,l,opts,stop);
    require(direct.depth == 2 && mateScore(direct.lines[0].score), "lost rating horizon at a two-minor root");
    opts.limitStrength = false;
    opts.threads = 2;
    l = {};
    l.nodes = 40000;
    r = engine.search(g, l, opts, stop);
    require(r.nodes == l.nodes, "shared node cap");
    checkResult(g,r);
    l = {};
    l.infinite = true;
    std::jthread interrupter([&]() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); stop.store(true); });
    r = engine.search(g, l, opts, stop);
    checkResult(g,r);
    require(r.ms < 5000, "stop");
    std::cout << "search tests passed\n";
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--dump-pawn-mates") {
        kpk::prepareMates();
        std::array<char,101> row{};
        for (int rank = 1; rank < 7; ++rank) for (int f = 0; f < 4; ++f)
            for (Color c : {White, Black}) for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b) {
                for (int left = 0; left <= 100; ++left)
                    row[left] = char(kpk::mateDistance(rank*8+f,a,b,c,left));
                std::cout.write(row.data(),row.size());
            }
        return std::cout ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--dump-mates") {
        for (Type t : {Queen, Rook}) for (int r = 0; r < 4; ++r) for (int f = 0; f <= r; ++f)
            for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b)
                for (Color c : {White, Black}) std::cout.put(char(1+matebase::distance(t,r*8+f,a,b,c)));
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--dump-kpk") {
        for (int rank = 1; rank < 7; ++rank) for (int f = 0; f < 4; ++f)
            for (int a = 0; a < 64; ++a) for (int b = 0; b < 64; ++b)
                for (Color c : {White, Black}) std::cout.put(char(kpk::distance(rank*8+f, a, b, c)));
        return 0;
    }
    networkTests();
    tableTests();
    perceptionTests();
    interruptionTests();
    threeTests();
    historyTests();
    searchTests();
    pawnEndingTests();
#ifdef PARALLAX_FOUR
    fourTests();
#endif
} catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
}
