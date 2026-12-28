#include "syzygy.hpp"

#ifdef PARALLAX_SYZYGY
#include <algorithm>
#include <stdexcept>
#include <tbprobe.h>

namespace parallax::syzygy {
namespace {
unsigned largest = 0;
constexpr int Win = 26000;

int outcome(unsigned wdl) {
    // A cursed win and a blessed loss are draws under the fifty-move rule.
    return wdl == TB_WIN ? 1 : wdl == TB_LOSS ? -1 : 0;
}

unsigned ep(const Position& p) { return p.epSources() ? p.ep : 0; }

bool eligible(const Position& p) {
    return unsigned(p.population) <= largest && !p.rights && p.halfmove < 100;
}
} // namespace

unsigned init(const std::string& path) {
    close();
    if (path.empty() || path == "<empty>") return 0;
    if (!tb_init(path.c_str())) throw std::runtime_error("could not load Syzygy tables");
    largest = TB_LARGEST;
    if (!largest) tb_free();
    return largest;
}

void close() {
    if (largest) tb_free();
    largest = 0;
}

std::optional<int> probe(const Position& p, int ply) {
    if (!eligible(p) || p.halfmove) return {};
    unsigned wdl = tb_probe_wdl(p.byColor[White],p.byColor[Black],p.byType[King],p.byType[Queen],
                                p.byType[Rook],p.byType[Bishop],p.byType[Knight],p.byType[Pawn],
                                0,0,ep(p),p.turn == White);
    if (wdl == TB_RESULT_FAILED) return {};
    return outcome(wdl) * (Win-ply);
}

std::optional<Result> root(const Game& g, const std::vector<Move>& allowed, int lines) {
    const auto& p = g.pos;
    if (!eligible(p) || allowed.empty() || g.threefold()) return {};
    unsigned all[TB_MAX_MOVES];
    auto root = tb_probe_root(p.byColor[White],p.byColor[Black],p.byType[King],p.byType[Queen],
                              p.byType[Rook],p.byType[Bishop],p.byType[Knight],p.byType[Pawn],
                              p.halfmove,0,ep(p),p.turn == White,all);
    if (root == TB_RESULT_FAILED || root == TB_RESULT_CHECKMATE || root == TB_RESULT_STALEMATE) return {};
    Result result;
    for (Move m : allowed) {
        unsigned promo = m.promo() ? 1 + int(Queen) - int(m.promo()) : 0;
        bool found = false;
        for (unsigned v : all) {
            if (v == TB_RESULT_FAILED) break;
            if (TB_GET_FROM(v) != unsigned(m.from()) || TB_GET_TO(v) != unsigned(m.to()) ||
                TB_GET_PROMOTES(v) != promo) continue;
            int score = outcome(TB_GET_WDL(v)) * (Win-int(TB_GET_DTZ(v)));
            Game after = g;
            after.push(m);
            if (after.pos.check() && !after.pos.hasMove()) score = Mate-1;
            else if (after.threefold()) score = 0;
            result.lines.push_back({score,{m}});
            found = true;
            break;
        }
        if (!found) return {}; // Never return an unverified or missing move.
    }
    std::stable_sort(result.lines.begin(),result.lines.end(),[](const Line& a, const Line& b) {
        return a.score > b.score;
    });
    result.best = result.lines.front().pv.front();
    result.lines.resize(std::clamp(lines,1,int(allowed.size())));
    result.tbHits = 1;
    return result;
}
} // namespace parallax::syzygy
#endif
