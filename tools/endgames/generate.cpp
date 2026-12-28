// Write compact four-man mate curves. No reference files or downloaded data
// are needed. Check symmetry, every legal address and each transition before
// publishing a stream.
#include "solve.hpp"
#include "pawnmate.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace parallax::four {
namespace {
using Bytes = std::vector<Byte>;
using List = std::vector<int>;

void store(Bytes& b, int at, unsigned value, int n = 4) {
    for (int i = 0; i < n; ++i) b.at(at+i) = Byte(value >> (8*i));
}

// Square orders with low run entropy for each material and turn. These
// control compression only. Probe code reads the chosen order from the file.
constexpr int orders[2*Groups] = {
    1, 0, 1, 1, 4, 0, 1, 2, 4, 0,
    4, 0, 6,10, 5, 9, 1, 9, 2, 0,
    6, 2, 2, 2, 2, 2, 2, 2, 1, 0,
    1, 1, 2, 2, 4, 4, 2, 1, 2, 2,
    6, 2, 6, 1, 9, 2, 9, 2, 6, 2,
    5, 1, 6, 2, 6, 2, 6, 1, 6, 6,
};

// The retrograde solver needs both turns and the full set of rows. For
// storage, fold the extra reflections and equivalent same-side placements.
struct Layout {
    int mode;
    List ids, order, number;
    Bytes lengths;
    Layout(const Curves& curves, const std::vector<Values>& fresh, Type x, Type y, bool pair, Color side)
        : mode(orders[2*Index::material(pair,x,y)+side]), ids(64*fresh.size(),-1),
          number(curves.steps.size(),-1), lengths(fresh.size()) {
        constexpr int triangle[] = {0,8,9,16,17,18,24,25,26,27};
        List freq(curves.steps.size());
        number[0] = 0;
        int range = y == Pawn ? 48 : 64;
        for (int r = 0; r < int(fresh.size()); ++r) {
            int slot = r/64/range;
            int a = x == Pawn ? 8*(1+slot/4)+slot%4 : triangle[slot];
            int b = (y == Pawn ? 8 : 0) + r/64%range;
            for (int w = 0; w < 64; ++w) {
                if (fresh[r][side][w] == Illegal) continue;
                int id = int(curves.ids[r][side][w]);
                Diagram d{a,b,r%64,w,x,y,pair,side};
                d.reduce();
                if (d.row(0) != r || d.w != w) {
                    if (fresh.at(d.row(0))[side][d.w] == Illegal || int(curves.ids[d.row(0)][side][d.w]) != id)
                        throw std::logic_error("asymmetric four-piece curve");
                    continue;
                }
                int at = d.address(mode);
                if (ids.at(at) != -1) throw std::logic_error("duplicate four-piece address");
                ids[at] = id;
                lengths[at/64] = Byte(count(d.legal(mode/Orders)));
                ++freq[id];
                for (int k = id; number[k] < 0; k = int(curves.steps[k].previous)) number[k] = 0;
            }
        }
        // A parent deadline may be needed even if no position has that
        // deadline as its final entry. Keep draw ID 0 fixed.
        for (int i = 0; i < int(number.size()); ++i) if (number[i] >= 0) order.push_back(i);
        std::stable_sort(order.begin()+1,order.end(),[&](int a, int b) { return freq[a] > freq[b]; });
        for (int i = 0; i < int(order.size()); ++i) number[order[i]] = i;
        if (order.size() >= (1u<<21)) throw std::logic_error("four-piece dictionary overflow");
    }
    void verify(const Bytes& bytes, const Curves& curves) const {
        Stream s(bytes.data());
        for (int i = 0; i < int(order.size()); ++i) {
            const auto& p = curves.steps[order[i]];
            if (s.distance(i) != p.dtz || s.mate(i,p.remaining) != p.strength || s.mate(i,100) != p.strength ||
                (p.remaining && s.mate(i,p.remaining-1) != curves.steps[p.previous].strength))
                throw std::logic_error("four-piece deadline mismatch");
        }
        for (int i = 0; i < int(ids.size()); ++i) if (ids[i] >= 0) {
            if (i%64 >= lengths[i/64] || int(s.read(i)) != number[ids[i]])
                throw std::logic_error("four-piece encoding mismatch");
        }
    }
};

// Frequent curve IDs are literals. A rare ID is sent as a prefix for its
// bit width and all but its leading bit. It never occurs in a pattern.
constexpr int Width = 9, Rare = 1 << Width, Literals = Rare+21-Width, Capacity = 1250;
static_assert(Capacity <= Prefixes && Look+20 <= 31);
struct Symbol {
    int left = -1, right = -1, length = 1;
    int weight = 0, width = 0;
    unsigned bits = 0;
};
int symbol(int id) { return id >= 0 ? id : Rare + int(std::bit_width(unsigned(-id))) - 1 - Width; }

struct Encoder {
    std::vector<Symbol> symbols = std::vector<Symbol>(Literals);
    List input, starts;
    Bytes data;

