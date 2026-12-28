#include "board.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace parallax {
namespace {

struct Zobrist {
    Bits psq[16][64]{}, castle[16]{}, file[8]{}, side;
    constexpr Zobrist() {
        Bits x = 0xa3461b19dbca087fULL;
        auto next = [&]() {
            Bits z = (x += 0x9e3779b97f4a7c15ULL);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            return z ^ (z >> 31);
        };
        for (auto& row : psq) for (auto& key : row) key = next();
        for (auto& key : psq[Empty]) key = 0;
        for (auto& key : castle) key = next();
        for (auto& key : file) key = next();
        side = next();
    }
};
constexpr Zobrist zob;

int parseClock(std::string_view text, int low) {
    int v = 0;
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || end != text.data() + text.size() || v < low || v > 100000000)
        throw std::invalid_argument("invalid FEN clock");
    return v;
}

} // namespace

Geometry::Geometry() {
    for (int s = 0; s < 64; ++s) {
        rights[s] = 15;
        pawn[White][s] = pawnAttacks(White, bit(s));
        pawn[Black][s] = pawnAttacks(Black, bit(s));
        for (int t = 0; t < 64; ++t) {
            if (s == t) continue;
            int x = fileOf(t) - fileOf(s), y = rankOf(t) - rankOf(s);
            int d = std::max(std::abs(x), std::abs(y));
            if (d == 1) king[s] |= bit(t);
            if (x*x + y*y == 5) knight[s] |= bit(t);
            if (!x || !y || std::abs(x) == std::abs(y)) {
                int axis = !y ? 0 : !x ? 1 : (x == y ? 2 : 3);
                line[s][axis] |= bit(t);
                for (int k = 1; k < d; ++k) between[s][t] |= bit(s + k * ((t - s) / d));
            }
        }
        for (Bits axis : line[s]) {
            Bits targets = axis;
            while (targets) through[s][pop(targets)] = axis | bit(s);
        }
    }
    rights[4] &= ~(WK | WQ); rights[60] &= ~(BK | BQ);
    rights[0] &= ~WQ; rights[7] &= ~WK; rights[56] &= ~BQ; rights[63] &= ~BK;
}
const Geometry geo;

