#pragma once
#include "board.hpp"
#include "symmetry.hpp"

namespace parallax::four {

// The first 15 groups cover opposing pieces. The other 15 are pairs of
// pieces on the same side. Within each group, the two turns have separate
// streams unless colors are interchangeable.
// Piece A belongs to White in this frame. The kings are K and W, and
// Black's king runs through the 64 bits of a word during generation.
constexpr int Mated = -127, Illegal = 127;
constexpr int Groups = 30;

struct Index {
    int group, row, king;
    Color turn;

    int stream() const { return 2*group+turn; }
    int location() const { return 64*row+king; }

    static constexpr int material(bool pair, Type x, Type y) {
        return 15*pair + y*(y-1)/2 + x-1;
    }
    static constexpr int rows(Type x, Type y) {
        return (x == Pawn ? 24 : 10) * (y == Pawn ? 48 : 64) * 64;
    }
    static int orbit(int a, int b, int k) {
        const auto& s = endgame::symmetry(a);
        return (s.index*64 + s.map[b])*64 + s.map[k];
    }
    static int pawns(int a, int b, int k, Type y) {
        int fixed = (rankOf(a)-1)*4 + fileOf(a);
        return (y == Pawn ? fixed*48 + b-8 : fixed*64 + b)*64 + k;
    }

    Index(bool pair, Type x, int a, Type y, int b, int k, int w, Color side, bool foldTurn = true) {
        if (x > y || (foldTurn && !pair && x == y && side == Black)) {
            std::swap(x,y);
            std::swap(a,b);
            if (!pair) {
                std::swap(k,w);
                a ^= 56; b ^= 56; k ^= 56; w ^= 56;
                side = ~side;
            }
        }
        group = material(pair,x,y);
        turn = side;
        if (x == Pawn) {
            const int flip = fileOf(a) >= 4 ? 7 : 0;
            row = pawns(a^flip,b^flip,k^flip,y);
            king = w^flip;
        } else {
            row = orbit(a,b,k);
            king = endgame::symmetry(a).map[w];
        }
    }
};

// A row varies one square at a time. Material and turn select which piece
// to vary and how to visit its squares: ranks, Hilbert curve, snake, files.
// A population count gives a square's rank after omitting illegal positions.
constexpr int Orders = 4;
constexpr auto before = [] {
    std::array<std::array<Bits,64>,Orders> masks{};
    std::array<std::array<int,64>,Orders> order{};
    for (int i = 0; i < 64; ++i) {
        int f = fileOf(i), r = rankOf(i), d = 0;
        order[0][i] = i;
        order[2][i] = i ^ (7*(r&1));
        order[3][i] = r + 8*f;
        for (int s = 4; s; s >>= 1) {
            int u = bool(f&s), v = bool(r&s);
            d += s*s*((3*u)^v);
            if (!v) {
                if (u) { f = 7-f; r = 7-r; }
                std::swap(f,r);
            }
        }
        order[1][i] = d;
    }
    for (int m = 0; m < Orders; ++m) for (int i = 0; i < 64; ++i) for (int j = 0; j < 64; ++j)
        if (order[m][i] < order[m][j]) masks[m][j] |= bit(i);
    return masks;
}();

struct Diagram {
    int a, b, k, w;
    Type x, y;
    bool pair;
    Color turn;

