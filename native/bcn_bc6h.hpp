// bcn_bc6h.hpp — Deterministic Mode 11 BC6H block & full-image unsigned HDR encoder
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace bcn {

std::array<uint8_t, 16> MakeConstantBc6hBlock(float value, bool is_signed);

uint16_t FloatToHalfBits(float value);

// Encode a linear RGBA float image (w * h * 4 floats, negative values clamped to 0)
// into DXGI_FORMAT_BC6H_UF16 / GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT / VK_FORMAT_BC6H_UFLOAT_BLOCK.
std::vector<uint8_t> EncodeImageBC6HUFloat(const std::vector<float>& rgbaFloat, int w, int h);

// Pack linear RGBA float image into R16G16B16A16_SFLOAT (8 bytes/texel) for GPU HDR reference comparison.
std::vector<uint16_t> FloatRgbaToHalfRgba(const std::vector<float>& rgbaFloat, int w, int h);

} // namespace bcn