    void prepare(const Layout& layout) {
        input.reserve(layout.ids.size());
        starts.reserve(layout.lengths.size()+1);
        for (int i = 0; i < int(layout.lengths.size()); ++i) {
            starts.push_back(int(input.size()));
            int n = layout.lengths[i];
            if (!n) continue;
            // Some legal squares in this row are represented by another
            // reflection. Reuse an adjacent ID in these unreferenced slots.
            auto row = layout.ids.begin()+i*64;
            auto first = std::find_if(row,row+n,[](int v) { return v >= 0; });
            if (first == row+n) throw std::logic_error("empty four-piece row");
            int id = layout.number[*first];
            for (int j = 0; j < n; ++j) {
                if (row[j] >= 0) id = layout.number[row[j]];
                input.push_back(id < Rare ? id : -id);
            }
        }
        starts.push_back(int(input.size()));
    }

    // Replace a batch of frequent adjacent pairs at a time, never crossing
    // a row boundary. A negative count marks a chosen replacement symbol.
    void combine() {
        List counts, keys;
        for (int pass = 0; pass < 40 && symbols.size() < Capacity; ++pass) {
            int bits = std::bit_width(unsigned(symbols.size()-1));
            counts.resize(1<<(2*bits));
            keys.clear();
            for (unsigned i = 1; i < starts.size(); ++i) {
                for (int j = starts[i-1]+1; j < starts[i]; ++j) {
                    int a = input[j-1], b = input[j];
                    if (a < 0 || b < 0) continue;
                    int k = (a<<bits) | b;
                    if (!counts[k]++) keys.push_back(k);
                }
            }
            int limit = std::min({int(keys.size()),Capacity-int(symbols.size()),96});
            if (!limit) break;
            std::partial_sort(keys.begin(),keys.begin()+limit,keys.end(),[&](int a, int b) {
                return counts[a] == counts[b] ? a < b : counts[a] > counts[b];
            });
            int keep = std::max(8,counts[keys.front()]/170);
            if (counts[keys.front()] < keep) break;
            for (int i = 0; i < limit && counts[keys[i]] >= keep; ++i) {
                int k = keys[i], a = k>>bits, b = k & ((1<<bits)-1);
                counts[k] = -int(symbols.size());
                symbols.push_back({a,b,symbols[a].length+symbols[b].length});
            }
            int last = 0, dest = 0;
            for (unsigned i = 1; i < starts.size(); ++i) {
                int end = starts[i];
                for (int j = last; j < end;) {
                    int a = input[j++];
                    if (a >= 0 && j < end && input[j] >= 0) {
                        int v = counts[(a<<bits) | input[j]];
                        if (v < 0) { a = -v; ++j; }
                    }
                    input[dest++] = a;
                }
                starts[i] = dest;
                last = end;
            }
            input.resize(dest);
            for (int k : keys) counts[k] = 0;
        }
    }

