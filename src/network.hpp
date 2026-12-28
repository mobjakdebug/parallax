#pragma once

#include "board.hpp"

#include <algorithm>
#include <array>

namespace parallax::net {

// One shared projection from each king's point of view. Flip files so that
// our king is always on a–d. This also shares patterns between the flanks.
constexpr int Squares = 12 * 64;
#ifdef PARALLAX_WIDE
constexpr int Width = 256;
constexpr int Regions = 8;
constexpr int Heads = 8;
constexpr bool Castling = true;
#else
constexpr int Width = 128;
constexpr int Regions = 5;
constexpr int Heads = 4;
constexpr bool Castling = false;
#endif
constexpr int Clip = 255, Scale = 128;

struct View {
    int flip, region;
    constexpr explicit View(int relativeKing) {
        flip = fileOf(relativeKing) > 3 ? 7 : 0;
        int f = fileOf(relativeKing) ^ flip, r = rankOf(relativeKing);
        if constexpr (Regions == 8)
            region = r == 0 ? f : r == 1 ? 4 + int(f >= 2) : 6 + int(r >= 4);
        else
            region = r >= 3 ? 4 : r == 0 ? int(f >= 2) : 2 + int(f >= 2);
    }
    int index(int psq) const { return region * Squares + (psq ^ flip); }
};

constexpr int feature(Piece pc, int sq) {
    return (color(pc) * 6 + type(pc) - 1) * 64 + sq;
}
inline int inverse(int psq) {
    return (psq < 384 ? psq + 384 : psq - 384) ^ 56;
}
// Encode each remaining castling right as an extra feature at its rook's
// original square in the otherwise unused back-rank pawn rows. The same
// reflection and color inversion as for actual pieces then apply for free.
inline int castleFeature(int i) {
    Color c = Color(i/2);
    return feature(piece(c,Pawn), relative(c,i%2 ? 0 : 7));
}
inline int head(int pieces) { return std::clamp((pieces - 3) / (32/Heads), 0, Heads - 1); }
inline int material(const Position& p) {
    return p.material;
}

// Ordinary moves update two or three rows per view. Special moves, changes
// to castling features and king region changes can require a fresh view.
using Row = std::array<std::int16_t, Width>;
struct alignas(64) Accumulator {
    Row sum[2];
    void refresh(const Position& p, Color side);
    void init(const Position& p) { refresh(p, White); refresh(p, Black); }
    void update(const Accumulator& parent, const Position& p, Move m, const Position& child);
    int score(const Position& p) const;
};

} // namespace parallax::net
