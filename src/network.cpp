#include "network.hpp"

#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(PARALLAX_SCALAR)
#include <arm_neon.h>
#elif defined(__AVX2__) && !defined(PARALLAX_SCALAR)
#include <immintrin.h>
#endif

namespace parallax::net {
namespace {

constexpr int Bias = Regions * Squares;
alignas(64) constexpr Row weights[] = {
#ifdef PARALLAX_NETWORK
#include PARALLAX_NETWORK
#else
#include "network.inc"
#endif
};
static_assert(std::size(weights) == Bias + 1 + 2 * Heads);

// An orientation is the region's first row plus the two reflections.
// The region and piece offsets are multiples of 64, so XOR with a square
// only changes the square bits. Both colors share the same trained rows.
constexpr auto orientation = [] {
    std::array<std::array<int,64>,2> table{};
    for (Color side : {White,Black}) for (int king = 0; king < 64; ++king) {
        View view(relative(side,king));
        table[side][king] = view.region * Squares + relative(side,view.flip);
    }
    return table;
}();
constexpr auto offsets = [] {
    std::array<std::array<int,16>,2> table{};
    for (Color side : {White,Black}) for (Color c : {White,Black})
        for (Type t : {Pawn,Knight,Bishop,Rook,Queen,King})
            table[side][piece(c,t)] = feature(piece(Color(c ^ side),t),0);
    return table;
}();

const Row& row(int view, Color side, Piece pc, int square) {
    return weights[offsets[side][pc] + (view ^ square)];
}

const Row& castlingRow(int view, Color side, int right) {
    const Color owner = Color(right/2);
    return row(view,side,piece(owner,Pawn),relative(owner,right%2 ? 0 : 7));
}

#if defined(__AVX2__) && !defined(PARALLAX_SCALAR)
// For 0..255, y squared is 0 or 1 modulo 4. Dropping the two low bits
// therefore gives exactly the same value as rounding the square first.
__m256i product(const Row& acc, const Row& out, int j) {
    auto x = _mm256_load_si256(reinterpret_cast<const __m256i*>(acc.data()+j));
    x = _mm256_min_epi16(_mm256_max_epi16(x,_mm256_setzero_si256()),_mm256_set1_epi16(Clip));
    auto y = _mm256_srli_epi16(_mm256_mullo_epi16(x,x),2);
    auto w = _mm256_load_si256(reinterpret_cast<const __m256i*>(out.data()+j));
    return _mm256_madd_epi16(y,w);
}

int reduce(__m256i total) {
    auto half = _mm_add_epi32(_mm256_castsi256_si128(total),_mm256_extracti128_si256(total,1));
    half = _mm_add_epi32(half,_mm_srli_si128(half,8));
    return _mm_cvtsi128_si32(_mm_add_epi32(half,_mm_srli_si128(half,4)));
}
#else
int dot(const Row& acc, const Row& out) {
    // Divide the activation first to keep the sum in signed 32 bits,
    // including the worst possible legal weights from training/network.cpp.
    static_assert(Width <= 256 && Width % 16 == 0 && Clip == 255 && Scale == 128);
#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(PARALLAX_SCALAR)
    // Squaring the clipped lane fits in *unsigned* 16 bits. A rounding
    // shift makes it signed again, ready for widening multiply-accumulate.
    int32x4_t low = vdupq_n_s32(0), high = low;
    for (int j = 0; j < Width; j += 8) {
        auto y = vminq_s16(vmaxq_s16(vld1q_s16(acc.data()+j),vdupq_n_s16(0)),vdupq_n_s16(Clip));
        auto square = vreinterpretq_u16_s16(vmulq_s16(y,y));
        auto x = vreinterpretq_s16_u16(vrshrq_n_u16(square,2));
        auto w = vld1q_s16(out.data()+j);
        low = vmlal_s16(low,vget_low_s16(x),vget_low_s16(w));
        high = vmlal_high_s16(high,x,w);
    }
    return vaddvq_s32(vaddq_s32(low,high));
#else
    int result = 0;
    for (int j = 0; j < Width; ++j) {
        std::uint16_t y = std::clamp<int>(acc[j], 0, Clip);
        std::uint16_t square = y * y + 2;
        result += std::int16_t(square >> 2) * out[j];
    }
    return result;
#endif
}
#endif

// For an ordinary move the piece type is unchanged. The remaining
// cases are rare enough to refresh both views from the child instead.
template<Color side>
void change(Accumulator& acc, const Accumulator& parent, const Position& p, Move m, const Position& child) {
    const int view = orientation[side][child.king(side)];
    const Piece moved = p.board[m.from()];
    if (moved == piece(side,King) && orientation[side][m.from()] != view) {
        acc.refresh(child,side);
        return;
    }
    const auto& in = parent.sum[side];
    auto& dest = acc.sum[side];
    const auto& sub = row(view,side,moved,m.from());
    const auto& add = row(view,side,moved,m.to());
    if (Piece captured = p.board[m.to()]) {
        const auto& victim = row(view,side,captured,m.to());
        for (int j = 0; j < Width; ++j) dest[j] = in[j] - sub[j] + add[j] - victim[j];
    } else {
        for (int j = 0; j < Width; ++j) dest[j] = in[j] - sub[j] + add[j];
    }
}

} // namespace

void Accumulator::refresh(const Position& p, Color side) {
    alignas(64) Row dest = weights[Bias];
    const int view = orientation[side][p.king(side)];
    Bits occ = p.occupied();
    while (occ) {
        int s = pop(occ);
        const auto& x = row(view, side, p.board[s], s);
        for (int j = 0; j < Width; ++j) dest[j] += x[j];
    }
    if constexpr (Castling) {
        Bits rights = p.rights;
        while (rights) {
            const auto& x = castlingRow(view,side,pop(rights));
            for (int j = 0; j < Width; ++j) dest[j] += x[j];
        }
    }
    sum[side] = dest;
}

void Accumulator::update(const Accumulator& parent, const Position& p, Move m, const Position& child) {
    if (m.flag() != Move::Normal || (Castling && p.rights != child.rights)) {
        init(child);
        return;
    }
    change<White>(*this,parent,p,m,child);
    change<Black>(*this,parent,p,m,child);
}

int Accumulator::score(const Position& p) const {
    const Row* out = weights + Bias + 1 + 2 * head(p.population);
    using Wide = std::conditional_t<(Width > 128),std::int64_t,int>;
#if defined(__AVX2__) && !defined(PARALLAX_SCALAR)
    static_assert(Width <= 256 && Width % 16 == 0 && Clip == 255);
    // Each output weight has magnitude at most 512. At width 128
    // the difference still fits in 32 bits; at 256 widen before subtraction.
    static_assert((Clip*Clip/4) * 512LL * 256 <= INT32_MAX);
    __m256i us = _mm256_setzero_si256(), them = _mm256_setzero_si256();
    for (int j = 0; j < Width; j += 16) {
        auto a = product(sum[p.turn],out[0],j);
        auto b = product(sum[~p.turn],out[1],j);
        if constexpr (Width <= 128) us = _mm256_add_epi32(us,_mm256_sub_epi32(a,b));
        else {
            us = _mm256_add_epi32(us,a);
            them = _mm256_add_epi32(them,b);
        }
    }
    Wide result = Wide(reduce(us)) - reduce(them);
#else
    Wide result = Wide(dot(sum[p.turn], out[0])) - dot(sum[~p.turn], out[1]);
#endif
    static_assert(Scale == 128);
    return (p.turn == White ? 1 : -1) * material(p) + result / ((Clip * Clip + 2) / 4);
}

} // namespace parallax::net
