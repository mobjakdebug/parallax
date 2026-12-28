#pragma once

#include "network.hpp"

namespace parallax {

// Evaluations are from the perspective of the player to move.
int linear(const Position& p);
int evaluate(const Position& p, const net::Accumulator* acc = nullptr);

} // namespace parallax
