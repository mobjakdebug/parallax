#pragma once

#include "search.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <new>
#include <type_traits>
#if defined(__linux__)
#include <sys/mman.h>
#endif

namespace parallax {

enum Bound { None, Upper, Lower, Exact };
struct Hit {
    Move move{};
    bool forced = false;
    int score = 0, depth = 0, eval = Infinity;
    Bound bound = None;
};

class Table {
    // Each word is independently atomic. No other memory is published by
    // a store: XOR checks the whole payload against the full key, so a torn
    // pair misses except for a hash collision. Four slots share a cache line.
    struct Entry {
        std::atomic<Bits> check{0}, data{0};
        void store(Bits key, Bits payload) {
            data.store(payload, std::memory_order_relaxed);
            check.store(key ^ payload, std::memory_order_relaxed);
        }
        Bits read(Bits& key) const {
            Bits signature = check.load(std::memory_order_relaxed);
            Bits payload = data.load(std::memory_order_relaxed);
            key = signature ^ payload;
            return payload;
        }
    };
    struct alignas(64) Bucket { Entry slots[4]; };
#if defined(__linux__) && defined(MADV_HUGEPAGE) && defined(MAP_ANONYMOUS)
    // Entries are read in nearly random order. Give the kernel a chance to
    // back the table with large pages, keeping the advice off the heap. The
    // mapping owns the alignment padding and is released in full at resize.
    struct Release {
        void* base;
        std::size_t length;
        void operator()(Bucket* p) const noexcept {
            if (base) {
                static_assert(std::is_trivially_destructible_v<Bucket>);
                munmap(base,length);
            } else delete[] p;
        }
    };
    using Storage = std::unique_ptr<Bucket[],Release>;
    static Storage allocate(std::size_t n) {
        constexpr std::size_t alignment = 2 * 1024 * 1024;
        const std::size_t bytes = n * sizeof(Bucket);
        if (bytes >= alignment && bytes <= std::numeric_limits<std::size_t>::max() - alignment) {
            const std::size_t length = bytes + alignment;
            void* base = mmap(nullptr,length,PROT_READ | PROT_WRITE,MAP_PRIVATE | MAP_ANONYMOUS,-1,0);
            if (base != MAP_FAILED) {
                void* area = base;
                auto space = length;
                std::align(alignment,bytes,area,space);
                madvise(area,bytes,MADV_HUGEPAGE);
                static_assert(std::is_nothrow_default_constructible_v<Bucket>);
                return Storage(::new(area) Bucket[n],Release{base,length});
            }
        }
        return Storage(new Bucket[n],Release{});
    }
#else
    using Storage = std::unique_ptr<Bucket[]>;
    static Storage allocate(std::size_t n) { return std::make_unique<Bucket[]>(n); }
#endif
    Storage buckets;
    std::size_t mask = 0;
    int generation = 0;
    static int depth(Bits data) { return int((data >> 48) & 127); }
    static Bound bound(Bits data) { return Bound((data >> 55) & 3); }
    int age(Bits data) const { return (generation - int(data >> 57)) & 127; }
public:
    explicit Table(unsigned mb) { resize(mb); }
    void resize(unsigned mb) {
        auto n = std::bit_floor(std::size_t(std::max(1U, mb)) * 1024 * 1024 / sizeof(Bucket));
        auto next = allocate(n);
        buckets = std::move(next);
        mask = n - 1;
        generation = 0;
    }
    void clear() {
        for (std::size_t i = 0; i <= mask; ++i) for (auto& e : buckets[i].slots) e.store(0, 0);
        generation = 0;
    }
    void next() { generation = (generation + 1) & 127; }
    int hashfull() const {
        int result = 0;
        for (int i = 0; i < 250; ++i) for (const auto& entry : buckets[i].slots) {
            Bits data = entry.data.load(std::memory_order_relaxed);
            if (data && !age(data)) ++result;
        }
        return result;
    }
    void prefetch(Bits key) const {
#if defined(__GNUC__) || defined(__clang__)
        __builtin_prefetch(&buckets[key & mask]);
#else
        (void)key;
#endif
    }
    Hit probe(Bits key, int ply) const {
        for (const auto& entry : buckets[key & mask].slots) {
            Bits stored;
            Bits data = entry.read(stored);
            // Stores fill the first free slot and never create holes.
            if (!data) break;
            if (stored != key) continue;
            Hit h;
            h.move.raw = data & 0x7fff;
            h.forced = data & 0x8000;
            h.score = std::int16_t(data >> 16);
            h.eval = std::int16_t(data >> 32);
            if (mateScore(h.score)) h.score += h.score > 0 ? -ply : ply;
            h.depth = depth(data);
            h.bound = bound(data);
            return h;
        }
        return {};
    }
    void save(Bits key, int ply, int d, int score, int eval, Bound kind, Move move, bool forced = false) {
        Entry* victim = nullptr;
        int weakest = std::numeric_limits<int>::max();
        for (auto& entry : buckets[key & mask].slots) {
            Bits stored;
            Bits data = entry.read(stored);
            if (!data || stored == key) {
                if (data && !age(data) && ((d == 0 && depth(data) >= 2) ||
                    (kind != Exact && d + 3 < depth(data)))) return;
                if (!move) move.raw = data & 0x7fff;
                victim = &entry;
                break;
            }
            int worth = depth(data) + (bound(data) == Exact ? 3 : 0) - 6 * age(data);
            if (worth < weakest) { weakest = worth; victim = &entry; }
        }
        if (mateScore(score)) score += score > 0 ? ply : -ply;
        // The upper bit of a standard chess move is unused. A full search
        // knows if the move was forced; retain that fact for extensions.
        static_assert(Move::PromoteQ < 8);
        Bits data = move.raw | (Bits(forced) << 15) | (Bits(std::uint16_t(score)) << 16) | (Bits(std::uint16_t(eval)) << 32) |
                    (Bits(std::clamp(d, 0, 127)) << 48) | (Bits(kind) << 55) | (Bits(generation) << 57);
        victim->store(key, data);
    }
};

} // namespace parallax
