// Count five-piece material families in the packed standard-game archives.
#include "../../training/corpus.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <utility>

using namespace parallax;
using namespace parallax::training;

namespace {

struct Totals {
    std::uint64_t games = 0, positions = 0;

    void add(bool first) {
        games += first;
        ++positions;
    }
};

// Canonicalize colors by material only. The leading king is implicit.
std::string material(const Position& p) {
    std::string sides[2];
    for (Color side : {White, Black})
        for (Type t : {Queen, Rook, Bishop, Knight, Pawn})
            sides[side].append(count(p.pieces(side,t)),letters[t]);
    if (sides[Black].size() > sides[White].size() ||
        (sides[Black].size() == sides[White].size() && sides[Black] > sides[White]))
        std::swap(sides[White],sides[Black]);
    return "K"+sides[White]+"vK"+sides[Black];
}

enum Scope { Five, Eligible, Bridge, PawnFamily, PromotedFamily, ContinuedPromotion, Scopes };
constexpr const char* names[] = {"five", "eligible", "bridge", "KRPKR", "promotion_families", "KRPKR_promotion"};

void scan(const std::string& path) {
    const auto start = Position::parse(StartFen);
    Totals all;
    std::array<Totals,Scopes> totals{};
    std::map<std::string,Totals> families;
    readGames(path,[&](Record, const std::vector<Ply>& plies) {
        auto p = start;
        std::array<bool,Scopes> seen{};
        std::vector<std::string> materials;
        bool promotion = false;
        for (const auto& ply : plies) {
            // Count positions at which a move was recorded. A terminal
            // position reached by the final ply requires no probe.
            ++all.positions;
            if (p.population == 5) {
                auto add = [&](Scope key) { totals[key].add(!std::exchange(seen[key],true)); };
                add(Five);
                if (!p.rights) {
                    add(Eligible);
                    auto group = material(p);
                    auto& entry = families[group];
                    bool first = std::find(materials.begin(),materials.end(),group) == materials.end();
                    entry.add(first);
                    if (first) materials.push_back(group);
                    if (p.pieces(White,Rook) && p.pieces(Black,Rook)) {
                        add(Bridge);
                        if (p.byType[Pawn]) {
                            add(PawnFamily);
                            promotion |= ply.move.promo() && !p.victim(ply.move);
                        } else {
                            add(PromotedFamily);
                            if (promotion) add(ContinuedPromotion);
                        }
                    }
                }
            }
            p.play(ply.move);
        }
        ++all.games;
    });
    auto report = [&](const std::string& name, Totals n) {
        std::cout << path << '\t' << name << '\t' << n.games << '\t' << n.positions << '\n';
    };
    report("all",all);
    for (int i = 0; i < Scopes; ++i) report(names[i],totals[i]);
    for (const auto& [name,n] : families) report(name,n);
    std::cout << std::flush;
}

} // namespace

int main(int argc, char** argv) try {
    if (argc < 2) {
        std::cerr << "usage: endgame-frequency FILE.games ...\n";
        return 1;
    }
    std::cout << "file\tmaterial\tgames\tpositions\n";
    for (int i = 1; i < argc; ++i) scan(argv[i]);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
