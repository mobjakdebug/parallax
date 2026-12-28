#pragma once

#include "board.hpp"

#include <fstream>
#include <stdexcept>

namespace parallax::training {

// Private interchange between the training programs. These files hold
// ratings, clock readings, moves and optional post-move analysis only.
constexpr std::int16_t Unscored = 32767;
struct Ply {
    Move move{};
    std::int16_t cp = Unscored; // from White's point of view
    std::uint16_t seconds = 65535;
};
static_assert(sizeof(Ply) == 6);

struct Record {
    std::uint16_t elo[2]{};
    std::uint16_t duration = 0;
    std::uint16_t length = 0;
    std::int16_t result = 0;
    std::uint16_t annotated = 0;
};
static_assert(sizeof(Record) == 12);

template<class Function>
void readGames(const std::string& path, Function f) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open " + path);
    Record g;
    std::vector<Ply> plies;
    const auto start = Position::parse(StartFen);
    while (file.read(reinterpret_cast<char*>(&g), sizeof(g))) {
        if (!g.length || g.length > 2048 || g.result < -1 || g.result > 1 || g.annotated > g.length)
            throw std::runtime_error("invalid game header in " + path);
        plies.resize(g.length);
        if (!file.read(reinterpret_cast<char*>(plies.data()), sizeof(Ply) * g.length))
            throw std::runtime_error("truncated game");
        auto position = start;
        for (const Ply& ply : plies) {
            if (!position.legal(ply.move)) throw std::runtime_error("invalid packed move in " + path);
            position.play(ply.move);
        }
        f(g, plies);
    }
    if (!file.eof() || file.gcount()) throw std::runtime_error("corrupt corpus");
}

} // namespace parallax::training
