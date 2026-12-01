// bcn_bc6h.hpp — Deterministic Mode 11 constant-block BC6H generator
#pragma once

#include <array>
#include <cstdint>

namespace bcn {

std::array<uint8_t, 16> MakeConstantBc6hBlock(float value, bool is_signed);

} // namespace bcn
