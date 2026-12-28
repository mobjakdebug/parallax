#pragma once

#include "fourformat.hpp"

namespace parallax::four {

using Score = std::int8_t;
using Placement = std::array<Score,64>;
using Values = std::array<Placement,2>;
using RowIds = std::array<std::array<unsigned,64>,2>;

// A chain lists just the deadlines that improve the result. A draw has
// index zero. Positive and negative strengths encode a win and loss for the
// side to move, respectively. Greater absolute value means an earlier mate.
struct Step {
    unsigned previous;
    int remaining, strength, dtz;
};
struct Curves {
    std::vector<RowIds> ids;
    std::vector<Step> steps{{0,0,0,0}};
    explicit Curves(int rows) : ids(rows) {}
};

struct Tables {
    // After a pawn push or promotion we need just the fresh-clock result.
    // Keep those bytes, and discard the other clocks after encoding them.
    bool pair;
    std::vector<Values> material[Groups];
    explicit Tables(bool sameSide) : pair(sameSide) {}
    Curves build(Type x, Type y);
    int probe(Type x, int a, Type y, int b, int k, int w, Color turn) const {
        // Both turns are present during generation. Rotating a pawn race
        // to exchange players could reference an unfinished rank.
        Index i(pair,x,a,y,b,k,w,turn,false);
        int v = material[i.group][i.row][i.turn][i.king];
        assert(v != Illegal);
        return v;
    }
};

} // namespace parallax::four
