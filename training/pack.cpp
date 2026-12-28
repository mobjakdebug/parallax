// Extract Lichess standard export games, one mainline per line. This is
// deliberately not a general PGN parser. In particular we reject variations.
#include "corpus.hpp"
#include "checkpoint.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>

using namespace parallax;
using namespace parallax::training;

namespace {

int number(std::string_view str) {
    int n = 0;
    auto [end, ec] = std::from_chars(str.data(), str.data() + str.size(), n);
    return end == str.data() || ec != std::errc{} ? 0 : n;
}

bool mainline(std::string_view line, Record& game, std::vector<Ply>& moves) {
    static const Position start = Position::parse(StartFen);
    Position p = start;
    moves.clear();
    while (!line.empty()) {
        if (line[0] == ' ') { line.remove_prefix(1); continue; }
        if (line[0] == '{') {
            auto end = line.find('}');
            if (end == line.npos || moves.empty()) return false;
            auto comment = line.substr(1, end - 1);
            line.remove_prefix(end + 1);
            auto ev = comment.find("[%eval "), clk = comment.find("[%clk ");
            if (ev != line.npos) {
                if (ev + 9 > comment.size() || game.annotated >= moves.size()) return false;
                const char* s = comment.data() + ev + 7;
                if (*s == '#') moves.back().cp = s[1] == '-' ? -12000 : 12000;
                else {
                    double cp;
                    if (std::from_chars(s, comment.data() + comment.size(), cp).ec != std::errc{} || !std::isfinite(cp))
                        return false;
                    moves.back().cp = std::lround(std::clamp(cp * 100, -10000., 10000.));
                }
                ++game.annotated;
            }
            if (clk != line.npos) {
                auto time = comment.substr(clk + 6);
                auto i = time.find(':'), j = time.rfind(':');
                if (i < j) moves.back().seconds = std::clamp(3600LL * number(time) +
                    60LL * number(time.substr(i + 1)) + number(time.substr(j + 1)), 0LL, 65534LL);
            }
            continue;
        }
        auto end = line.find(' ');
        auto token = line.substr(0, end);
        if (end == line.npos) line = {};
        else line.remove_prefix(end + 1);
        if (token == "1-0" || token == "0-1" || token == "1/2-1/2") {
            game.result = token == "1-0" ? 1 : token == "0-1" ? -1 : 0;
            game.length = moves.size();
            return true;
        }
        if (token.back() == '.') continue;
        Move m = p.parseSan(token);
        if (!m || moves.size() > 1024) return false;
        p.play(m);
        moves.push_back(Ply{m});
    }
    return false;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) { std::cerr << "usage: pack OUTPUT.games < EXPORT.pgn\n"; return 1; }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    AtomicOutput out(argv[1]);
    Record game;
    std::vector<Ply> moves;
    bool skip = false;
    std::string raw;
    unsigned games = 0, annotated = 0, rejected = 0;
    std::uint64_t plies = 0, scores = 0;
    while (std::getline(std::cin, raw)) {
        std::string_view line(raw);
        if (line.empty()) continue;
        if (line[0] == '[') {
            auto i = line.find('"'), j = line.rfind('"');
            if (i >= j) continue;
            auto data = line.substr(i + 1, j - i - 1);
            if (line.starts_with("[Event ")) { game = {}; skip = false; }
            else if (line.starts_with("[WhiteElo ")) game.elo[0] = number(data);
            else if (line.starts_with("[BlackElo ")) game.elo[1] = number(data);
            else if (line.starts_with("[Variant ") || line.starts_with("[FEN ") || data == "BOT") skip = true;
            else if (line.starts_with("[TimeControl ")) {
                auto plus = data.find('+');
                if (plus != line.npos) game.duration = std::clamp(number(data) + 40LL * number(data.substr(plus + 1)), 0LL, 65535LL);
            }
            continue;
        }
        if (skip || !line.starts_with("1. ") || !game.elo[0] || !game.elo[1]) continue;
        // Keep analyzed games for evaluation training even at bullet speeds.
        if (game.duration < 180 && line.find("[%eval ") == line.npos) continue;
        if (!mainline(line, game, moves)) { ++rejected; continue; }
        if (game.length < 8) continue;
        out.write(reinterpret_cast<const char*>(&game), sizeof(game));
        out.write(reinterpret_cast<const char*>(moves.data()), sizeof(Ply) * moves.size());
        ++games;
        annotated += game.annotated > 0;
        plies += game.length;
        scores += game.annotated;
    }
    if (!std::cin.eof() || !games) throw std::runtime_error("incomplete or empty game corpus");
    out.publish();
    std::cerr << argv[1] << ": games=" << games << " plies=" << plies << " analyzed=" << annotated
              << " scores=" << scores << " rejected_mainlines=" << rejected << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
