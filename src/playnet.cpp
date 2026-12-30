#include "playnet.hpp"

#include <algorithm>
#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(PARALLAX_SCALAR)
#include <arm_neon.h>
#elif defined(__AVX2__) && !defined(PARALLAX_SCALAR)
#include <immintrin.h>
#endif

namespace parallax::playnet {

// Akimbo 1.0.0 self-play weights (Jamie Whiting, MIT; AKIMBO-LICENSE.txt).
// Input rows, hidden bias, mover and opponent outputs, then one output bias.
alignas(64) const Row weights[] = {
#include "playnet.inc"
};
static_assert(std::size(weights) == Inputs + 4);

namespace {

// Relative to our king: files a-b and c-d on the home rank, the second
// rank, then all advanced kings. Reflect the whole board for files e-h.
constexpr auto views = [] {
    std::array<std::array<int,64>,2> result{};
    for (Color c : {White,Black}) for (int s = 0; s < 64; ++s) {
        const int r = rankOf(relative(c,s)), f = fileOf(s);
        const int mirror = f >= 4 ? 7 : 0;
        const int region = r == 0 ? int((f ^ mirror) >= 2) : r == 1 ? 2 : 3;
        result[c][s] = 768 * region + relative(c,mirror);
    }
    return result;
}();

template<Color c>
const Row& feature(int view, Piece pc, int square) {
    return weights[(view ^ square) + 64 * (6 * (color(pc) ^ c) + type(pc) - 1)];
}

template<Color c>
void refresh(Row& dest, const Position& p, int view) {
    // Keep a block in registers across the entire sum on king changes.
    const Row* terms[32];
    int n = 0;
    Bits pieces = p.occupied();
    while (pieces) {
        int s = pop(pieces);
        terms[n++] = &feature<c>(view,p.board[s],s);
    }
    constexpr int Block = 64;
    for (int i = 0; i < Width; i += Block) {
        alignas(64) std::int16_t block[Block];
        std::copy_n(weights[Inputs].data()+i,Block,block);
        for (int k = 0; k < n; ++k)
            for (int j = 0; j < Block; ++j) block[j] += (*terms[k])[i+j];
        std::copy_n(block,Block,dest.data()+i);
    }
}

template<Color c>
void change(Row& dest, const Row& parent, const Position& p, Move m, const Position& child) {
    const int view = views[c][child.king(c)];
    const Piece moved = p.board[m.from()];
    if (moved == piece(c,King) && views[c][m.from()] != view) {
        refresh<c>(dest,child,view);
        return;
    }
    const auto& sub = feature<c>(view,moved,m.from());
    const auto& add = feature<c>(view,child.board[m.to()],m.to());
    const int captured = m.flag() == Move::EnPassant ? m.to() ^ 8 : m.to();
    if (Piece victim = p.board[captured]) {
        const auto& take = feature<c>(view,victim,captured);
        for (int j = 0; j < Width; ++j) dest[j] = parent[j] - sub[j] + add[j] - take[j];
    } else if (m.flag() == Move::Castle) {
        const bool shortSide = m.to() > m.from();
        const int from = relative(p.turn,shortSide ? 7 : 0), to = relative(p.turn,shortSide ? 5 : 3);
        const auto& leave = feature<c>(view,p.board[from],from);
        const auto& arrive = feature<c>(view,p.board[from],to);
        for (int j = 0; j < Width; ++j) dest[j] = parent[j] - sub[j] + add[j] - leave[j] + arrive[j];
    } else {
        for (int j = 0; j < Width; ++j) dest[j] = parent[j] - sub[j] + add[j];
    }
}

// The import checks both signed extrema of the entire sum. x*x would
// overflow a signed lane; x*w fits because |w| <= 126. Widen on the
// second multiply. Every vector partial sum is bounded by the same extrema.
int dot(const Row& acc, const Row& out) {
#if defined(__AVX2__) && !defined(PARALLAX_SCALAR)
    auto total = _mm256_setzero_si256();
    for (int j = 0; j < Width; j += 16) {
        auto x = _mm256_load_si256(reinterpret_cast<const __m256i*>(acc.data()+j));
        auto w = _mm256_load_si256(reinterpret_cast<const __m256i*>(out.data()+j));
        x = _mm256_min_epi16(_mm256_max_epi16(x,_mm256_setzero_si256()),_mm256_set1_epi16(255));
        total = _mm256_add_epi32(total,_mm256_madd_epi16(x,_mm256_mullo_epi16(x,w)));
    }
    auto half = _mm_add_epi32(_mm256_castsi256_si128(total),_mm256_extracti128_si256(total,1));
    half = _mm_add_epi32(half,_mm_srli_si128(half,8));
    return _mm_cvtsi128_si32(_mm_add_epi32(half,_mm_srli_si128(half,4)));
#elif defined(__aarch64__) && defined(__ARM_NEON) && !defined(PARALLAX_SCALAR)
    int32x4_t lo = vdupq_n_s32(0), hi = lo;
    for (int j = 0; j < Width; j += 8) {
        auto x = vminq_s16(vmaxq_s16(vld1q_s16(acc.data()+j),vdupq_n_s16(0)),vdupq_n_s16(255));
        auto y = vmulq_s16(x,vld1q_s16(out.data()+j));
        lo = vmlal_s16(lo,vget_low_s16(x),vget_low_s16(y));
        hi = vmlal_high_s16(hi,x,y);
    }
    return vaddvq_s32(vaddq_s32(lo,hi));
#else
    int total = 0;
    for (int j = 0; j < Width; ++j) {
        const int x = std::clamp<int>(acc[j],0,255);
        total += x * x * out[j];
    }
    return total;
#endif
}

} // namespace

void Accumulator::init(const Position& p) {
    refresh<White>(sum[White],p,views[White][p.king(White)]);
    refresh<Black>(sum[Black],p,views[Black][p.king(Black)]);
}

void Accumulator::update(const Accumulator& parent, const Position& p, Move m, const Position& child) {
    change<White>(sum[White],parent.sum[White],p,m,child);
    change<Black>(sum[Black],parent.sum[Black],p,m,child);
}

int Accumulator::score(const Position& p) const {
    const int total = dot(sum[p.turn],weights[Inputs+1]) + dot(sum[~p.turn],weights[Inputs+2]);
    // Scale the raw network to Parallax's search margins. This model
    // already predicts material; adding the board's material would double it.
    return int((total / 255 + weights[Inputs+3][0]) * 200LL / (255*64));
}

} // namespace parallax::playnet
