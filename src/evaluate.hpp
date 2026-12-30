#pragma once

#include "network.hpp"
#ifndef PARALLAX_NO_PLAYNET
#include "playnet.hpp"
#endif

namespace parallax {

// Evaluations are from the perspective of the player to move.
int linear(const Position& p);
int evaluate(const Position& p, const net::Accumulator* acc = nullptr);
#ifndef PARALLAX_NO_PLAYNET
int evaluate(const Position& p, const playnet::Accumulator& acc);
#endif

} // namespace parallax
