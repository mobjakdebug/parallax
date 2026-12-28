// Solve KR+X against KR for each promotion piece and for X = pawn. Captures
// use the four-piece image. All other transitions stay in this graph, so
// neither generation nor play needs any externally supplied tablebase.
#include "fivepack.hpp"

#include <ctime>
#include <fstream>
#include <iostream>

namespace parallax::five {
namespace {

extern "C" const Byte parallax_four[];
using endgame::symmetry;
constexpr int Rows = 64*64*64;
int row(int k, int b, int c) { return (k*64+b)*64+c; }
int view(int k, int a, int b, int c) {
    const auto& s = symmetry(k);
    return s.index*Rows+row(s.map[a],s.map[b],s.map[c]);
}
double seconds() { return double(std::clock())/CLOCKS_PER_SEC; }

// Each bit represents one square of Black's king. On a legal square,
// escape means the mover has not yet been proved to win. Initially all
// such squares are open. Wins clear escape; losses set the second mask.
struct Plane {
    Bits escape = 0, loss = 0;
    void add(Plane p) { escape |= p.escape; loss |= p.loss; }
    Plane restore(const endgame::Symmetry& s) const { return {s.restore(escape),s.restore(loss)}; }
};
using Planes = std::vector<Plane>;

// White has king k, extra piece x on a and rook b. Black has rook c and
// the variable king. All move masks below consider its 64 squares at once.
struct Pieces {
    int a, b, c, k;
    Type x;
    Bits occ;
    Pieces(Type t, int unit, int r, int d, int king)
        : a(unit), b(r), c(d), k(king), x(t), occ(bit(a)|bit(b)|bit(c)|bit(k)) {}
    Bits validBlack(Bits occupied) const {
        if ((geo.line[c][0]|geo.line[c][1]) & bit(k)) {
            const Bits between = geo.between[c][k];
            if (!(between & occupied)) return between;
        }
        return ~Bits(0);
    }
    Bits attacksA(Bits occupied) const { return attacks(x,a,occupied,White); }
    Bits legal(Color side) const {
        if (count(occ) != 4) return 0;
        const Bits free = ~(occ|geo.king[k]);
        return side == Black ? free & validBlack(occ) : free & ~(attacksA(occ)|rookAttacks(b,occ));
    }
};

// Expand the possible capture exits. After a capture by White both men are
// on the same side. After a capture by Black the remaining pieces oppose
// each other, and the last move must have left Black's king safe.
struct Four {
    static Plane line(Type x, bool pair, int a, int b, int k) {
        Plane result;
        const Bits occupied = bit(k) | bit(a) | bit(b);
        Bits open = ~(occupied | geo.king[k]);
        if (!pair) open &= ~attacks(x,a,occupied,White);
        const Type first = std::min(x,Rook), last = std::max(x,Rook);
        const Color turn = pair || x == Queen ? Black : White;
        const int slot = 2*four::Index::material(pair,first,last) + turn;
        const four::Stream reader(parallax_four+offset(parallax_four+4*slot));
        while (open) {
            int w = pop(open);
            four::Diagram d{a,b,k,w,first,last,pair,turn};
            if (x == Queen) {
                std::swap(d.a,d.b);
                if (!pair) std::swap(d.k,d.w);
            }
            d.reduce();
            const int distance = reader.distance(reader.read(d.address(reader.mode)));
            if (distance <= 0) result.escape |= bit(w);
            if (distance < 0) result.loss |= bit(w);
        }
        return result;
    }
    static Planes fill(Type x, bool pair) {
        Planes planes(Rows);
        for (int a = x == Pawn ? 8 : 0; a < 64; ++a) {
            if (x == Pawn && a >= 56 && !pair) break;
            for (int b = 0; b < 64; ++b) for (int k = 0; k < 64; ++k) {
                if (a == b || a == k || b == k) continue;
                auto& dest = planes[row(k,a,b)];
                if (x == Pawn && a >= 56) {
                    // Capture and promote. White chooses the best outcome.
                    for (Type t : {Queen,Rook,Bishop,Knight}) dest.add(line(t,true,a,b,k));
                } else dest = line(x,pair,a,b,k);
            }
        }
        return planes;
    }
};

// Zeroing moves need only the outcome of their destinations, because the
// 50-move clock has just been reset. Mark whether any is legal, avoids a
// loss, or wins. Other moves will be evaluated one ply at a time.
struct Exits {
    Bits legal = 0, safe = 0, win = 0;
    void add(Bits states, Plane child) {
        legal |= states;
        safe |= states & child.escape;
        win |= states & child.loss;
    }
    void kingCapture(int target, Bits states, Plane child) {
        states &= geo.king[target];
        legal |= states;
        if (child.escape & bit(target)) safe |= states;
        if (child.loss & bit(target)) win |= states;
    }
};
struct Captures {
    Planes pair, enemy;
    const Planes& equal;
    Captures(Type x, const Planes& rooks) : pair(Four::fill(x,true)), enemy(Four::fill(x,false)), equal(rooks) {}
    void visit(const Pieces& p, Bits white, Bits black, Exits& us, Exits& them) const {
        const auto [a,b,c,k,x,occ] = p;
        const Bits fromA = p.attacksA(occ), fromB = rookAttacks(b,occ);
        if (geo.king[k] & bit(c)) us.add(white & ~geo.king[c],pair[row(c,a,b)]);
        if (fromA & bit(c)) us.add(white,pair[row(k,c,b)]);
        if (fromB & bit(c)) us.add(white,pair[row(k,a,c)]);
        if (!((geo.king[k]|fromB) & bit(a))) them.kingCapture(a,black,equal[row(k,b,c)]);
        if (!((geo.king[k]|fromA) & bit(b))) them.kingCapture(b,black,enemy[row(k,a,c)]);
        const Bits fromC = rookAttacks(c,occ);
        if (fromC & bit(a)) them.add(black & ~geo.between[c][a] & ~rookAttacks(b,occ^bit(c)),equal[row(k,b,a)]);
        if (fromC & bit(b)) them.add(black & ~geo.between[c][b] & ~p.attacksA(occ^bit(c)),enemy[row(k,a,b)]);
    }
};

// With a pawn, one layer fixes its square. Without one the graph connects
// all ten king frames, and only White's king moves can change frames.
template<bool HasPawn>
struct Layer {
    static constexpr int N = HasPawn ? Rows : 10*Rows;
    Type x;
    int pawn;
    Planes now[2] = {Planes(N),Planes(N)}, temp = Planes(N);
    std::vector<Bits> force[2] = {std::vector<Bits>(N),std::vector<Bits>(N)};
    Distances output;
    Layer(Type t, int sq) : x(t), pawn(sq), output(64*N,Illegal) {}
    Pieces pieces(int i) const {
        const int k = HasPawn ? i >> 12 : Kings[i >> 18];
        return {x,HasPawn ? pawn : (i >> 12)&63,(i >> 6)&63,i&63,k};
    }
    void record(Color side, int i, Bits mask, int d) {
        if (side != stored(x)) return;
        while (mask) output[i*64+pop(mask)] = std::int8_t(d);
    }
    Plane reachWhite(const Pieces& p, int i) const {
        const auto& next = now[Black];
        Plane moves;
        Bits dest = geo.king[p.k] & ~p.occ;
        if constexpr (HasPawn) {
            const int idx = i & 4095;
            while (dest) moves.add(next[idx+4096*pop(dest)]);
        } else {
            while (dest) {
                const int k = pop(dest);
                moves.add(next[view(k,p.a,p.b,p.c)].restore(symmetry(k)));
            }
            dest = p.attacksA(p.occ) & ~p.occ;
            const int idx = i & ~(63*4096);
            while (dest) moves.add(next[idx+4096*pop(dest)]);
        }
        dest = rookAttacks(p.b,p.occ) & ~p.occ;
        const int idx = i & ~(63*64);
        while (dest) moves.add(next[idx+64*pop(dest)]);
        return moves;
    }
    Plane reachBlack(const Pieces& p, int i) const {
        const auto& next = now[White];
        Plane moves{endgame::expand(next[i].escape),endgame::expand(next[i].loss)};
        Bits dest = rookAttacks(p.c,p.occ) & ~p.occ;
        while (dest) {
            const int c = pop(dest);
            const auto child = next[(i & ~63)+c];
            const Bits free = ~geo.between[p.c][c];
            moves.escape |= child.escape & free;
            moves.loss |= child.loss & free;
        }
        return moves;
    }
    void initialize(const Captures& captures, const Planes& next, const Planes& two) {
        for (int i = 0; i < N; ++i) {
            const Pieces p = pieces(i);
            for (Color c : {White,Black}) {
                const Bits legal = p.legal(c);
                now[c][i].escape = legal;
                record(c,i,legal,0);
            }
        }
        for (int i = 0; i < N; ++i) {
            const Bits white = now[White][i].escape, black = now[Black][i].escape;
            if (!(white|black)) continue;
            const Pieces p = pieces(i);
            Exits take[2];
            captures.visit(p,white,black,take[White],take[Black]);
            if constexpr (HasPawn) {
                Bits allowed = white;
                for (int d = 1; d <= (pawn < 16 ? 2 : 1); ++d) {
                    const int to = pawn+d*8;
                    if (p.occ & bit(to)) break;
                    allowed &= ~bit(to);
                    take[White].add(allowed & p.validBlack(p.occ^bit(pawn)^bit(to)),(d == 1 ? next : two)[i]);
                }
            }
            for (Color c : {White,Black}) {
                const Bits legal = now[c][i].escape;
                const Bits mobile = take[c].legal | (c == White ? reachWhite(p,i) : reachBlack(p,i)).escape;
                const Bits mate = legal & ~mobile & ~now[~c][i].escape;
                now[c][i].loss = mate;
                record(c,i,mate,Mated);
                force[c][i] = mobile & ~take[c].safe;
            }
            // Save both immediate wins in the spare buffer. Mobility needs
            // access to the complete set of legal successors first.
            temp[i] = {take[White].win,take[Black].win};
        }
    }
    // Both colors must see the previous distance. Write White's update to a
    // spare buffer, then update Black in place before exchanging the buffers.
    template<Color C>
    int advance(int d, const std::vector<Bits>& immediate) {
        const auto& here = now[C];
        auto& successor = C == White ? temp : now[Black];
        int changed = 0;
        for (int i = 0; i < N; ++i) {
            auto q = here[i];
            const Bits open = q.escape & ~q.loss;
            if (!open) {
                if constexpr (C == White) successor[i] = q;
                continue;
            }
            const auto p = pieces(i);
            auto moves = C == White ? reachWhite(p,i) : reachBlack(p,i);
            if (d == 1) moves.loss |= C == White ? temp[i].escape : immediate[i];
            const Bits win = open & moves.loss, lose = open & force[C][i] & ~moves.escape;
            if (win|lose) {
                if (win & lose) throw std::runtime_error("contradictory successors");
                q.escape &= ~win;
                q.loss |= lose;
                record(C,i,win,d);
                record(C,i,lose,-d);
                ++changed;
            }
            successor[i] = q;
        }
        return changed;
    }
    void solve(const Captures& captures, const Planes& next = {}, const Planes& two = {}) {
        const double start = seconds();
        initialize(captures,next,two);
        std::vector<Bits> immediate(N);
        for (int i = 0; i < N; ++i) immediate[i] = temp[i].loss;
        int d = 1;
        for (; d <= 100; ++d) {
            int changed = advance<White>(d,immediate);
            changed += advance<Black>(d,immediate);
            temp.swap(now[White]);
            if (d == 1) std::vector<Bits>{}.swap(immediate);
            if (!changed) break;
        }
        std::cout << letters[x] << "R vs R " << (HasPawn ? squareName(pawn) : "all")
                  << ", max distance " << d-1 << ", CPU " << seconds()-start << " s\n" << std::flush;
    }
};

using Image = std::array<Bytes,Streams>;

void encode(const Distances& values, Type x, int frame, Image& image) {
    const auto* src = values.data() + (x == Pawn ? 0 : frame*States);
    Distances out(States,Illegal);
    for (int i = 0; i < States; ++i) {
        if (src[i] == Illegal) continue;
        int a = i >> 18, b = (i >> 12)&63, c = (i >> 6)&63, w = i&63;
        if (x != Pawn) reduce(x,Kings[frame],a,b,c,w);
        const int canonical = ((a*64+b)*64+c)*64+w;
        if (src[canonical] != src[i]) throw std::runtime_error("inconsistent symmetry");
        if (canonical == i) out[location(a,b,c,w,stored(x))] = src[i];
    }
    // Extend equal runs into unreachable squares to shorten the dictionary.
    for (int len = 2; len <= MaxLength; len *= 2) for (int i = 0; i < States; i += len) {
        int value = Illegal;
        for (int j = i; j < i+len; ++j) if (out[j] != Illegal) {
            if (value != Illegal && value != out[j]) { value = Illegal; break; }
            value = out[j];
        }
        if (value != Illegal) std::fill_n(out.begin()+i,len,std::int8_t(value));
    }
    auto& slot = image[stream(x,frame)];
    slot = Encoder().pack(out);
    const Reader reader(slot.data());
    for (int i = 0; i < States; ++i) if (out[i] != Illegal && reader.read(i) != out[i])
        throw std::runtime_error("five-piece distance did not round-trip");
}

void build(Image& image) {
    const auto equal = Four::fill(Rook,false);
    std::array<Planes,4> landing;
    for (auto& plane : landing) plane.resize(Rows);
    // A promotion resets the clock. Retain the best outcome for White on
    // each landing square, then discard the full pawnless solution.
    for (Type x : {Knight,Bishop,Rook,Queen}) {
        Distances values;
        {
            Captures captures(x,equal);
            Layer<false> layer(x,0);
            layer.solve(captures);
            for (int f = 0; f < 4; ++f) for (int i = 0; i < Rows; ++i) {
                const int k = i >> 12;
                auto idx = view(k,56+f,(i >> 6)&63,i&63);
                landing[f][i].add(layer.now[Black][idx].restore(symmetry(k)));
            }
            values = std::move(layer.output);
        }
        for (int frame = 0; frame < 10; ++frame) encode(values,x,frame,image);
    }
    // Without a capture the pawn stays on its file. Retain two ranks for
    // the initial double step; every other push needs only the next rank.
    Captures captures(Pawn,equal);
    for (int f = 0; f < 4; ++f) {
        Planes next = std::move(landing[f]), two;
        for (int a = 48+f; a >= 8; a -= 8) {
            Layer<true> layer(Pawn,a);
            layer.solve(captures,next,two);
            encode(layer.output,Pawn,4*(rankOf(a)-1)+f,image);
            two = std::move(next);
            next = std::move(layer.now[Black]);
        }
    }
}

void generate(const char* path) {
    Image image;
    build(image);
    Bytes directory(4*Streams);
    std::size_t start = directory.size();
    for (int i = 0; i < Streams; ++i) {
        if (image[i].empty()) throw std::runtime_error("missing five-piece stream");
        if (start > UINT32_MAX) throw std::runtime_error("five-piece image too large");
        for (int j = 0; j < 4; ++j) directory[4*i+j] = Byte(start >> (8*j));
        start += image[i].size();
    }
    std::ofstream file(path,std::ios::binary);
    auto write = [&](const Bytes& b) { file.write(reinterpret_cast<const char*>(b.data()),std::streamsize(b.size())); };
    write(directory);
    for (const auto& data : image) write(data);
    file.close();
    if (!file) throw std::runtime_error("cannot write five-piece image");
    std::cout << start << " bytes, " << seconds() << " CPU seconds\n";
}

} // namespace
} // namespace parallax::five

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("usage: generate-five OUTPUT");
    parallax::five::generate(argv[1]);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
