// Sample positions along deep principal variations. The evaluation belongs
// to the first move, so never attach a secondary line's score to the root.
#include "sample.hpp"
#include "network.hpp"
#include "checkpoint.hpp"

#include <charconv>
#include <sstream>
#include <unordered_set>

using namespace parallax;
using namespace parallax::training;

namespace {
// A direct-mapped duplicate filter: collisions replace, never reject another
// position. The experiment's puzzle exclusions use an exact set separately.
std::vector<Bits> seen;
std::unordered_set<Bits> exclude;
std::mt19937 rng(892);
std::vector<PackedRow> samples;
std::uint64_t positions = 0;
std::size_t capacity;
std::ostream* stream = nullptr;

void offer(const Position& p, int cp, int depth, int origin) {
    if (exclude.contains(p.key)) return;
    auto& slot = seen[p.key & (seen.size()-1)];
    if (p.key == slot) return;
    slot = p.key;
    ++positions;
    if (stream) {
        PackedRow sample(p,cp,-2,depth,origin);
        stream->write(reinterpret_cast<const char*>(&sample),sizeof(sample));
    } else if (samples.size() < capacity) samples.emplace_back(p,cp,-2,depth,origin);
    else if (auto i = rng() % positions; i < capacity) samples[i] = PackedRow(p,cp,-2,depth,origin);
}

bool extract(Position pos, std::string_view line, int variation) {
    int cp = 0;
    bool mate = line.starts_with('#');
    if (mate) line.remove_prefix(1);
    auto end = line.find(' ');
    if (end == line.npos) return false;
    auto [ptr, ec] = std::from_chars(line.data(), line.data()+end, cp);
    if (ec != std::errc{} || cp < -2000 || cp > 2000) return false;
    int depth = 0;
    if (ptr != line.data()+end) {
        if (*ptr != ':') return false;
        auto d = std::from_chars(ptr+1,line.data()+end,depth);
        if (d.ec != std::errc{} || d.ptr != line.data()+end || depth < 0 || depth > 255) return false;
    }
    line.remove_prefix(end+1);
    int last = -4, taken = 0;
    for (int ply = 0; ply < 10 && !line.empty(); ++ply) {
        auto i = line.find(' ');
        auto text = line.substr(0,i);
        line = i == line.npos ? std::string_view() : line.substr(i+1);
        auto move = pos.parseUci(text);
        // Some Lichess exports use king-to-rook castling coordinates.
        if (!move && text.size() == 4 && text[0] == 'e' && text[1] == text[3] &&
            (text[2] == 'a' || text[2] == 'h') && text[1] == (pos.turn == White ? '1' : '8')) {
            std::string castle(text);
            castle[2] = text[2] == 'a' ? 'c' : 'g';
            move = pos.parseUci(castle);
            if (move.flag() != Move::Castle) return false;
        }
        if (!move) return false;
        if ((!variation || ply) && ply >= last+3 && !pos.tactical(move) && quiet(pos)) {
            offer(pos, cp, depth, (mate ? 128 : 0) + 16*variation + ply);
            last = ply;
            if (++taken == 3) break;
        }
        pos.play(move);
    }
    return true;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 4) { std::cerr << "usage: analysis OUT.compact COUNT|all EXCLUDE.tsv ...\n"; return 1; }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    const bool compact = std::string_view(argv[1]).ends_with(".compact");
    const bool all = std::string_view(argv[2]) == "all";
    if (!compact && (all || !std::string_view(argv[1]).ends_with(".rows")))
        throw std::runtime_error("expected .compact output (.rows also supported for sampled datasets)");
    AtomicOutput out(argv[1]);
    if (all) stream = &out;
    capacity = all ? 1 << 24 : std::stoull(argv[2]);
    if (!capacity) return 1;
    seen.resize(std::bit_ceil(std::min<std::size_t>(1 << 25, 2*capacity)));
    if (!all) samples.reserve(capacity);
    std::string row;
    for (int i = 3; i < argc; ++i) {
        std::ifstream suite(argv[i]);
        if (!std::getline(suite,row)) throw std::runtime_error("missing puzzle suite");
        while (std::getline(suite,row)) {
            auto begin = row.find('\t', row.find('\t')+1)+1;
            exclude.insert(Position::parse(row.substr(begin, row.find('\t',begin)-begin)).key);
        }
    }
    std::uint64_t rejected = 0, lines = 0;
    while (std::getline(std::cin,row)) {
        std::string_view text(row);
        auto first = text.find('\t');
        Position p;
        try { p = Position::parse(text.substr(0,first)); }
        catch (const std::invalid_argument&) { ++rejected; continue; }
        if (exclude.contains(p.key)) continue;
        int variation = 0;
        while (first != text.npos && variation < 8) {
            text.remove_prefix(first+1);
            first = text.find('\t');
            ++lines;
            if (!extract(p, text.substr(0,first), variation++)) ++rejected;
        }
    }
    if (!std::cin.eof() || !positions) throw std::runtime_error("missing analysis data");
    if (compact && !all) {
        out.write(reinterpret_cast<const char*>(samples.data()), samples.size()*sizeof(PackedRow));
    } else if (!compact) {
        for (const auto& sample : samples) {
            auto expanded = sample.expand();
            out.write(reinterpret_cast<const char*>(&expanded),sizeof(expanded));
        }
    }
    out.publish();
    std::cerr << lines << " lines (" << rejected << " invalid/truncated), " << (all ? positions : samples.size())
              << " quiet rows sampled from " << positions << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
}
