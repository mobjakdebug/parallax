#pragma once

#include "sample.hpp"

#include <algorithm>
#include <filesystem>
#include <numeric>

namespace parallax::training {

// Mix large .compact corpora with cached game samples. Shuffle extents
// globally, then shuffle groups inside each working set. Each row appears
// exactly once per epoch, including short extents at file boundaries.
class Chunks {
    using Data = std::vector<PackedRow>;
    struct Extent { int source; std::size_t offset, size; };
    static constexpr std::size_t Block = 8192;
    std::vector<Extent> spans;
    std::vector<std::ifstream> sources;
    Data buffer;
    const Data& cached;
    std::size_t bound, rows = 0;

    void add(int source, std::size_t size) {
        for (std::size_t i = 0; i < size; i += Block)
            spans.push_back({source, i, std::min(Block, size-i)});
        rows += size;
    }
    void append(Extent e) {
        const auto first = buffer.size();
        buffer.resize(first + e.size);
        auto* p = buffer.data()+first;
        if (e.source < 0) {
            std::copy_n(cached.data()+e.offset, e.size, p);
            return;
        }
        auto& in = sources[e.source];
        in.seekg(e.offset * sizeof(PackedRow));
        if (!in.read(reinterpret_cast<char*>(p),e.size*sizeof(PackedRow)))
            throw std::runtime_error("cannot read compact training rows");
        for (std::size_t j = 0; j < e.size; ++j)
            if (!p[j].valid()) throw std::runtime_error("invalid compact training row");
    }

public:
    Chunks(const Data& data, std::size_t limit, char** paths, int n) : cached(data), bound(limit) {
        if (!bound) return;
        if (bound < Block || bound > 100000000) throw std::runtime_error("chunk size must be 8192..100000000 rows");
        add(-1, data.size());
        for (int i = 0; i < n; ++i) if (std::string_view(paths[i]).ends_with(".compact")) {
            auto bytes = std::filesystem::file_size(paths[i]);
            if (!bytes || bytes % sizeof(PackedRow)) throw std::runtime_error("invalid compact training rows");
            add(int(sources.size()), bytes / sizeof(PackedRow));
            if (!sources.emplace_back(paths[i],std::ios::binary)) throw std::runtime_error("cannot open compact corpus");
            std::cerr << paths[i] << ": " << bytes/sizeof(PackedRow) << " streamed samples\n";
        }
        buffer.reserve(std::min(bound, rows));
    }
    std::size_t size() const { return bound ? rows : cached.size(); }

    template<class Fn> void epoch(int number, Fn train) {
        // Start each epoch from the same list of extents, with an independent
        // seed. Resuming never needs to read the earlier epochs again.
        std::mt19937 rng(83991 + number);
        auto order = spans;
        std::shuffle(order.begin(), order.end(), rng);
        buffer.clear();
        for (auto e : order) {
            if (buffer.size()+e.size > bound) {
                train(buffer, rng);
                buffer.clear();
            }
            append(e);
        }
        if (!buffer.empty()) train(buffer, rng);
    }
};

} // namespace parallax::training
