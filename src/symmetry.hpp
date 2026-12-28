#pragma once
#include "board.hpp"
#include <utility>

namespace parallax::endgame {

// Rotate and reflect one anchor square into the triangle a1-a4-d4.
// An entire bitboard of defending kings can follow the inverse map.
struct Symmetry {
    int index = 0;
    int map[64]{};
    int mask;
    bool transpose;
    constexpr explicit Symmetry(int slider) {
        mask = (fileOf(slider) >= 4 ? 7 : 0) ^ (rankOf(slider) >= 4 ? 56 : 0);
        transpose = fileOf(slider^mask) > rankOf(slider^mask);
        for (int i = 0; i < 64; ++i) {
            int v = i ^ mask;
            map[i] = transpose ? 8*fileOf(v) + rankOf(v) : v;
        }
        int r = rankOf(map[slider]);
        index = r*(r+1)/2 + fileOf(map[slider]);
    }
    Bits restore(Bits b) const {
        // Inverse of map[] applied to 64 defending kings simultaneously.
        // Exchange the three pairs of row/file index bits in parallel.
        if (transpose) {
            auto swap = [&](Bits low, int gap) {
                Bits delta = (b ^ (b >> gap)) & low;
                b ^= delta | (delta << gap);
            };
            swap(0x00aa00aa00aa00aaULL,7);
            swap(0x0000cccc0000ccccULL,14);
            swap(0x00000000f0f0f0f0ULL,28);
        }
        auto exchange = [&](Bits low, int shift) {
            b = ((b & low) << shift) | ((b >> shift) & low);
        };
        if (mask & 7) {
            exchange(0x5555555555555555ULL,1);
            exchange(0x3333333333333333ULL,2);
            exchange(0x0f0f0f0f0f0f0f0fULL,4);
        }
        if (mask & 56) {
            exchange(0x00ff00ff00ff00ffULL,8);
            exchange(0x0000ffff0000ffffULL,16);
            exchange(0x00000000ffffffffULL,32);
        }
        return b;
    }
};

inline const Symmetry& symmetry(int s) {
    static constexpr auto sym = []<std::size_t... I>(std::index_sequence<I...>) {
        return std::array{Symmetry(int(I))...};
    }(std::make_index_sequence<64>());
    return sym[s];
}

inline Bits expand(Bits b) {
    Bits h = ((b & ~FileH) << 1) | ((b & ~FileA) >> 1);
    return h | ((b|h) << 8) | ((b|h) >> 8);
}

} // namespace parallax::endgame
