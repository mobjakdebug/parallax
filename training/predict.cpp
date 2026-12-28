// Batch inference for the calibration experiment. The TSV rows and their
// score file have the same order, so this needs no JSON or Python at runtime.
#include "search.hpp"
#include "book.hpp"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace parallax;

int main(int argc, char** argv) {
    if (argc != 4) { std::cerr << "usage: predict POSITIONS.tsv NODES OUTPUT.tsv\n"; return 1; }
    std::ifstream file(argv[1]);
    std::ofstream out(argv[3]);
    if (!file || !out) throw std::runtime_error("cannot open file");
    Engine engine(8);
    Options opts;
    opts.limitStrength = true;
    Limits limits;
    limits.nodes = std::stoull(argv[2]);
    std::atomic<bool> stop{false};
    std::string line;
    std::getline(file, line);
    int i = 0;
    out << std::setprecision(9);
    while (std::getline(file,line)) {
        std::istringstream row(line);
        std::string move;
        int actual;
        if (!(row >> opts.elo >> actual >> move)) throw std::runtime_error("missing fields");
        Game g;
        while (row >> move) {
            auto m = g.pos.parseUci(move);
            if (!m) throw std::runtime_error("illegal move in position");
            g.push(m);
        }
        engine.clear();
        auto r = engine.search(g, limits, opts, stop);
        const auto* b = book::probe(g.pos);
        bool inBook = b && b->human[0].raw;
        out << opts.elo << ' ' << r.depth << ' ' << r.nodes << ' ' << inBook;
        for (const auto& c : r.choices) {
            out << '\t' << c.move.uci() << ' ' << c.probability << ' ' << c.score;
            for (float v : c.features) out << ' ' << v;
            out << ' ' << c.bonus;
        }
        out << '\n';
        if (++i % 1000 == 0) { std::cerr << i << " positions\n"; out.flush(); }
    }
    if (!out) throw std::runtime_error("write error");
}
