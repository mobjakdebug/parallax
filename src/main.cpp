#include "board.hpp"
#include "evaluate.hpp"
#include "search.hpp"
#include "syzygy.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace parallax {
namespace {

constexpr auto name = "Parallax 1.0";
using Words = std::vector<std::string>;

std::mutex outputLock;
void emit(const std::string& s) {
    std::lock_guard guard(outputLock);
    std::cout << s << '\n' << std::flush;
}

Words split(const std::string& line) {
    std::istringstream stream(line);
    Words words;
    for (std::string s; stream >> s; ) words.push_back(s);
    return words;
}

std::string join(const Words& words, std::size_t begin, std::size_t end) {
    std::string text;
    for (auto i = begin; i < end; ++i) { if (i != begin) text += ' '; text += words[i]; }
    return text;
}

std::int64_t number(std::string_view s, std::int64_t min, std::int64_t max) {
    std::int64_t v = 0;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (end != s.data() + s.size() || ec != std::errc{} || v < min || v > max)
        throw std::invalid_argument("expected integer in [" + std::to_string(min) + ", " + std::to_string(max) + "]");
    return v;
}

std::string lower(std::string text) {
    for (auto& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool boolean(const std::string& value) {
    if (lower(value) == "true" || value == "1") return true;
    if (lower(value) == "false" || value == "0") return false;
    throw std::invalid_argument("expected true or false");
}

void identify() {
    std::ostringstream s;
    s << "id name " << name << "\nid author Parallax contributors\n"
         "option name Hash type spin default 32 min 1 max 1024\n"
         "option name Threads type spin default 1 min 1 max 64\n"
         "option name MultiPV type spin default 1 min 1 max 256\n"
         "option name Clear Hash type button\n"
#ifdef PARALLAX_SYZYGY
         "option name SyzygyPath type string default <empty>\n"
#endif
         "option name Move Overhead type spin default 10 min 0 max 5000\n"
         "option name Ponder type check default false\n"
         "option name UCI_LimitStrength type check default false\n"
         "option name UCI_Elo type spin default 1500 min 400 max 2800\n"
         "option name Seed type spin default 1 min 0 max 2147483647\n"
         "option name Neural type check default true\n"
         "option name NativeFour type check default true\n"
#ifdef PARALLAX_FIVE
         "option name NativeFive type check default true\n"
#endif
         "option name OwnBook type check default true\n"
         "option name Perspective type check default true\n"
         "option name Explain type check default false\n"
         "uciok";
    emit(s.str());
}

void setOption(const Words& words, Options& opts, Engine& engine) {
    if (words.size() < 3 || words[1] != "name") throw std::invalid_argument("expected setoption name ...");
    std::size_t i = std::find(words.begin()+2, words.end(), "value") - words.begin();
    std::string option = lower(join(words, 2, i)), val = join(words, i+1, words.size());
    if (option == "clear hash") engine.clear();
#ifdef PARALLAX_SYZYGY
    else if (option == "syzygypath") {
        engine.clear();
        emit("info string Syzygy maximum pieces: " + std::to_string(syzygy::init(val)));
    }
#endif
    else if (option == "hash") engine.resize(unsigned(number(val, 1, 1024)));
    else if (option == "threads") opts.threads = number(val, 1, 64);
    else if (option == "multipv") opts.multiPV = number(val, 1, 256);
    else if (option == "move overhead") opts.overhead = number(val, 0, 5000);
    else if (option == "ponder") opts.ponder = boolean(val);
    else if (option == "uci_limitstrength") opts.limitStrength = boolean(val);
    else if (option == "uci_elo") opts.elo = number(val, 400, 2800);
    else if (option == "seed") opts.seed = number(val, 0, 2147483647);
    else if (option == "neural") opts.neural = boolean(val);
    else if (option == "nativefour") opts.nativeFour = boolean(val);
#ifdef PARALLAX_FIVE
    else if (option == "nativefive") opts.nativeFive = boolean(val);
#endif
    else if (option == "ownbook") opts.ownBook = boolean(val);
    else if (option == "perspective") opts.perspective = boolean(val);
    else if (option == "explain") opts.explain = boolean(val);
    else throw std::invalid_argument("unknown option: " + option);
}

Game position(const Words& words) {
    std::size_t i = 1;
    if (i == words.size()) throw std::invalid_argument("expected position startpos or fen");
    Position pos;
    if (words[i] == "startpos") { pos = Position::parse(StartFen); ++i; }
    else if (words[i] == "fen") {
        ++i;
        auto end = std::find(words.begin()+i, words.end(), "moves") - words.begin();
        pos = Position::parse(join(words, i, end));
        i = end;
    } else throw std::invalid_argument("expected position startpos or fen");
    Game game(pos);
    if (i < words.size() && words[i++] != "moves") throw std::invalid_argument("expected moves");
    for (; i < words.size(); ++i) {
        Move m = game.pos.parseUci(words[i]);
        if (!m) throw std::invalid_argument("illegal move: " + words[i]);
        game.push(m);
    }
    return game;
}

Limits parseGo(const Words& words, const Position& pos, std::atomic<bool>& pondering) {
    Limits l;
    for (std::size_t i = 1; i < words.size(); ++i) {
        const auto& token = words[i];
        if (token == "infinite") { l.infinite = true; continue; }
        if (token == "ponder") { l.pondering = &pondering; continue; }
        if (token == "searchmoves") {
            l.rootMoves.emplace();
            while (i+1 < words.size()) {
                const auto& next = words[i+1];
                if (next.size() < 4 || square(std::string_view(next).substr(0,2)) == NoSquare) break;
                Move m = pos.parseUci(next);
                if (!m) throw std::invalid_argument("illegal searchmove: " + next);
                l.rootMoves->push_back(m);
                ++i;
            }
            continue;
        }
        if (++i == words.size()) throw std::invalid_argument("missing go value: " + token);
        const auto& val = words[i];
        if (token == "depth") l.depth = number(val, 1, MaxPly-3);
        else if (token == "nodes") l.nodes = number(val, 1, 1000000000000000LL);
        else if (token == "mate") l.mate = number(val, 1, (MaxPly-3)/2);
        else if (token == "movetime") l.moveTime = number(val, 0, 1000000000000LL);
        else if (token == "movestogo") l.movesToGo = number(val, 0, 100000);
        else if (token == "wtime" || token == "btime")
            l.time[token[0]=='b'] = std::max<std::int64_t>(0, number(val, -1000000000, 1000000000000LL));
        else if (token == "winc" || token == "binc") l.inc[token[0]=='b'] = number(val, 0, 1000000000);
        else throw std::invalid_argument("unknown go option: " + token);
    }
    return l;
}

void info(const Result& r) {
    for (std::size_t i = 0; i < r.lines.size(); ++i) {
        const Line& l = r.lines[i];
        std::ostringstream s;
        s << "info depth " << r.depth << " seldepth " << r.selective << " multipv " << i+1 << " score ";
        if (mateScore(l.score)) s << "mate " << mateDistance(l.score);
        else s << "cp " << l.score;
        if (l.lowerBound) s << " lowerbound";
        s << " nodes " << r.nodes << " nps " << r.nps() << " hashfull " << r.hashfull
          << " tbhits " << r.tbHits << " time " << r.ms;
        if (!l.pv.empty()) s << " pv";
        for (auto m : l.pv) s << ' ' << m.uci();
        emit(s.str());
    }
}

void explain(const Result& r) {
    for (const auto& c : r.choices) {
        std::ostringstream s;
        s << std::fixed << std::setprecision(6) << "info string choice " << c.move.uci()
          << " probability " << c.probability << " prior " << c.prior << " score " << c.score
          << " reply " << c.reply.uci() << " mass " << c.replyMass << " hidden " << c.hiddenCost
          << " scanned " << int(r.scanned)
          << " distinct3 " << c.distinct[0] << " distinct6 " << c.distinct[1]
          << " visible3 " << c.visibility[0] << " visible6 " << c.visibility[1];
        emit(s.str());
    }
}

void divide(const Position& p, int depth) {
    std::uint64_t total = 0;
    auto start = std::chrono::steady_clock::now();
    if (!depth) total = 1;
    else {
        MoveList list;
        p.generate(list);
        for (Move m : list) {
            std::uint64_t n = perft(p.after(m), depth-1);
            emit(m.uci() + ": " + std::to_string(n));
            total += n;
        }
    }
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
    emit("Time (ms): " + std::to_string(elapsed));
    emit("Nodes searched: " + std::to_string(total));
}

// FEN, SAN, UCI and outcome contain a restricted ASCII alphabet, with no
// quotes or escapes. User input is parsed into legal positions first.
void state(const Game& game, const Result* result = nullptr) {
    const auto& p = game.pos;
    std::ostringstream s;
    s << "{\"fen\":\"" << p.fen() << "\",\"outcome\":\"" << game.outcome()
      << "\",\"check\":" << (p.check() ? "true" : "false") << ",\"moves\":{";
    MoveList moves;
    p.generate(moves);
    for (int i = 0; i < moves.n; ++i) {
        if (i) s << ',';
        s << '"' << moves[i].uci() << "\":\"" << p.san(moves[i]) << '"';
    }
    s << '}';
    if (result) {
        const auto& r = *result;
        s << ",\"search\":{\"best\":\"" << r.best.uci() << "\",\"depth\":" << r.depth
          << ",\"scanned\":" << (r.scanned ? "true" : "false")
          << ",\"tablebase\":" << (r.tbHits && !r.nodes ? "true" : "false")
          << ",\"time\":" << r.ms << ",\"nodes\":" << r.nodes << ",\"nps\":" << r.nps() << ",\"lines\":[";
        for (std::size_t i = 0; i < r.lines.size(); ++i) {
            if (i) s << ',';
            const auto& l = r.lines[i];
            s << "{\"move\":\"" << (l.pv.empty() ? "0000" : l.pv.front().uci()) << "\",\"score\":" << l.score
              << ",\"lowerBound\":" << (l.lowerBound ? "true" : "false") << ",\"san\":\"";
            Position q = p;
            for (auto m : l.pv) { s << q.san(m) << ' '; q.play(m); }
            s << "\",\"pv\":[";
            for (std::size_t j = 0; j < l.pv.size(); ++j) {
                if (j) s << ',';
                s << '"' << l.pv[j].uci() << '"';
            }
            s << "],\"positions\":[";
            q = p;
            for (std::size_t j = 0; j < l.pv.size(); ++j) {
                if (j) s << ',';
                q.play(l.pv[j]);
                s << '"' << q.fen() << '"';
            }
            s << "]}";
        }
        s << "],\"choices\":[";
        for (std::size_t i = 0; i < r.choices.size(); ++i) {
            if (i) s << ',';
            const auto& c = r.choices[i];
            s << "{\"move\":\"" << c.move.uci() << "\",\"probability\":" << c.probability
              << ",\"score\":" << c.score << ",\"reply\":\"" << (c.reply ? p.after(c.move).san(c.reply) : "")
              << "\",\"mass\":" << c.replyMass << ",\"hidden\":" << c.hiddenCost << ",\"gaps\":["
              << c.gaps[0] << ',' << c.gaps[1] << ',' << c.gaps[2] << "],\"distinct\":["
              << c.distinct[0] << ',' << c.distinct[1] << "],\"visibility\":["
              << c.visibility[0] << ',' << c.visibility[1] << "]}";
        }
        s << "]}";
    }
    s << '}';
    emit(s.str());
}

// Normalize a mainline from an external game without accepting a second
// protocol command in its place. All output comes from validated moves.
void replay(const Game& start, const Words& words) {
    if (words.size() > 2049) throw std::invalid_argument("game exceeds 2048 plies");
    Position p = start.pos;
    std::ostringstream s;
    s << "{\"fen\":\"" << p.fen() << "\",\"history\":[";
    for (std::size_t i = 1; i < words.size(); ++i) {
        Move m = p.parseUci(words[i]);
        if (!m) m = p.parseSan(words[i]);
        if (!m) throw std::invalid_argument("illegal or ambiguous move at ply " + std::to_string(i));
        if (i > 1) s << ',';
        s << "[\"" << m.uci() << "\",\"" << p.san(m) << "\",\"";
        if (auto captured = p.victim(m)) s << letters[piece(~p.turn,captured)];
        s << "\"]";
        p.play(m);
    }
    s << "]}";
    emit(s.str());
}

void bench(int depth) {
    static const char* suite[] = {
        StartFen,
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
        "r1bq1rk1/pp2ppbp/2np1np1/2p5/2P1P3/2NP1NP1/PP3PBP/R1BQ1RK1 w - - 0 9",
        "2r3k1/5p1p/4p1p1/3pP3/1p1P4/3R1P2/1P4PP/6K1 b - - 0 29",
        "2r2rk1/1bqnbppp/p2ppn2/1p6/3NPP2/2N1B3/PPPQB1PP/2KR3R w - - 5 13",
        "8/p4pk1/4p1p1/1P5p/3PP3/P5K1/5PP1/8 w - - 1 32",
    };
    Engine engine;
    Options opts;
    Limits limits;
    limits.depth = depth;
    std::atomic<bool> stop{false};
    std::uint64_t nodes = 0;
    auto start = std::chrono::steady_clock::now();
    for (auto fen : suite) {
        Game g(Position::parse(fen));
        Result r = engine.search(g, limits, opts, stop);
        nodes += r.nodes;
        emit(r.best.uci() + " depth " + std::to_string(r.depth) + " nodes " + std::to_string(r.nodes));
    }
    auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    emit("total " + std::to_string(nodes) + " nodes in " + std::to_string(seconds) + " s, "
         + std::to_string(std::uint64_t(nodes / seconds)) + " nps");
}

class Protocol {
    Options opts;
    // Position queries and PGN imports never have to allocate a hash table.
    std::unique_ptr<Engine> instance;
    Engine& engine() {
        if (!instance) instance = std::make_unique<Engine>();
        return *instance;
    }
    Game game;
    std::atomic<bool> stop{false};
    std::atomic<bool> pondering{false};
    std::thread worker;
    bool endless = false;

    void ponderHit() {
        pondering.store(false);
        pondering.notify_all();
    }

    void finish(bool signal = true) {
        if (!worker.joinable()) return;
        if (signal) { stop.store(true); stop.notify_all(); ponderHit(); }
        worker.join();
    }
    void launch(Limits limits) {
        stop.store(false);
        pondering.store(limits.pondering != nullptr);
        endless = limits.infinite || limits.pondering || (!limits.depth && !limits.mate && !limits.nodes &&
                  limits.moveTime == -1 && limits.time[game.pos.turn] == -1);
        worker = std::thread([this, limits] {
            try {
                std::optional<std::uint64_t> reported;
                auto result = engine().search(game, limits, opts, stop, [&](const Result& r) {
                    reported = r.nodes;
                    info(r);
                });
                if (result.bookDepth) emit("info string opening book: MyChessLab (mychesslab.uk) CC BY 4.0, source depth "
                                            + std::to_string(result.bookDepth));
                // A clock or node cap can interrupt the next iteration. Keep
                // the last sound line but publish all the work spent on it.
                if (reported != result.nodes && !result.lines.empty()) info(result);
                if (opts.explain) explain(result);
                if (limits.pondering) pondering.wait(true);
                if (limits.infinite && !stop.load()) stop.wait(false);
                std::string text = "bestmove " + result.best.uci();
                if (opts.ponder) for (const auto& line : result.lines) {
                    if (line.pv.size() > 1 && line.pv.front() == result.best) {
                        text += " ponder " + line.pv[1].uci();
                        break;
                    }
                }
                emit(text);
            } catch (const std::exception& e) {
                emit(std::string("info string search failed: ") + e.what());
                emit("bestmove 0000");
            }
        });
    }
public:
    ~Protocol() {
        finish();
#ifdef PARALLAX_SYZYGY
        syzygy::close();
#endif
    }
    int loop() {
        std::string line;
        while (std::getline(std::cin, line)) {
            const auto words = split(line);
            if (words.empty()) continue;
            const auto& cmd = words.front();
            try {
                if (cmd == "quit") { finish(); return 0; }
                if (cmd == "isready") { emit("readyok"); continue; }
                if (cmd == "uci") { identify(); continue; }
                if (cmd == "stop") { finish(); continue; }
                if (cmd == "ponderhit") { ponderHit(); continue; }
                if (cmd == "state") { state(game); continue; }
                if (cmd == "replay") { replay(game,words); continue; }
                if ((cmd == "inspect" || cmd == "stream") && words.size() == 2) {
                    finish();
                    Limits limits;
                    limits.moveTime = number(words[1], 1, 60000);
                    if (game.outcome().empty()) {
                        stop.store(false);
                        Report updates;
                        std::uint64_t last = 0;
                        if (cmd == "stream") updates = [&](const Result& r) {
                            if (r.depth != 1 && r.ms < last + 50) return;
                            state(game,&r);
                            last = r.ms;
                        };
                        auto result = engine().search(game, limits, opts, stop,updates);
                        state(game, &result);
                    } else state(game);
                    continue;
                }
                if (cmd == "d") { emit("Fen: " + game.pos.fen()); continue; }
                if (cmd == "eval") {
                    int neural;
#ifndef PARALLAX_NO_PLAYNET
                    if (!opts.limitStrength) {
                        playnet::Accumulator acc;
                        acc.init(game.pos);
                        neural = evaluate(game.pos,acc);
                    } else
#endif
                    {
                        net::Accumulator acc;
                        acc.init(game.pos);
                        neural = evaluate(game.pos,&acc);
                    }
                    emit("info string eval neural " + std::to_string(neural) +
                         " linear " + std::to_string(evaluate(game.pos)) + " cp side-to-move");
                    continue;
                }
                if (cmd == "position" || cmd == "go" || cmd == "setoption" || cmd == "ucinewgame" || cmd == "perft")
                    finish();
                if (cmd == "position") game = position(words);
                else if (cmd == "setoption") setOption(words, opts, engine());
                else if (cmd == "ucinewgame") { if (instance) instance->clear(); game = Game{}; }
                else if (cmd == "go" && words.size() == 3 && words[1] == "perft") divide(game.pos, number(words[2], 0, 10));
                else if (cmd == "perft" && words.size() == 2) divide(game.pos, number(words[1], 0, 10));
                else if (cmd == "go") launch(parseGo(words, game.pos, pondering));
            } catch (const std::exception& e) {
                emit(std::string("info string error: ") + e.what());
                if (cmd == "go") emit("bestmove 0000");
            }
        }
        finish(endless);
        return 0;
    }
};

int cli(int argc, char** argv) {
    if (argc == 1) return Protocol{}.loop();
    std::string_view command = argv[1];
    if (command == "bench" && argc <= 3) { bench(argc == 3 ? number(argv[2],1,MaxPly-3) : 11); return 0; }
    if ((command == "perft" || command == "analyze" || command == "play") && argc >= 3) {
        int begin = command == "play" ? 4 : 3;
        if (argc < begin) throw std::invalid_argument("play requires a rating and milliseconds");
        Words words(argv, argv+argc);
        Game g(argc == begin ? Position::parse(StartFen) : Position::parse(join(words, begin, argc)));
        if (command == "perft") { divide(g.pos, number(argv[2], 0, 10)); return 0; }
        Options opts;
        Limits limits;
        if (command == "play") {
            opts.limitStrength = true;
            opts.elo = number(argv[2], 400, 2800);
            limits.moveTime = number(argv[3], 1, 1000000000);
        } else limits.moveTime = number(argv[2], 1, 1000000000);
        std::atomic<bool> stop{false};
        std::optional<std::uint64_t> reported;
        Result r = Engine{}.search(g, limits, opts, stop, [&](const Result& current) {
            reported = current.nodes;
            info(current);
        });
        if (reported != r.nodes && !r.lines.empty()) info(r);
        if (opts.limitStrength) explain(r);
        emit("bestmove " + r.best.uci());
        return 0;
    }
    emit(std::string(name) + "\nUsage:\n"
         "  parallax                         UCI mode\n"
         "  parallax analyze MS [FEN]        full strength\n"
         "  parallax play RATING MS [FEN]    human move model (400-2800)\n"
         "  parallax perft DEPTH [FEN]       legal move counts\n"
         "  parallax bench [DEPTH]           native search benchmark");
    return command == "--help" || command == "-h" ? 0 : 1;
}

} // namespace
} // namespace parallax

int main(int argc, char** argv) try {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    return parallax::cli(argc, argv);
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
