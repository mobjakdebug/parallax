// Persistent single-threaded worker for match and puzzle measurements. Link the
// unmodified production search objects against a process CPU clock.
#include "search.hpp"

#include <chrono>
#include <ctime>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace parallax;
using Clock = std::chrono::steady_clock;
static std::uint64_t polls = 0;

extern "C" Clock::time_point __wrap__ZNSt6chrono3_V212steady_clock3nowEv() noexcept {
    timespec t{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&t)) std::terminate();
    ++polls;
    return Clock::time_point(std::chrono::seconds(t.tv_sec) + std::chrono::nanoseconds(t.tv_nsec));
}

int main(int argc, char** argv) try {
    static_assert(CLOCKS_PER_SEC == 1000000);
    if (argc != 3 || std::stoi(argv[2]) <= 0) throw std::invalid_argument("expected ms N or nodes N");
    Limits limits;
    if (std::string_view(argv[1]) == "nodes") limits.nodes = std::stoi(argv[2]);
    else if (std::string_view(argv[1]) == "ms") limits.moveTime = std::stoi(argv[2]);
    else throw std::invalid_argument("unknown search limit");
    Engine engine(16);
    Options opts;
    opts.ownBook = false;
    opts.overhead = 0;
    opts.threads = 1;
    std::atomic<bool> stop{false};
    Game game;
    for (std::string line; std::getline(std::cin,line);) {
        if (line.starts_with("fen ")) {
            engine.clear();
            game = Game(Position::parse(std::string_view(line).substr(4)));
            continue;
        }
        if (line.starts_with("* ")) {
            engine.clear();
            game = Game{};
            std::istringstream opening(line.substr(2));
            for (std::string token; opening >> token;) {
                auto m = game.pos.parseUci(token);
                if (!m) throw std::runtime_error("illegal opening: " + token);
                game.push(m);
            }
            continue;
        }
        if (line != "-") {
            auto m = game.pos.parseUci(line);
            if (!m) throw std::runtime_error("illegal reply: " + line);
            game.push(m);
        }
        auto end = game.outcome();
        if (!end.empty() || game.keys.size() > 300) {
            std::cout << "end " << (end.empty() ? "ply limit" : end) << std::endl;
            continue;
        }
        polls = 0;
        const auto start = std::clock();
        auto result = engine.search(game,limits,opts,stop);
        const auto cpu = std::clock() - start;
        if (!result.best || !game.pos.legal(result.best) || result.lines.empty() || result.lines[0].pv.empty() ||
            result.lines[0].pv[0] != result.best || (limits.nodes && result.nodes > limits.nodes))
            throw std::runtime_error("inconsistent search result");
        if (polls < 2 || cpu < 0 || result.ms * 1000 > std::uint64_t(cpu) + 1)
            throw std::runtime_error("process clock mismatch");
        std::cout << result.best.uci() << ' ' << cpu << ' ' << result.nodes << ' ' << result.depth << std::endl;
        game.push(result.best);
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