    // Package-merge gives a length-limited Huffman code. This guarantees
    // direct decoding of even the least frequent symbol in one table read.
    List codeLengths() {
        for (int id : input) ++symbols[symbol(id)].weight;
        struct Package { int weight, left, right; };
        std::vector<Package> nodes;
        List leaves, order;
        for (int i = 0; i < int(symbols.size()); ++i) if (symbols[i].weight) {
            order.push_back(i);
            leaves.push_back(int(nodes.size()));
            nodes.push_back({symbols[i].weight,i,-1});
        }
        if (leaves.size() < 2 || leaves.size() > Prefixes) throw std::logic_error("invalid alphabet");
        auto less = [&](int a, int b) { return std::pair(nodes[a].weight,a) < std::pair(nodes[b].weight,b); };
        std::sort(leaves.begin(),leaves.end(),less);
        List list = leaves;
        for (int d = 1; d < Look; ++d) {
            auto out = leaves;
            for (unsigned i = 1; i < list.size(); i += 2) {
                int a = list[i-1], b = list[i];
                out.push_back(int(nodes.size()));
                nodes.push_back({nodes[a].weight+nodes[b].weight,a,b});
            }
            std::inplace_merge(out.begin(),out.begin()+leaves.size(),out.end(),less);
            list.swap(out);
        }
        auto unpack = [&](auto& self, int k) -> void {
            const auto& p = nodes[k];
            if (p.right < 0) ++symbols[p.left].width;
            else { self(self,p.left); self(self,p.right); }
        };
        for (unsigned i = 0; i < 2*leaves.size()-2; ++i) unpack(unpack,list.at(i));
        std::stable_sort(order.begin(),order.end(),[&](int a, int b) { return symbols[a].width < symbols[b].width; });
        return order;
    }

    void append(int i) {
        if (i < Rare) { data.push_back(Byte(i)); data.push_back(Byte(i>>8)); }
        else { append(symbols[i].left); append(symbols[i].right); }
    }
    void prefixTable() {
        data.resize(16+4*Prefixes);
        int code = 0;
        for (int i : codeLengths()) {
            auto& s = symbols[i];
            int n = 1 << (Look-s.width);
            if (code%n) throw std::logic_error("unaligned prefix");
            s.bits = code/n;
            int extra = i >= Rare && i < Literals ? i-Rare+Width : 0;
            int at = extra ? Escape+extra : int(data.size());
            if (!extra) {
                if (at >= Escape) throw std::logic_error("pattern overflow");
                append(i);
            }
            unsigned entry = (unsigned(at)<<12) | (s.length<<5) | (s.width+extra);
            for (int j = 0; j < n; ++j) store(data,16+4*code++,entry);
        }
        if (code != Prefixes) throw std::logic_error("incomplete prefix table");
    }

    // Short literal patterns can share one prefix lookup. A lookahead may
    // reach beyond a row; the decoder only requests squares inside the row.
    void lookahead() {
        std::array<unsigned,Prefixes> table;
        for (int i = 0; i < Prefixes; ++i) table[i] = offset(data.data()+16+4*i);
        for (unsigned i = 0; i < Prefixes;) {
            unsigned v = table[i], width = v&31, n = (v>>5)&127;
            if ((v>>12) >= Escape || width >= Look) { ++i; continue; }
            unsigned at = unsigned(data.size());
            if (at >= Escape) break;
            while (width < Look) {
                unsigned next = table[(i<<width)&(Prefixes-1)], more = (next>>5)&127;
                if ((next>>12) >= Escape || width+(next&31) > Look || n+more > 127) break;
                if (data.size() == at) for (unsigned j = 0; j < 2*n; ++j) data.push_back(data[(v>>12)+j]);
                for (unsigned j = 0; j < 2*more; ++j) data.push_back(data[(next>>12)+j]);
                width += next&31;
                n += more;
            }
            if (data.size() == at) { ++i; continue; }
            unsigned entry = (at<<12) | (n<<5) | width;
            unsigned end = (i | ((Prefixes-1)>>width))+1;
            for (; i < end; ++i) store(data,16+4*i,entry);
        }
    }

