#pragma once

#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace parallax {

using Bits = std::uint64_t;
using Piece = std::uint8_t;
enum Color : int { White, Black };
enum Type : int { Empty, Pawn, Knight, Bishop, Rook, Queen, King };
enum CastleRight { WK = 1, WQ = 2, BK = 4, BQ = 8 };
constexpr Color operator~(Color c) { return Color(c ^ 1); }
constexpr Piece piece(Color c, Type t) { return Piece(c * 8 + t); }
constexpr Type type(Piece p) { return Type(p & 7); }
constexpr Color color(Piece p) { return Color(p >> 3); }
constexpr int rankOf(int s) { return s >> 3; }
constexpr int fileOf(int s) { return s & 7; }
constexpr int relative(Color c, int s) { return s ^ (56 * c); }
constexpr Bits bit(int s) { return Bits(1) << s; }
constexpr Bits FileA = 0x0101010101010101ULL, FileH = FileA << 7;
constexpr Bits Rank1 = 0xff, Rank8 = Rank1 << 56;
constexpr int NoSquare = 64;
constexpr int value[] = {0, 100, 320, 335, 510, 960, 20000};
constexpr char letters[] = " PNBRQK  pnbrqk";
inline int first(Bits b) { assert(b); return std::countr_zero(b); }
inline int pop(Bits& b) { int sq = first(b); b &= b - 1; return sq; }
inline int count(Bits b) { return std::popcount(b); }
inline bool multiple(Bits b) { return b & (b - 1); }
inline Bits pawnAttacks(Color c, Bits b) {
    return c == White ? ((b & ~FileA) << 7) | ((b & ~FileH) << 9)
                      : ((b & ~FileH) >> 7) | ((b & ~FileA) >> 9);
}

// Squares are numbered a1=0 ... h8=63. A zero move is reserved for null / no move.
struct Move {
    enum Flag : std::uint16_t { Normal, Castle, EnPassant, PromoteN, PromoteB, PromoteR, PromoteQ };
    // Value-initialize sentinels (Move{}). Trivial default construction lets
    // move generators fill only the valid prefix of a large scratch buffer.
    std::uint16_t raw;
    constexpr Move() = default;
    constexpr Move(int from, int to, Flag f = Normal) : raw(from | (to << 6) | (f << 12)) {}
    constexpr int from() const { return raw & 63; }
    constexpr int to() const { return (raw >> 6) & 63; }
    constexpr Flag flag() const { return Flag(raw >> 12); }
    constexpr Type promo() const { return flag() >= PromoteN ? Type(flag() - PromoteN + Knight) : Empty; }
    constexpr explicit operator bool() const { return raw != 0; }
    constexpr bool operator==(const Move& m) const = default;
    std::string uci() const;
};

struct MoveList {
    // The most legal moves in a reachable chess position is below 256.
    Move list[256];
    int n = 0;
    void add(Move m) { assert(n < 256); list[n++] = m; }
    Move operator[](int i) const { return list[i]; }
    const Move* begin() const { return list; }
    const Move* end() const { return list + n; }
    bool contains(Move m) const;
};

struct Geometry {
    Bits knight[64]{}, king[64]{}, pawn[2][64]{};
    Bits line[64][4]{}, between[64][64]{}, through[64][64]{};
    int rights[64]{};
    Geometry();
};
extern const Geometry geo;

// On one axis, borrow from the first blocker above the origin down to the
// last blocker below it. XOR isolates that interval including both blockers.
inline Bits axisAttacks(Bits axis, Bits below, Bits occ) {
    Bits blockers = axis & occ, hi = blockers & ~below;
    Bits lo = std::bit_floor((blockers & below) | 1);
    return axis & (hi ^ (hi - lo));
}
inline Bits rookAttacks(int s, Bits occ) {
    return axisAttacks(geo.line[s][0], bit(s) - 1, occ) |
           axisAttacks(geo.line[s][1], bit(s) - 1, occ);
}
inline Bits bishopAttacks(int s, Bits occ) {
    return axisAttacks(geo.line[s][2], bit(s) - 1, occ) |
           axisAttacks(geo.line[s][3], bit(s) - 1, occ);
}
inline Bits attacks(Type t, int s, Bits occ, Color c) {
    switch (t) {
        case Pawn: return geo.pawn[c][s];
        case Knight: return geo.knight[s];
        case Bishop: return bishopAttacks(s, occ);
        case Rook: return rookAttacks(s, occ);
        case Queen: return bishopAttacks(s, occ) | rookAttacks(s, occ);
        case King: return geo.king[s];
        default: return 0;
    }
}

