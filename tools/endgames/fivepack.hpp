#pragma once

#include "fiveformat.hpp"

#include <algorithm>
#include <queue>
#include <stdexcept>

namespace parallax::five {

using Bytes = std::vector<Byte>;
using Distances = std::vector<std::int8_t>;

// One independent dictionary and Huffman tree per fixed pawn or king square.
// Consecutive distances become short literal strings. A block always starts
// at a byte boundary and no string can cross a block boundary.
class Encoder {
    struct Symbol {
        int count = 0, a = -1, b = -1, length = 1;
        unsigned start = 0, code = 0, bits = 0;
    };
    using List = std::vector<int>;
    std::vector<Symbol> symbols = std::vector<Symbol>(256);
    List offsets, sequence;
    Bytes raw;

    void store(int pos, unsigned value, int n = 4) {
        for (int i = 0; i < n; ++i) raw.at(pos+i) = Byte(value >> (8*i));
    }

    // Count adjacent pairs within each block, then replace a batch of the
    // most frequent pairs in a single pass. Break frequency ties by symbol
    // number so the resulting image is independent of the sort library.
    void dictionary() {
        constexpr int MaxSymbols = 1536, Batch = 96;
        static_assert(MaxSymbols < Leaf);
        List counts, mapping, keys;
        for (int pass = 0; pass < 38 && int(symbols.size()) < MaxSymbols; ++pass) {
            const int stride = std::bit_width(unsigned(symbols.size()-1));
            const int mask = (1 << stride)-1;
            counts.resize(1 << (2*stride));
            mapping.resize(counts.size(),-1);
            auto id = [=](int a, int b) { return (a << stride) | b; };
            keys.clear();
            for (unsigned i = 1; i < offsets.size(); ++i) {
                for (int j = offsets[i-1]+1; j < offsets[i]; ++j) {
                    const int a = sequence[j-1], b = sequence[j];
                    if (symbols[a].length+symbols[b].length > MaxLength) continue;
                    const int k = id(a,b);
                    if (!counts[k]++) keys.push_back(k);
                }
            }
            const int top = std::min({int(keys.size()),MaxSymbols-int(symbols.size()),Batch});
            if (!top) break;
            std::partial_sort(keys.begin(),keys.begin()+top,keys.end(),[&](int x, int y) {
                return counts[x] == counts[y] ? x < y : counts[x] > counts[y];
            });
            const int threshold = std::max(85,counts[keys[0]]/200);
            int n = 0;
            while (n < top && counts[keys[n]] >= threshold) {
                const int k = keys[n++], a = k >> stride, b = k & mask;
                mapping[k] = int(symbols.size());
                symbols.push_back({0,a,b,symbols[a].length+symbols[b].length});
            }
            if (!n) break;
            int first = 0, end = 0;
            for (unsigned i = 1; i < offsets.size(); ++i) {
                const int last = offsets[i];
                for (int j = first; j < last;) {
                    int a = sequence[j++];
                    if (j < last) {
                        const int z = mapping[id(a,sequence[j])];
                        if (z >= 0) { a = z; ++j; }
                    }
                    sequence[end++] = a;
                }
                first = last;
                offsets[i] = end;
            }
            sequence.resize(end);
            for (int k : keys) counts[k] = 0;
            for (int j = 0; j < n; ++j) mapping[keys[j]] = -1;
        }
    }

    void literal(int index) {
        if (index < 256) raw.push_back(Byte(index));
        else { literal(symbols[index].a); literal(symbols[index].b); }
    }
    void codes(int index, unsigned code, unsigned used) {
        if (index < Leaf) {
            if (used > 31) throw std::runtime_error("Huffman code too long");
            symbols[index].bits = used;
            symbols[index].code = code;
            return;
        }
        codes(symbols[index].a,code*2,used+1);
        codes(symbols[index].b,code*2+1,used+1);
    }
    unsigned entry(int sym, unsigned length = 0) const {
        return length | (symbols[sym].length << 4) | (symbols[sym].start << 11);
    }
    void prefix() {
        const int alphabet = int(symbols.size());
        auto less = [&](int x, int y) {
            return symbols[x].count == symbols[y].count ? x > y : symbols[x].count > symbols[y].count;
        };
        std::priority_queue<int,List,decltype(less)> heap(less);
        for (int v : sequence) ++symbols[v].count;
        for (int i = 0; i < alphabet; ++i) if (symbols[i].count) heap.push(i);
        if (heap.size() == 1) heap.push(!heap.top()); // give a lone symbol one bit
        symbols.resize(Leaf);
        while (heap.size() > 1) {
            int a = heap.top(); heap.pop();
            int b = heap.top(); heap.pop();
            symbols.push_back({symbols[a].count+symbols[b].count,a,b});
            heap.push(int(symbols.size())-1);
        }
        codes(heap.top(),0,0);
        const int n = int(symbols.size())-Leaf;
        raw.resize(8+4*(Quick+n+alphabet));
        store(0,n,2);
        raw[2] = BlockBits;
        for (int i = 0; i < alphabet; ++i) if (symbols[i].count) {
            if (raw.size() >= (1 << 21)) throw std::runtime_error("literal offset too large");
            symbols[i].start = unsigned(raw.size());
            literal(i);
            store(8+4*(Quick+n+i),entry(i));
        }
        for (int i = 0; i < n; ++i) {
            store(8+4*(Quick+i),symbols[Leaf+i].a,2);
            store(10+4*(Quick+i),symbols[Leaf+i].b,2);
        }
        for (int i = 0; i < Quick; ++i) {
            int s = heap.top(), j = 0;
            while (s >= Leaf && j < Look) {
                bool right = (i >> (Look-1-j++)) & 1;
                s = right ? symbols[s].b : symbols[s].a;
            }
            store(8+4*i,s >= Leaf ? unsigned(s-Leaf) << 4 : entry(s,j));
        }
    }

public:
    Bytes pack(const Distances& original) {
        assert(original.size() == States && sequence.empty());
        sequence.resize(States);
        for (int start = 0; start < States; start += Block) {
            offsets.push_back(start);
            // An unreachable address may use a neighbor's distance.
            int j = start;
            while (j < start+Block && original[j] == Illegal) ++j;
            int value = j == start+Block ? 0 : original[j];
            for (j = start; j < start+Block; ++j) {
                if (original[j] != Illegal) value = original[j];
                sequence[j] = Byte(value);
            }
        }
        offsets.push_back(States);
        dictionary();
        prefix();
        const int base = int(raw.size());
        store(4,base);
        raw.resize(base+4*(offsets.size()-1));
        for (unsigned i = 1; i < offsets.size(); ++i) {
            store(base+4*(i-1),unsigned(raw.size()));
            int bits = 0;
            for (int j = offsets[i-1]; j < offsets[i]; ++j) {
                const Symbol& s = symbols[sequence[j]];
                for (int k = int(s.bits)-1; k >= 0; --k) {
                    if (!bits) { raw.push_back(0); bits = 8; }
                    raw.back() |= ((s.code >> k) & 1) << --bits;
                }
            }
        }
        raw.resize(raw.size()+3); // four-byte lookahead at the last byte
        return std::move(raw);
    }
};

} // namespace parallax::five
