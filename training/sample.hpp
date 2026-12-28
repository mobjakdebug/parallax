#pragma once

#include "corpus.hpp"
#include "features.hpp"
#include "network.hpp"

#include <cmath>
#include <iostream>
#include <random>

namespace parallax::training {

struct TrainingRow {
    std::uint16_t inputs[32]{}; // kings first
    std::int16_t cp = 0, base = 0;
    // Bit 0 is side to move. Upper bits optionally encode a self-play
    // result (1 = Black win, 2 = draw, 3 = White win). Human-game and
    // analysis rows have no result label; their original layout is retained.
    std::uint8_t label = 0, n = 0;
    TrainingRow() = default;
    TrainingRow(const Position& p, int target, int result = -2)
        : cp(target), base(net::material(p)), label(p.turn + 2*(result+2)) {
        for (Color c : {White, Black}) inputs[n++] = net::feature(piece(c, King), p.king(c));
        Bits others = p.occupied() ^ p.byType[King];
        while (others) {
            int s = pop(others);
            inputs[n++] = net::feature(p.board[s], s);
        }
    }
    Color side() const { return Color(label & 1); }
    int outcome() const { return int(label >> 1) - 2; }
    bool valid() const {
        if (n < 2 || n > 32 || label >= 8 || inputs[0]/64 != King-1 || inputs[1]/64 != 6+King-1) return false;
        Bits occupied = 0;
        int balance = 0;
        for (unsigned i = 0; i < n; ++i) {
            int kind = inputs[i]/64;
            int sq = inputs[i]&63;
            if (kind >= 12 || (i >= 2 && kind%6 == King-1) || (occupied & bit(sq))) return false;
            occupied |= bit(sq);
            balance += (kind < 6 ? 1 : -1) * value[kind%6+1];
        }
        return balance == base;
    }
};
static_assert(sizeof(TrainingRow) == 70);

// A row in a .compact file. The occupancy bitmap fixes the square order;
// four bits identify each of the at most 32 pieces. Keep castling and label
// provenance available for experiments without re-reading the PGN/PV dump.
// Deliberately a local, native-endian format, like .games and .rows.
struct PackedRow {
    Bits occupied = 0;
    std::uint8_t pieces[16]{};
    std::int16_t cp = 0, base = 0;
    std::uint8_t label = 0, rights = 0, depth = 0, line = 0;
    PackedRow() = default;
    PackedRow(const Position& p, int target, int result = -2, int searched = 0, int origin = 0)
        : occupied(p.occupied()), cp(target), base(net::material(p)), label(p.turn + 2*(result+2)),
          rights(p.rights), depth(searched), line(origin) {
        Bits b = occupied;
        for (int i = 0; b; ++i) pieces[i/2] |= p.board[pop(b)] << (4*(i&1));
    }
    explicit PackedRow(const TrainingRow& row) : cp(row.cp), base(row.base), label(row.label) {
        if (!row.valid()) throw std::runtime_error("invalid training row");
        for (int i = 0; i < row.n; ++i) {
            int index = row.inputs[i], kind = index/64;
            Bits sq = bit(index&63);
            occupied |= sq;
            int j = count(occupied & (sq-1));
            // The two kings are first in .rows; allow any square ordering.
            for (int k = i; k > j; --k) set(k,at(k-1));
            set(j,piece(Color(kind/6),Type(1+kind%6)));
        }
    }
    Piece at(int i) const { return (pieces[i/2] >> (4*(i&1))) & 15; }
    void set(int i, Piece pc) {
        int shift = 4*(i&1);
        pieces[i/2] = (pieces[i/2] & ~(15 << shift)) | (pc << shift);
    }
    bool valid() const {
        if (label >= 8 || rights >= 16 || count(occupied) > 32) return false;
        int balance = 0, kings[2]{};
        for (int j = 0, n = count(occupied); j < n; ++j) {
            Piece pc = at(j);
            if (!type(pc) || type(pc) > King) return false;
            if (type(pc) == King) ++kings[color(pc)];
            balance += (color(pc) == White ? 1 : -1)*value[type(pc)];
        }
        return kings[White] == 1 && kings[Black] == 1 && balance == base;
    }
    TrainingRow expand() const {
        TrainingRow row;
        row.cp = cp; row.base = base; row.label = label; row.n = 2;
        Bits b = occupied;
        for (int i = 0; b; ++i) {
            Piece pc = at(i);
            int j = type(pc) == King ? int(color(pc)) : row.n++;
            row.inputs[j] = net::feature(pc,pop(b));
        }
        return row;
    }
};
static_assert(sizeof(PackedRow) == 32);

// Keep positions with no hanging capture for the side to move. A tactical
// search will resolve exchanges before the static evaluator is trusted.
inline bool quiet(const Position& p) {
    if (p.check() || p.insufficient()) return false;
    MoveList moves;
    p.generate(moves, true);
    for (Move m : moves) if (m.promo() || p.see(m) > 0) return false;
    return true;
}

template<class Fn>
void values(const std::string& file, Fn fn) {
    Position start = Position::parse(StartFen);
    const bool generated = file.ends_with(".self");
    std::size_t n = 0;
    readGames(file, [&](Record g, const std::vector<Ply>& moves) {
        if (!g.annotated) return;
        auto p = start;
        for (int i = 0; i < g.length; ++i) {
            const auto& ply = moves[i];
            p.play(ply.move);
            if (generated && (i+1 >= g.length || p.tactical(moves[i+1].move))) continue;
            if (i < 7 || std::abs(ply.cp) >= 1150 || !quiet(p)) continue;
            fn(p, ply.cp, g.result);
            ++n;
        }
    });
    std::cerr << file << ": " << n << " quiet samples\n";
}

// Pseudo-Huber penalty in centipawns with less weight at saturated scores.
inline double weight(float cp) { return 1.0 / (1.0 + cp * cp / 250000.0); }
inline double huber(float error) { return std::sqrt(1.0 + error*error/6400.0); }

struct Stats {
    int n = 0;
    double loss = 0, total = 0, mae = 0, inRange = 0;
    void add(double cp, double pred) {
        ++n;
        loss += weight(cp) * (huber(pred - cp) - 1);
        total += weight(cp);
        if (std::abs(cp) <= 200) { mae += std::abs(pred - cp); ++inRange; }
    }
    void print() const {
        std::cerr << " loss=" << loss / total << " mae200=" << mae / inRange << " (" << n << ")\n";
    }
};
} // namespace parallax::training
