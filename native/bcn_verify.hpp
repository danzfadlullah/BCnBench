// bcn_verify.hpp — Pure CPU Reference Decode & Delta Module (No Windows/D3D11 headers)
#pragma once

#include "bcn_core.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace bcn {

enum Fmt {
    FMT_BC1 = 0,
    FMT_BC2,
    FMT_BC3,
    FMT_BC4U,
    FMT_BC4S,
    FMT_BC5U,
    FMT_BC5S,
    FMT_BC6HU,
    FMT_BC6HS,
    FMT_BC7,
    FMT_COUNT
};

const char* FmtName(Fmt fmt);
int FmtBlockBytes(Fmt fmt);

struct RefImage {
    int w = 0;
    int h = 0;
    std::vector<float> rgba;
    bool snorm = false;
};

bool DecodeReference(Fmt fmt, const uint8_t* blocks, size_t bytes,
                     int w, int h, int row_pitch_bytes, RefImage* out);

// CPU decode of uploaded BC blocks to RGBA8 texels, matching the GPU texture decode
// for UNORM BC formats (BC1/BC2/BC3/BC4/BC5/BC7). `bytes` must point to the full
// tight block buffer for (w, h). Returns an empty vector on invalid input, for
// MODE_RAW, for HDR modes (use DecodeBcBytesToFloatRgba) and for signed modes.
std::vector<uint8_t> DecodeBcBytesToRgba8(TexMode mode, const uint8_t* bytes, int w, int h);

// CPU decode of uploaded BC6H blocks to linear float RGBA (alpha = 1), for HDR
// reference upload without the RGBA8 clamp. Empty for non-BC6H modes.
std::vector<float> DecodeBcBytesToFloatRgba(TexMode mode, const uint8_t* bytes, int w, int h);

void LinearizeSrgb(RefImage* img);

enum SnormMode {
    SNORM_NONE = 0,
    SNORM_REMAP_2U_MINUS_1 = 1
};

struct Delta {
    float max_v[4] = {};
    float mean_v[4] = {};
    int pixels = 0;
};

struct SplitDelta {
    Delta full{};
    Delta interior{};
    Delta edge{};
    int interior_pixels = 0;
    int edge_pixels = 0;
};

Delta ComputeDelta(const float* gpu, int w, int h, int row_floats,
                   const RefImage& ref, unsigned channels, SnormMode mode);

SplitDelta ComputeSplitDelta(const float* gpu, int w, int h, int row_floats,
                             const RefImage& ref, unsigned channels, SnormMode mode);

inline unsigned ChannelsR()    { return 1u; }
inline unsigned ChannelsRG()   { return 1u | 2u; }
inline unsigned ChannelsRGB()  { return 1u | 2u | 4u; }
inline unsigned ChannelsRGBA() { return 1u | 2u | 4u | 8u; }

} // namespace bcn
