#pragma once

#include "search.hpp"

namespace parallax::syzygy {

// Optional build against the system Fathom library. Initialization and all
// root probes happen while no engine workers are active. Search threads use
// only its concurrent WDL interface, immediately after a zeroing move.
#ifdef PARALLAX_SYZYGY
unsigned init(const std::string& path);
void close();
std::optional<Result> root(const Game& g, const std::vector<Move>& allowed, int lines);
std::optional<int> probe(const Position& p, int ply);
#endif

} // namespace parallax::syzygy
