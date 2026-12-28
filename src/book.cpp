#include "book.hpp"

#include <algorithm>
#include <iterator>

namespace parallax::book {

const Entry* probe(const Position& p) {
    static constexpr Entry entries[] = {
#include "book.inc"
    };
    if (p.fullmove > 14 || p.halfmove > 24 || count(p.occupied()) < 20) return nullptr;
    auto it = std::lower_bound(std::begin(entries), std::end(entries), p.key,
                               [](const Entry& e, Bits key) { return e.key < key; });
    return it != std::end(entries) && it->key == p.key ? it : nullptr;
}

void blend(const Position& p, int elo, const Move* moves, float* probabilities, int n) {
    const auto* entry = probe(p);
    if (!entry || !entry->human[0].raw) return;
    float t = std::clamp((elo-800)/700.f, 0.f, 2.f);
    int k = t < 1 ? 0 : 1;
    float freq[256]{}, sum = 0;
    for (auto b : entry->human) {
        if (!b.raw) continue;
        float rate = (b.rate[k] + (t-k)*(int(b.rate[k+1]) - b.rate[k]))/255.f;
        for (int i = 0; i < n; ++i) if (moves[i].raw == b.raw) { freq[i] = rate; sum += rate; }
    }
    // The unrecorded tail remains playable. The empirical component gets
    // less weight in positions without an established main line.
    if (sum <= 0) return;
    float prior = std::min(.92f, .95f * sum);
    for (int i = 0; i < n; ++i) probabilities[i] = (1-prior)*probabilities[i] + prior*freq[i]/sum;
}

} // namespace parallax::book