int square(std::string_view s) {
    if (s.size() != 2 || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return NoSquare;
    return s[0] - 'a' + 8 * (s[1] - '1');
}

std::string squareName(int s) {
    if (s == NoSquare) return "-";
    return {char('a' + fileOf(s)), char('1' + rankOf(s))};
}

std::string Move::uci() const {
    if (!raw) return "0000";
    auto text = squareName(from()) + squareName(to());
    if (promo()) text += letters[piece(Black, promo())];
    return text;
}

bool MoveList::contains(Move m) const { return std::find(begin(), end(), m) != end(); }

void Position::put(int s, Piece p) {
    assert(p && !board[s]);
    material += color(p) == White ? value[type(p)] : -value[type(p)];
    ++population;
    board[s] = p;
    byColor[color(p)] |= bit(s);
    byType[type(p)] |= bit(s);
    key ^= zob.psq[p][s];
    if (type(p) == Pawn) pawnKey ^= zob.psq[p][s];
}

void Position::remove(int s) {
    Piece p = board[s];
    assert(p);
    material -= color(p) == White ? value[type(p)] : -value[type(p)];
    --population;
    board[s] = 0;
    byColor[color(p)] ^= bit(s);
    byType[type(p)] ^= bit(s);
    key ^= zob.psq[p][s];
    if (type(p) == Pawn) pawnKey ^= zob.psq[p][s];
}

Bits Position::attackers(int s, Color by, Bits occ) const {
    Bits attackers = (geo.knight[s] & byType[Knight]) | (geo.king[s] & byType[King]) |
                     (geo.pawn[~by][s] & byType[Pawn]) |
                     (bishopAttacks(s, occ) & (byType[Bishop] | byType[Queen])) |
                     (rookAttacks(s, occ) & (byType[Rook] | byType[Queen]));
    return attackers & byColor[by] & occ;
}

bool Position::attacked(int s, Color by, Bits occ) const {
    Bits enemy = byColor[by] & occ;
    return (enemy & ((geo.knight[s] & byType[Knight]) | (geo.king[s] & byType[King]) |
                     (geo.pawn[~by][s] & byType[Pawn]))) ||
           (bishopAttacks(s, occ) & enemy & (byType[Bishop] | byType[Queen])) ||
           (rookAttacks(s, occ) & enemy & (byType[Rook] | byType[Queen]));
}

Bits Position::epSources() const {
    if (ep == NoSquare) return 0;
    Bits pawns = geo.pawn[~turn][ep] & pieces(turn, Pawn), legal = 0;
    while (pawns) {
        int s = pop(pawns);
        Bits occ = occupied() ^ bit(s) ^ bit(ep ^ 8) ^ bit(ep);
        if (!attacked(king(turn), ~turn, occ)) legal |= bit(s);
    }
    return legal;
}

// FEN may name an ep square after every double push. Only a legal ep
// capture changes the set of moves (and therefore the repetition key).
Bits Position::epKey() const { return ep != NoSquare && epSources() ? zob.file[fileOf(ep)] : 0; }

// Four 10-bit (piece, square) pairs in square order, plus the turn,
// castling rights and a legally usable en-passant square. A piece code
// is never zero, so a shorter diagram needs no separate length field.
Bits Position::smallKey() const {
    assert(population <= 4);
    Bits pieces = 0;
    for (Bits all = occupied(); all;) {
        int s = pop(all);
        pieces = (pieces << 10) | (board[s] << 6) | s;
    }
    int target = ep != NoSquare && epSources() ? ep : NoSquare;
    return (pieces << 12) | (target << 5) | (rights << 1) | turn;
}

Position Position::fromSmallKey(Bits code) {
    Position p;
    p.turn = Color(code & 1);
    p.rights = (code >> 1) & 15;
    p.ep = (code >> 5) & 127;
    for (code >>= 12; code; code >>= 10) p.put(code & 63, (code >> 6) & 15);
    p.key ^= zob.castle[p.rights] ^ p.epKey() ^ (p.turn == Black ? zob.side : 0);
    return p;
}

Bits Position::prefetchKey(Move m) const {
    const int a = m.from(), b = m.to();
    const auto* row = zob.psq[board[a]];
    return key ^ zob.side ^ row[a] ^ row[b] ^ zob.psq[board[b]][b];
}

void Position::play(Move m) {
    const int from = m.from(), to = m.to();
    Piece p = board[from];
    assert(p && color(p) == turn && type(board[to]) != King);
    halfmove = type(p) == Pawn || board[to] ? 0 : halfmove + 1;
    fullmove += turn;
    key ^= zob.side ^ epKey();
    if (rights) {
        int after = rights & geo.rights[from] & geo.rights[to];
        key ^= zob.castle[rights] ^ zob.castle[after];
        rights = after;
    }
    ep = NoSquare;
    if (board[to]) remove(to);
    if (m.flag() == Move::EnPassant) remove(to ^ 8);
    if (m.flag() == Move::Castle) {
        int base = from - 4;
        remove(base + (to > from ? 7 : 0));
        put((from + to) / 2, piece(turn, Rook));
    }
    if (m.promo()) {
        remove(from);
        put(to, piece(turn, m.promo()));
    } else {
        // Moving a piece changes neither material nor population.
        Bits change = bit(from) | bit(to);
        byColor[turn] ^= change;
        byType[type(p)] ^= change;
        board[from] = Empty;
        board[to] = p;
        Bits delta = zob.psq[p][from] ^ zob.psq[p][to];
        key ^= delta;
        if (type(p) == Pawn) pawnKey ^= delta;
    }
    if (type(p) == Pawn && (from ^ to) == 16) ep = (from + to) / 2;
    turn = ~turn;
    key ^= epKey();
}

void Position::pass() {
    key ^= zob.side ^ epKey();
    ep = NoSquare;
    turn = ~turn;
}

bool Position::insufficient() const {
    if (byType[Pawn] | byType[Rook] | byType[Queen]) return false;
    if (!multiple(byType[Bishop] | byType[Knight])) return true;
    constexpr Bits dark = 0xaa55aa55aa55aa55ULL;
    return !byType[Knight] && (!(byType[Bishop] & dark) || !(byType[Bishop] & ~dark));
}

// A defended corner on the wrong color cannot be driven clear by a bishop
// and a rook pawn. This is a theoretical draw, not insufficient material:
// the defender can still make a losing move, so keep it out of Game::outcome.
bool Position::wrongBishopDraw() const {
    if (population != 4 || !byType[Pawn] || !byType[Bishop]) return false;
    int pawn = first(byType[Pawn]), bishop = first(byType[Bishop]);
    Color strong = color(board[pawn]);
    if (color(board[bishop]) != strong || !(bit(pawn) & (FileA | FileH))) return false;
    int corner = relative(strong,56+fileOf(pawn));
    if (((fileOf(corner)+rankOf(corner)+fileOf(bishop)+rankOf(bishop)) & 1) == 0) return false;
    int weak = king(~strong);
    return weak == corner || (turn != strong && (geo.king[corner] & bit(weak)) &&
                                                 !(geo.king[corner] & bit(king(strong))));
}

template<bool Tactical, bool Any>
bool Position::generateImpl(MoveList& out, Bits checks) const {
    auto emit = [&](Move m) {
        if constexpr (!Any) out.add(m);
        return Any;
    };
    const Color us = turn, them = ~us;
    const int k = king(us);
    const Bits ours = byColor[us], theirs = byColor[them], occ = ours | theirs;
    const bool noisy = Tactical && !checks;
    const Bits targets = noisy ? theirs : ~ours;
    Bits dest = geo.king[k] & targets;
    while (dest) {
        int to = pop(dest);
        if (!attacked(to, them, occ ^ bit(k)) && emit(Move(k, to))) return true;
    }
    if (multiple(checks)) return false;
    if (!Tactical && !checks && rights) {
        const int base = 56 * us;
        if ((rights & (WK << (2 * us))) && !(occ & (Bits(0x60) << base)) &&
            !attacked(k + 1, them, occ) && !attacked(k + 2, them, occ) &&
            emit(Move(k, k + 2, Move::Castle))) return true;
        if ((rights & (WQ << (2 * us))) && !(occ & (Bits(0x0e) << base)) &&
            !attacked(k - 1, them, occ) && !attacked(k - 2, them, occ) &&
            emit(Move(k, k - 2, Move::Castle))) return true;
    }

    if (ep != NoSquare) {
        Bits epPawns = epSources();
        while (epPawns) if (emit(Move(pop(epPawns), ep, Move::EnPassant))) return true;
    }
    Bits block = checks ? checks | geo.between[k][first(checks)] : ~Bits(0);
    // Only a unique blocker on a king ray can be pinned. Test all aligned
    // sliders against the same occupancy, without a second attack scan.
    const auto& rays = geo.line[k];
    Bits snipers = theirs & (((rays[0] | rays[1]) & (byType[Rook] | byType[Queen])) |
                             ((rays[2] | rays[3]) & (byType[Bishop] | byType[Queen])));
    Bits pinned = 0;
    while (snipers) {
        Bits blockers = geo.between[k][pop(snipers)] & occ;
        if (!multiple(blockers)) pinned |= blockers & ours;
    }
    const int step = us == White ? 8 : -8;
    Bits pawns = pieces(us, Pawn);
    if (noisy) pawns &= pawnAttacks(them, theirs) | (us == White ? Rank8 >> 8 : Rank1 << 8);
    while (pawns) {
        int from = pop(pawns), to = from + step;
        Bits ok = (pinned & bit(from)) ? block & geo.through[k][from] : block;
        Bits moves = geo.pawn[us][from] & theirs;
        if (!board[to] && (!noisy || (bit(to) & (Rank8 | Rank1)))) {
            moves |= bit(to);
            if (rankOf(relative(us, from)) == 1 && !board[to + step]) moves |= bit(to + step);
        }
        moves &= ok;
        while (moves) {
            int sq = pop(moves);
            if (bit(sq) & (Rank8 | Rank1)) {
                for (int f = Move::PromoteQ; f >= Move::PromoteN; --f)
                    if (emit(Move(from, sq, Move::Flag(f)))) return true;
            } else if (emit(Move(from, sq))) return true;
        }
    }
    for (Type t : {Knight, Bishop, Rook, Queen}) {
        Bits piecesLeft = pieces(us, t);
        if (t == Knight) piecesLeft &= ~pinned;
        while (piecesLeft) {
            int from = pop(piecesLeft);
            Bits moves = attacks(t, from, occ, us) & targets & block;
            if (pinned & bit(from)) moves &= geo.through[k][from];
            while (moves) if (emit(Move(from, pop(moves)))) return true;
        }
    }
    return false;
}

void Position::generate(MoveList& out, bool tacticalOnly) const {
    generate(out, tacticalOnly, checkers());
}

void Position::generate(MoveList& out, bool tacticalOnly, Bits checks) const {
    out.n = 0;
    if (tacticalOnly) generateImpl<true, false>(out, checks);
    else generateImpl<false, false>(out, checks);
}

// Check one candidate without forming a list of all its alternatives. This
// also accepts raw 16-bit input from a corpus, so verify flags before using
// them as an index. The en passant and castling paths use the generator's
// special rules rather than approximating them with ordinary king safety.
bool Position::legal(Move m) const {
    const int from = m.from(), to = m.to();
    const Piece pc = board[from];
    if (!pc || color(pc) != turn || (byColor[turn] & bit(to)) || type(board[to]) == King ||
        m.flag() > Move::PromoteQ) return false;
    if (m.flag() == Move::EnPassant) return to == ep && (epSources() & bit(from));
    if (m.flag() == Move::Castle) {
        if (type(pc) != King || !rights) return false;
        MoveList moves;
        generate(moves);
        return moves.contains(m);
    }
    if (type(pc) == Pawn) {
        if (bool(m.promo()) != bool(bit(to) & (Rank1 | Rank8))) return false;
        if (board[to]) {
            if (!(geo.pawn[turn][from] & bit(to))) return false;
        } else {
            int step = turn == White ? 8 : -8;
            if (to != from + step && (to != from + 2*step || rankOf(relative(turn,from)) != 1 ||
                                      board[from + step])) return false;
        }
    } else if (m.promo() || !(attacks(type(pc),from,occupied(),turn) & bit(to))) return false;
    const Bits occ = (occupied() ^ bit(from)) | bit(to);
    if (type(pc) == King) return !attacked(to, ~turn, occ);
    // A captured piece still appears in the original type and color sets.
    // Keep its square occupied by the mover, but remove it as an attacker.
    return !(attackers(king(turn),~turn,occ) & ~bit(to));
}

bool Position::hasMove() const {
    return hasMove(checkers());
}

bool Position::hasMove(Bits checks) const {
    // An unpinned pawn with an empty square in front is a cheap proof of
    // mobility, particularly at quiescence leaves. Only consider pawns that
    // cannot expose a slider on the king's rank or diagonals by advancing.
    if (!checks && byType[Pawn]) {
        const int k = king(turn);
        const Bits blocked = turn == White ? occupied() >> 8 : occupied() << 8;
        const Bits lines = geo.line[k][0] | geo.line[k][2] | geo.line[k][3];
        if (pieces(turn, Pawn) & ~(blocked | lines)) return true;
    }
    MoveList dummy;
    return generateImpl<false, true>(dummy, checks);
}

CheckMap::CheckMap(const Position& p) : king(p.king(~p.turn)) {
    const Bits occ = p.occupied();
    direct[Empty] = direct[King] = 0;
    direct[Pawn] = geo.pawn[~p.turn][king];
    direct[Knight] = geo.knight[king];
    direct[Bishop] = bishopAttacks(king, occ);
    direct[Rook] = rookAttacks(king, occ);
    direct[Queen] = direct[Bishop] | direct[Rook];
    const auto& axis = geo.line[king];
    Bits sliders = p.byColor[p.turn] & (((axis[0] | axis[1]) & (p.byType[Rook] | p.byType[Queen])) |
                                        ((axis[2] | axis[3]) & (p.byType[Bishop] | p.byType[Queen])));
    while (sliders) {
        Bits b = occ & geo.between[king][pop(sliders)];
        if (!multiple(b)) blockers |= b;
    }
}

namespace {
// All captures in a static exchange land on the same square. Neither the
// current occupant (about to be taken) nor the original victim can pin a
// recapturer, but the square still blocks rays after the capture. Recompute
// pins as pieces leave the board, including discovered checks and x-rays.
inline Bits recaptures(const Position& p, int to, Color side, Bits occ) {
    Bits candidates = p.attackers(to,side,occ);
    if (!(candidates & ~p.byType[King])) return candidates;
    int k = p.king(side);
    const auto& axes = geo.line[k];
    Bits sliders = occ & p.byColor[~side] &
        (((axes[0] | axes[1]) & (p.byType[Rook] | p.byType[Queen])) |
         ((axes[2] | axes[3]) & (p.byType[Bishop] | p.byType[Queen])));
    while (sliders) {
        Bits b = geo.between[k][pop(sliders)] & (occ | bit(to));
        if (!b) return candidates & p.byType[King];
        if (!multiple(b)) candidates &= ~b;
    }
    return candidates;
}
} // namespace

// Static exchange evaluation: alternating least valuable attackers on the
// destination, with the option to decline an exchange at every step.
int Position::see(Move m) const {
    if (m.flag() == Move::Castle) return 0;
    const int to = m.to();
    Type on = m.promo() ? m.promo() : type(board[m.from()]);
    int gain[32], n = 0;
    gain[0] = value[victim(m)] + (m.promo() ? value[on] - value[Pawn] : 0);
    Bits occ = occupied() & ~(bit(m.from()) | bit(to));
    if (m.flag() == Move::EnPassant) occ ^= bit(to ^ 8);
    for (Color side = ~turn; on != King; side = ~side) {
        Bits a = recaptures(*this, to, side, occ);
        if (!a) break;
        int t = Pawn;
        while (!(a & byType[t])) ++t;
        occ ^= bit(first(a & byType[t]));
        if (t == King && attacked(to, ~side, occ)) break;
        bool promotes = t == Pawn && (bit(to) & (Rank1 | Rank8));
        gain[n + 1] = value[on] - gain[n] + (promotes ? value[Queen] - value[Pawn] : 0);
        ++n;
        on = promotes ? Queen : Type(t);
    }
    while (n > 0) {
        gain[n - 1] = std::min(gain[n - 1], -gain[n]);
        --n;
    }
    return gain[0];
}

// Null-window form of the exchange recurrence. The owner of the next
// capture may decline. Stop as soon as that option proves the inequality,
// instead of constructing and unwinding the complete sequence of swaps.
bool Position::seeAtLeast(Move m, int threshold) const {
    if (m.flag() == Move::Castle) return threshold <= 0;
    const int to = m.to();
    const bool backRank = bit(to) & (Rank1 | Rank8);
    Type on = m.promo() ? m.promo() : type(board[m.from()]);
    int balance = value[victim(m)] + (m.promo() ? value[on] - value[Pawn] : 0) - threshold;
    if (balance < 0) return false;
    if (on == King || (!backRank && balance >= value[on])) return true;
    Bits occ = occupied() & ~(bit(m.from()) | bit(to));
    if (m.flag() == Move::EnPassant) occ ^= bit(to ^ 8);
    for (Color side = ~turn; ; side = ~side) {
        Bits a = recaptures(*this, to, side, occ);
        if (!a) return side != turn;
        int t = Pawn;
        while (!(a & byType[t])) ++t;
        occ ^= bit(first(a & byType[t]));
        if (t == King && attacked(to, ~side, occ)) return side != turn;
        bool promotes = backRank && t == Pawn;
        int delta = value[on] + (promotes ? value[Queen] - value[Pawn] : 0);
        balance += side == turn ? delta : -delta;
        if (t == King || (balance >= 0) != (side == turn)) return balance >= 0;
        on = promotes ? Queen : Type(t);
    }
}

Position Position::parse(std::string_view fen) {
    Position p;
    std::istringstream in{std::string(fen)};
    std::string layout, side, castle, ep, hm, fm, extra;
    if (!(in >> layout >> side >> castle >> ep)) throw std::invalid_argument("incomplete FEN");
    if (in >> hm) {
        if (!(in >> fm) || (in >> extra)) throw std::invalid_argument("invalid FEN fields");
        p.halfmove = parseClock(hm, 0);
        p.fullmove = parseClock(fm, 1);
    }
    int rank = 7, file = 0;
    bool wasDigit = false;
    for (char ch : layout) {
        if (ch == '/' && file == 8 && rank > 0) { --rank; file = 0; wasDigit = false; continue; }
        if (ch >= '1' && ch <= '8') {
            if (wasDigit || file + ch - '0' > 8) throw std::invalid_argument("invalid FEN rank");
            file += ch - '0';
            wasDigit = true;
            continue;
        }
        wasDigit = false;
        auto pc = std::string_view(letters).find(ch);
        if (pc == std::string_view::npos || file >= 8) throw std::invalid_argument("invalid FEN board");
        p.put(rank * 8 + file++, Piece(pc));
    }
    if (rank || file != 8 || (side != "w" && side != "b")) throw std::invalid_argument("invalid FEN board/turn");
    p.turn = side == "w" ? White : Black;
    if (p.turn == Black) p.key ^= zob.side;
    if (p.byType[Pawn] & (Rank1 | Rank8)) throw std::invalid_argument("pawn on back rank");
    for (Color c : {White, Black}) {
        int promoted = 0;
        for (Type t : {Knight, Rook, Queen})
            promoted += std::max(0, count(p.pieces(c, t)) - (t == Queen ? 1 : 2));
        constexpr Bits dark = 0xaa55aa55aa55aa55ULL;
        for (Bits squares : {dark,~dark}) promoted += std::max(0, count(p.pieces(c,Bishop) & squares)-1);
        if (count(p.pieces(c, King)) != 1 || promoted + count(p.pieces(c, Pawn)) > 8)
            throw std::invalid_argument("invalid piece counts");
    }
    if (p.attacked(p.king(~p.turn), p.turn, p.occupied()))
        throw std::invalid_argument("side that just moved is in check");
    const Bits checks = p.checkers();
    if (count(checks) > 2 || multiple(checks & (p.byType[Knight] | p.byType[Pawn])))
        throw std::invalid_argument("impossible simultaneous checks");
    if (castle != "-") for (char ch : castle) {
        auto i = std::string_view("KQkq").find(ch);
        if (i >= 4 || (p.rights & (1 << i))) throw std::invalid_argument("invalid castling rights");
        Color c = Color(i / 2);
        if (p.king(c) != relative(c, 4) || p.board[relative(c, i % 2 ? 0 : 7)] != piece(c, Rook))
            throw std::invalid_argument("missing castling piece");
        p.rights |= 1 << i;
    }
    if (ep != "-") {
        p.ep = square(ep);
        if (p.ep == NoSquare || p.halfmove || rankOf(relative(p.turn, p.ep)) != 5 || p.board[p.ep] ||
            p.board[p.ep ^ 8] != piece(~p.turn, Pawn) || p.board[p.ep + (p.turn == White ? 8 : -8)])
            throw std::invalid_argument("invalid en passant target");
        // The last move must have been this pawn's double advance. Undo it
        // geometrically: the side now in check could not have ended its own
        // previous turn under an attack that was already present.
        int start = p.ep + (p.turn == White ? 8 : -8);
        Bits earlier = (p.occupied() ^ bit(p.ep ^ 8)) | bit(start);
        if (p.attacked(p.king(p.turn),~p.turn,earlier) ||
            (geo.pawn[~p.turn][start] & p.pieces(p.turn,King)))
            throw std::invalid_argument("impossible check before double pawn move");
    }
    p.key ^= zob.castle[p.rights] ^ p.epKey();
    return p;
}

std::string Position::fen() const {
    std::string s;
    for (int r = 7; r >= 0; --r) {
        int run = 0;
        for (int f = 0; f < 8; ++f) {
            Piece pc = board[8*r + f];
            if (!pc) { ++run; continue; }
            if (run) { s += char('0' + run); run = 0; }
            s += letters[pc];
        }
        if (run) s += char('0' + run);
        if (r) s += '/';
    }
    s += turn == White ? " w " : " b ";
    for (int i = 0; i < 4; ++i) if (rights & (1 << i)) s += "KQkq"[i];
    if (!rights) s += '-';
    return s + " " + squareName(ep) + " " + std::to_string(halfmove) + " " + std::to_string(fullmove);
}

Move Position::parseUci(std::string_view text) const {
    if (text.size() != 4 && text.size() != 5) return {};
    int from = square(text.substr(0, 2)), to = square(text.substr(2, 2));
    if (from == NoSquare || to == NoSquare || !board[from]) return {};
    auto flag = Move::Normal;
    if (text.size() == 5) {
        auto promo = std::string_view("nbrq").find(text.back());
        if (promo == std::string_view::npos) return {};
        flag = Move::Flag(Move::PromoteN + promo);
    } else if (type(board[from]) == Pawn && to == ep) flag = Move::EnPassant;
    else if (type(board[from]) == King && std::abs(to-from) == 2) flag = Move::Castle;
    Move m(from, to, flag);
    return legal(m) ? m : Move{};
}

Move Position::parseSan(std::string_view text) const {
    while (!text.empty() && std::string_view("+#!?").find(text.back()) != std::string_view::npos)
        text.remove_suffix(1);
    if (text == "O-O" || text == "O-O-O" || text == "0-0" || text == "0-0-0") {
        Move m(king(turn), king(turn) + (text.size() == 3 ? 2 : -2), Move::Castle);
        MoveList moves;
        generate(moves);
        return moves.contains(m) ? m : Move{};
    }
    auto parseType = [](char ch) {
        auto n = std::string_view("  NBRQK").find(ch);
        return n == std::string_view::npos ? Empty : Type(n);
    };
    if (text.size() < 2) return {};
    Type t = parseType(text.front()), promo = Empty;
    if (t) text.remove_prefix(1); else t = Pawn;
    if (text.size() >= 4 && text[text.size()-2] == '=') {
        promo = parseType(text.back());
        if (t != Pawn || promo < Knight || promo > Queen) return {};
        text.remove_suffix(2);
    }
    if (text.size() < 2) return {};
    int to = square(text.substr(text.size() - 2));
    text.remove_suffix(2);
    bool capture = !text.empty() && text.back() == 'x';
    if (capture) text.remove_suffix(1);
    if ((t == Pawn && text.size() != std::size_t(capture)) || text.size() > 2) return {};
    int f = -1, r = -1;
    for (char ch : text) {
        if (ch >= 'a' && ch <= 'h' && f < 0 && r < 0) f = ch - 'a';
        else if (ch >= '1' && ch <= '8' && t != Pawn && r < 0) r = ch - '1';
        else return {};
    }
    MoveList moves;
    generate(moves);
    Move found{};
    for (Move m : moves) if (m.to() == to && type(board[m.from()]) == t && m.promo() == promo &&
                           m.flag() != Move::Castle && bool(victim(m)) == capture &&
                           (f < 0 || f == fileOf(m.from())) && (r < 0 || r == rankOf(m.from()))) {
        if (found) return {};
        found = m;
    }
    return found;
}

std::string Position::san(Move m) const {
    std::string result;
    if (m.flag() == Move::Castle) result = m.to() > m.from() ? "O-O" : "O-O-O";
    else {
        Type t = type(board[m.from()]);
        if (t == Pawn) {
            if (victim(m)) result += char('a' + fileOf(m.from()));
        } else {
            result += letters[t];
            MoveList moves;
            generate(moves);
            bool other = false, file = false, rank = false;
            for (Move alt : moves) if (alt != m && alt.to() == m.to() && type(board[alt.from()]) == t) {
                other = true;
                file |= fileOf(alt.from()) == fileOf(m.from());
                rank |= rankOf(alt.from()) == rankOf(m.from());
            }
            if (other && (!file || rank)) result += char('a' + fileOf(m.from()));
            if (file) result += char('1' + rankOf(m.from()));
        }
        if (victim(m)) result += 'x';
        result += squareName(m.to());
        if (m.promo()) { result += '='; result += letters[m.promo()]; }
    }
    Position next = after(m);
    if (next.check()) result += next.hasMove() ? '+' : '#';
    return result;
}

bool Position::threefold(std::span<const Bits> previous) const {
    if (halfmove < 8 || previous.size() < 8) return false;
    const Bits id = repetitionKey();
    int repeats = 0;
    // The side to move must agree. Two reversible plies cannot restore
    // a legal diagram, so the first possible return is four plies back.
    for (int i = 4; i <= halfmove && i <= int(previous.size()); i += 2)
        if (previous[previous.size()-i] == id && ++repeats == 2) return true;
    return false;
}

std::string Game::outcome() const {
    if (!pos.hasMove()) return pos.check() ? "checkmate" : "stalemate";
    if (pos.insufficient()) return "insufficient material";
    if (pos.halfmove >= 100) return "fifty-move rule";
    if (threefold()) return "threefold repetition";
    return {};
}

std::uint64_t perft(const Position& p, int depth) {
    if (depth <= 0) return 1;
    MoveList moves;
    p.generate(moves);
    if (depth == 1) return moves.n;
    std::uint64_t total = 0;
    for (Move m : moves) total += perft(p.after(m), depth - 1);
    return total;
}

} // namespace parallax