inline constexpr auto StartFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
std::string squareName(int s);
int square(std::string_view s);

// Positions use copy/make. The parent remains untouched even when a search
// is interrupted in the middle of a line. All fields are trivially copyable.
struct Position {
    Bits byColor[2]{};
    Bits byType[7]{};
    Bits key = 0, pawnKey = 0;
    Piece board[64]{};
    Color turn = White;
    int ep = NoSquare, rights = 0, halfmove = 0, fullmove = 1;
    int material = 0, population = 0;

    Bits occupied() const { return byColor[0] | byColor[1]; }
    Bits pieces(Color c, Type t) const { return byColor[c] & byType[t]; }
    Bits nonPawns(Color c) const { return byColor[c] & ~(byType[Pawn] | byType[King]); }
    int king(Color c) const { return first(pieces(c, King)); }
    Type victim(Move m) const { return m.flag() == Move::EnPassant ? Pawn : type(board[m.to()]); }
    bool tactical(Move m) const { return board[m.to()] || m.flag() >= Move::EnPassant; }
    Bits attackers(int s, Color by, Bits occ) const;
    bool attacked(int s, Color by, Bits occ) const;
    Bits checkers() const { return attackers(king(turn), ~turn, occupied()); }
    bool check() const { return attacked(king(turn), ~turn, occupied()); }
    Bits epSources() const;
    // Keep a reversible diagram in the same eight-byte history slot when
    // the native mate solver may need to inspect an earlier position.
    Bits repetitionKey() const { return population <= 4 ? smallKey() : key; }
    static Position fromSmallKey(Bits code);
    bool threefold(std::span<const Bits> previous) const;
    bool insufficient() const;
    bool wrongBishopDraw() const;
    void generate(MoveList& out, bool tacticalOnly = false) const;
    void generate(MoveList& out, bool tacticalOnly, Bits checks) const;
    bool legal(Move m) const;
    bool hasMove() const;
    bool hasMove(Bits checks) const;
    // A speculative hash for memory prefetch only. Special moves, castling
    // rights and en passant keys are deliberately left to play().
    Bits prefetchKey(Move m) const;
    void play(Move m);
    void pass();
    Position after(Move m) const { Position p = *this; p.play(m); return p; }
    int see(Move m) const;
    bool seeAtLeast(Move m, int threshold) const;

    static Position parse(std::string_view fen);
    std::string fen() const;
    Move parseUci(std::string_view text) const;
    Move parseSan(std::string_view text) const;
    std::string san(Move m) const;

private:
    template<bool Tactical, bool Any> bool generateImpl(MoveList& out, Bits checks) const;
    void put(int s, Piece p);
    void remove(int s);
    Bits epKey() const;
    Bits smallKey() const;
};

struct Game {
    Position pos;
    std::vector<Bits> keys; // repetitionKey(), including the current position
    Move last{};
    explicit Game(Position p = Position::parse(StartFen)) : pos(p), keys{p.repetitionKey()} {}
    void push(Move m) { pos.play(m); keys.push_back(pos.repetitionKey()); last = m; }
    bool threefold() const { return pos.threefold(std::span<const Bits>(keys).first(keys.size()-1)); }
    std::string outcome() const;
};

// All ordinary checks can be classified before playing the move. A direct
// check has a destination on an attack ray from the defending king. For a
// discovered check the mover is the unique blocker and leaves that ray.
struct CheckMap {
    Bits direct[7];
    Bits blockers = 0;
    int king;
    explicit CheckMap(const Position& p);
    bool gives(const Position& p, Move m) const {
        if (m.flag() != Move::Normal) return p.after(m).check();
        return (bit(m.to()) & direct[type(p.board[m.from()])]) ||
               ((blockers & bit(m.from())) && !(geo.through[king][m.from()] & bit(m.to())));
    }
};

std::uint64_t perft(const Position& p, int depth);

} // namespace parallax
