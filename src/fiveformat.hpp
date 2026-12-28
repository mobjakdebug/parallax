#pragma once

#include "fourformat.hpp"

namespace parallax::five {

using four::Byte;
using four::Illegal;
using four::Mated;
using four::offset;
using four::word;

// The side with three pieces is White in this coordinate system. Each
// stream fixes one pawn square, or the white king when there are no pawns.
// The other four pieces each have 64 possible squares before exclusions.
constexpr int Streams = 24 + 4*10;
constexpr int States = 1 << 24;
constexpr int Kings[] = {0,8,9,16,17,18,24,25,26,27};
constexpr int stream(Type x, int frame) { return x == Pawn ? frame : 24 + 10*(x-Knight) + frame; }

// Keep the smaller turn for the pawnless classes. The side omitted for
// KRPKR must be Black: a non-capture by Black cannot promote the pawn.
constexpr Color stored(Type x) { return x == Knight || x == Bishop ? Black : White; }

// The four-piece encoder already defines a Hilbert ordering of the board.
// Here it is used on every axis. For White-to-move positions vary the
// friendly rook fastest, and for Black-to-move positions vary Black's king.
constexpr auto order = [] {
    std::array<int,64> map{};
    for (int i = 0; i < 64; ++i) map[i] = std::popcount(four::before[1][i]);
    return map;
}();
inline int location(int a, int b, int c, int w, Color turn) {
    if (turn == White) std::swap(b,w);
    return ((order[a]*64+order[b])*64+order[c])*64+order[w];
}

// After orienting the white king, a diagonal king still permits a
// reflection. Compare the two white pieces as a pair so exchanging two
// rooks cannot change the chosen orientation.
constexpr int transpose(int s) { return 8*fileOf(s)+rankOf(s); }
inline void reduce(Type x, int k, int& a, int& b, int& c, int& w) {
    if (x == Rook && a > b) std::swap(a,b);
    if (fileOf(k) != rankOf(k)) return;
    int u = transpose(a), v = transpose(b);
    if (x == Rook && u > v) std::swap(u,v);
    if (std::pair(u,v) < std::pair(a,b)) {
        a = u; b = v; c = transpose(c); w = transpose(w);
    }
}

// A Huffman symbol covers a literal string of 1..64 distances. Blocks of
// 512 squares are byte aligned. A ten-bit prefix either supplies the
// literal directly or leads into the binary tree for longer codes.
constexpr int Look = 10, Quick = 1 << Look, Leaf = 4096, MaxLength = 64;
constexpr int BlockBits = 9, Block = 1 << BlockBits;
struct Reader {
    const Byte *base, *quick, *tree, *tokens, *starts;
    explicit Reader(const Byte* data) : base(data), quick(data+8), tree(quick+4*Quick),
        tokens(tree+4*word(data)), starts(data+offset(data+4)) {
        assert(data[2] == BlockBits);
    }
    int read(int pos) const {
        const Byte* src = base + offset(starts+4*(pos >> BlockBits));
        int left = pos & (Block-1);
        unsigned cursor = 0;
        for (;;) {
            const auto prefix = four::Stream::bits(src,cursor) >> (32-Look);
            unsigned entry = offset(quick+4*prefix);
            if (entry & 15) cursor += entry & 15;
            else {
                int node = int(entry >> 4) + Leaf;
                cursor += Look;
                do {
                    int bit = (src[cursor >> 3] >> (7-(cursor & 7))) & 1;
                    ++cursor;
                    node = word(tree+4*(node-Leaf)+2*bit);
                } while (node >= Leaf);
                entry = offset(tokens+4*node);
            }
            const int length = (entry >> 4) & 127;
            if (left < length) return std::int8_t(base[(entry >> 11)+left]);
            left -= length;
        }
    }
};

} // namespace parallax::five