    void dictionary(const Curves& curves, const Layout& layout) {
        int at = int(data.size());
        store(data,0,at);
        data.resize(data.size()+6*layout.order.size());
        for (int i : layout.order) {
            const Step& p = curves.steps[i];
            store(data,at,layout.number[p.previous],3);
            data[at+3] = Byte(p.remaining);
            data[at+4] = Byte(p.strength);
            data[at+5] = Byte(p.dtz);
            at += 6;
        }
    }
    void row(int index) {
        int free = 0;
        auto emit = [&](unsigned value, int n) {
            for (int i = n-1; i >= 0; --i) {
                if (!free) { data.push_back(0); free = 8; }
                data.back() |= ((value>>i)&1) << --free;
            }
        };
        for (int j = starts[index]; j < starts[index+1]; ++j) {
            int id = input[j], token = symbol(id);
            const auto& s = symbols[token];
            emit(s.bits,s.width);
            if (id < 0) emit(unsigned(-id),token-Rare+Width);
        }
    }
    void writeRows(int mode) {
        // Store one full offset and up to three one-byte relative offsets.
        // Use smaller groups for material with wide rows.
        int start = int(data.size());
        store(data,4,start);
        data[8] = 6;
        data[10] = Byte(mode);
        for (int g = 2; g >= 0; --g) {
            data[9] = Byte(g);
            int n = 1<<g, groups = int(starts.size()-1)/n;
            data.resize(start+(n+3)*groups);
            bool fits = true;
            for (int group = 0; group < groups && fits; ++group) {
                int dir = start+(n+3)*group;
                unsigned pos = unsigned(data.size());
                store(data,dir,pos);
                for (int i = 0; i < n; ++i) {
                    if (data.size()-pos > 255) { fits = false; break; }
                    if (i) data[dir+3+i] = Byte(data.size()-pos);
                    row(group*n+i);
                }
            }
            if (fits) break;
            data.resize(start);
        }
        data.resize(data.size()+3); // last 32-bit lookahead
    }
    Bytes encode(const Curves& curves, const Layout& layout) {
        prepare(layout);
        combine();
        prefixTable();
        lookahead();
        dictionary(curves,layout);
        writeRows(layout.mode);
        layout.verify(data,curves);
        return std::move(data);
    }
};

void generate(std::ostream& output, bool verbose) {
    kpk::prepareMates();
    Bytes header(Groups*2*4);
    auto write = [&](const Bytes& data) {
        output.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
        if (!output) throw std::runtime_error("cannot write endgame table");
    };
    write(header);
    for (bool pair : {false,true}) {
        Tables db(pair);
        for (int i = Queen; i >= Pawn; --i) for (int j = Queen; j >= i; --j) {
            auto x = Type(i), y = Type(j);
            auto curves = db.build(x,y);
            int group = Index::material(pair,x,y);
            if (verbose) std::cerr << (pair ? "pair " : "duel ") << letters[x] << letters[y];
            for (Color side : {White,Black}) {
                if (!pair && x == y && side == Black) continue;
                Layout layout(curves,db.material[group],x,y,pair,side);
                auto stream = Encoder().encode(curves,layout);
                if (verbose) std::cerr << ' ' << stream.size();
                store(header,4*(2*group+side),unsigned(output.tellp()));
                write(stream);
            }
            if (verbose) std::cerr << '\n';
        }
    }
    std::cerr << "Native four-piece tables: " << output.tellp() << " bytes\n";
    output.seekp(0);
    write(header);
}
} // namespace
} // namespace parallax::four

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3 || (argc == 3 && std::string_view(argv[2]) != "--verbose")) {
        std::cerr << "usage: generate-endgames output [--verbose]\n";
        return 1;
    }
    std::ofstream output(argv[1],std::ios::binary);
    if (!output) throw std::runtime_error("cannot create endgame table");
    parallax::four::generate(output,argc == 3);
    output.close();
    if (!output) throw std::runtime_error("cannot save endgame table");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