    // White owns A. Save a single representative of interchangeable pairs
    // in different orbits. A diagonal anchor also permits transposition.
    void reduce() {
        if (x == Pawn) {
            if (pair && y == Pawn && rankOf(a) > rankOf(b)) std::swap(a,b);
            if (fileOf(a) >= 4) { a ^= 7; b ^= 7; k ^= 7; w ^= 7; }
        } else {
            if (pair && x == y && endgame::symmetry(a).index > endgame::symmetry(b).index) std::swap(a,b);
            const auto& map = endgame::symmetry(a).map;
            a = map[a]; b = map[b]; k = map[k]; w = map[w];
            if (fileOf(a) == rankOf(a) && fileOf(b) > rankOf(b)) {
                auto flip = [](int s) { return 8*fileOf(s)+rankOf(s); };
                b = flip(b); k = flip(k); w = flip(w);
            }
        }
    }
    int row(int last) const {
        int r = rankOf(a);
        int base = (x == Pawn ? (r-1)*4 : r*(r+1)/2) + fileOf(a);
        return (base*(y == Pawn ? 48 : 64) + (last == 2 ? w : y == Pawn ? b-8 : b))*64 + (last == 1 ? w : k);
    }
    // A check on the non-moving king must be blocked by the last man.
    static Bits block(Type t, int from, int king, Bits occ, Color side) {
        return attacks(t,from,occ,side) & bit(king) ? geo.between[from][king] : ~Bits(0);
    }
    Bits legal(int last) const {
        if (last == 2) {
            Bits occ = bit(a) | bit(k) | bit(w);
            Bits open = ~occ;
            if (turn == White) open &= block(x,a,w,occ,White);
            if (pair == (turn == White)) open &= ~attacks(y,turn == White ? w : k,occ,~turn);
            return open;
        }
        Bits occ = bit(a) | bit(b);
        if (last == 0) {
            occ |= bit(k);
            Bits open = ~(geo.king[k] | occ);
            if (turn == White) {
                open &= ~attacks(x,a,occ,White);
                if (pair) open &= ~attacks(y,b,occ,White);
            } else if (!pair) open &= block(y,b,k,occ,Black);
            return open;
        }
        occ |= bit(w);
        Bits open = ~(geo.king[w] | occ);
        if (turn == White) {
            open &= block(x,a,w,occ,White);
            if (pair) open &= block(y,b,w,occ,White);
        } else if (!pair) open &= ~attacks(y,b,occ,Black);
        return open;
    }
    int address(int mode) const {
        int last = mode/Orders;
        int square = last == 0 ? w : last == 1 ? k : b;
        Bits mask = legal(last);
        assert(mask & bit(square));
        return row(last)*64 + count(mask & before[mode%Orders][square]);
    }
};

using Byte = std::uint8_t;
constexpr int Look = 11, Prefixes = 1 << Look, Escape = 1 << 19;
inline int word(const Byte* p) { return p[0] | (p[1]<<8); }
inline unsigned offset(const Byte* p) { return word(p) | (unsigned(word(p+2))<<16); }

// Each stream has a direct prefix table, literal patterns, a dictionary of
// clock transitions and a directory of byte-aligned rows. All offsets are
// little-endian and relative to the stream. Bits in a row run MSB first.
struct Stream {
    const Byte *base, *paths, *groups;
    int grouping, mode;
    explicit Stream(const Byte* p) : base(p), paths(p+offset(p)), groups(p+offset(p+4)),
                                    grouping(p[9]), mode(p[10]) {}
    const Byte* start(int row) const {
        int n = 1 << grouping;
        auto group = groups + (row >> grouping)*(3+n);
        int slot = row & (n-1);
        return base + offset(group) + (slot ? group[3+slot] : 0);
    }
    static unsigned bits(const Byte* data, unsigned pos) {
        auto p = data + pos/8;
        return ((unsigned(p[0])<<24) | (p[1]<<16) | (p[2]<<8) | p[3]) << (pos%8);
    }
    unsigned read(int address) const {
        const Byte* data = start(address/64);
        int left = address%64;
        unsigned pos = 0;
        for (;;) {
            // Low 5 bits: bits consumed, next 7: squares covered. The high
            // bits point into an array of literals or specify a raw ID width.
            auto entry = offset(base+16+4*(bits(data,pos) >> (32-Look)));
            int n = (entry>>5)&127;
            pos += entry&31;
            if (left < n) {
                unsigned id = entry >> 12;
                if (id < Escape) return word(base+id+2*left);
                int width = id-Escape;
                return (1u<<width) | (bits(data,pos-width) >> (32-width));
            }
            left -= n;
        }
    }
    int distance(unsigned id) const { return std::int8_t(paths[6*id+5]); }
    int mate(unsigned id, int remaining) const {
        // Follow the previous, tighter deadline only if this one is too
        // late. ID 0 is a draw. Checkmate itself needs no time on the clock.
        auto p = paths+6*id;
        while (p[3] > remaining && id) {
            id = offset(p) & 0xffffff;
            p = paths+6*id;
        }
        return std::int8_t(p[4]);
    }
};

} // namespace parallax::four
