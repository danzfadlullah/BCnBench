// bcn_verify.cpp — Single-TU bcdec integration, signed BC4/BC5 decode, sRGB EOTF & Delta
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"
#include "bcn_verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace bcn {

const char* FmtName(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:   return "BC1";
        case FMT_BC2:   return "BC2";
        case FMT_BC3:   return "BC3";
        case FMT_BC4U:  return "BC4_UNORM";
        case FMT_BC4S:  return "BC4_SNORM";
        case FMT_BC5U:  return "BC5_UNORM";
        case FMT_BC5S:  return "BC5_SNORM";
        case FMT_BC6HU: return "BC6H_UF16";
        case FMT_BC6HS: return "BC6H_SF16";
        case FMT_BC7:   return "BC7";
        default:        return "UNKNOWN";
    }
}

int FmtBlockBytes(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:
        case FMT_BC4U:
        case FMT_BC4S:
            return 8;
        case FMT_BC2:
        case FMT_BC3:
        case FMT_BC5U:
        case FMT_BC5S:
        case FMT_BC6HU:
        case FMT_BC6HS:
        case FMT_BC7:
            return 16;
        default:
            return 0;
    }
}

static void DecodeBC4SignedBlockFloat(const uint8_t* blk, float out16[16]) {
    int e0 = (int)(int8_t)blk[0];
    int e1 = (int)(int8_t)blk[1];
    float f0 = (e0 <= -127) ? -1.0f : (float)e0 / 127.0f;
    float f1 = (e1 <= -127) ? -1.0f : (float)e1 / 127.0f;

    float pal[8];
    pal[0] = f0;
    pal[1] = f1;
    if (e0 > e1) {
        for (int k = 1; k <= 6; k++) {
            pal[k + 1] = ((float)(7 - k) * f0 + (float)k * f1) / 7.0f;
        }
    } else {
        for (int k = 1; k <= 4; k++) {
            pal[k + 1] = ((float)(5 - k) * f0 + (float)k * f1) / 5.0f;
        }
        pal[6] = -1.0f;
        pal[7] = 1.0f;
    }

    uint64_t indices = 0;
    for (int b = 0; b < 6; b++) {
        indices |= ((uint64_t)blk[2 + b]) << (b * 8);
    }
    for (int i = 0; i < 16; i++) {
        out16[i] = pal[(indices >> (i * 3)) & 0x7];
    }
}

bool DecodeReference(Fmt fmt, const uint8_t* blocks, size_t bytes,
                     int w, int h, int row_pitch_bytes, RefImage* out) {
    if (!blocks || !out || w <= 0 || h <= 0) return false;
    int blockBytes = FmtBlockBytes(fmt);
    if (blockBytes == 0) return false;

    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    int tightPitch = bxCount * blockBytes;
    int pitch = (row_pitch_bytes > tightPitch) ? row_pitch_bytes : tightPitch;

    size_t requiredBytes = (size_t)(byCount - 1) * (size_t)pitch + (size_t)tightPitch;
    if (bytes < requiredBytes) return false;

    out->w = w;
    out->h = h;
    out->snorm = (fmt == FMT_BC4S || fmt == FMT_BC5S || fmt == FMT_BC6HS);
    out->rgba.assign((size_t)w * (size_t)h * 4, 0.0f);

    for (int by = 0; by < byCount; by++) {
        const uint8_t* rowPtr = blocks + (size_t)by * (size_t)pitch;
        for (int bx = 0; bx < bxCount; bx++) {
            const uint8_t* blk = rowPtr + (size_t)bx * (size_t)blockBytes;
            float blockRgba[16 * 4];

            if (fmt == FMT_BC1 || fmt == FMT_BC2 || fmt == FMT_BC3 || fmt == FMT_BC7) {
                uint8_t u8[16 * 4];
                if (fmt == FMT_BC1) bcdec_bc1(blk, u8, 16);
                else if (fmt == FMT_BC2) bcdec_bc2(blk, u8, 16);
                else if (fmt == FMT_BC3) bcdec_bc3(blk, u8, 16);
                else bcdec_bc7(blk, u8, 16);

                for (int i = 0; i < 64; i++) {
                    blockRgba[i] = (float)u8[i] / 255.0f;
                }
            } else if (fmt == FMT_BC4U) {
                uint8_t u8[16];
                bcdec_bc4(blk, u8, 4);
                for (int i = 0; i < 16; i++) {
                    float v = (float)u8[i] / 255.0f;
                    blockRgba[i * 4 + 0] = v;
                    blockRgba[i * 4 + 1] = v;
                    blockRgba[i * 4 + 2] = v;
                    blockRgba[i * 4 + 3] = 1.0f;
                }
            } else if (fmt == FMT_BC4S) {
                float f16[16];
                DecodeBC4SignedBlockFloat(blk, f16);
                for (int i = 0; i < 16; i++) {
                    blockRgba[i * 4 + 0] = f16[i];
                    blockRgba[i * 4 + 1] = f16[i];
                    blockRgba[i * 4 + 2] = f16[i];
                    blockRgba[i * 4 + 3] = 1.0f;
                }
            } else if (fmt == FMT_BC5U) {
                uint8_t u8[16 * 2];
                bcdec_bc5(blk, u8, 8);
                for (int i = 0; i < 16; i++) {
                    blockRgba[i * 4 + 0] = (float)u8[i * 2 + 0] / 255.0f;
                    blockRgba[i * 4 + 1] = (float)u8[i * 2 + 1] / 255.0f;
                    blockRgba[i * 4 + 2] = 0.0f;
                    blockRgba[i * 4 + 3] = 1.0f;
                }
            } else if (fmt == FMT_BC5S) {
                float r16[16], g16[16];
                DecodeBC4SignedBlockFloat(blk, r16);
                DecodeBC4SignedBlockFloat(blk + 8, g16);
                for (int i = 0; i < 16; i++) {
                    blockRgba[i * 4 + 0] = r16[i];
                    blockRgba[i * 4 + 1] = g16[i];
                    blockRgba[i * 4 + 2] = 0.0f;
                    blockRgba[i * 4 + 3] = 1.0f;
                }
            } else if (fmt == FMT_BC6HU || fmt == FMT_BC6HS) {
                float f3[16 * 3];
                // bcdec_bc6h_float expects destinationPitch in floats
                bcdec_bc6h_float(blk, f3, 4 * 3, (fmt == FMT_BC6HS) ? 1 : 0);
                for (int i = 0; i < 16; i++) {
                    blockRgba[i * 4 + 0] = f3[i * 3 + 0];
                    blockRgba[i * 4 + 1] = f3[i * 3 + 1];
                    blockRgba[i * 4 + 2] = f3[i * 3 + 2];
                    blockRgba[i * 4 + 3] = 1.0f;
                }
            }

            for (int py = 0; py < 4; py++) {
                int dy = by * 4 + py;
                if (dy >= h) break;
                for (int px = 0; px < 4; px++) {
                    int dx = bx * 4 + px;
                    if (dx >= w) break;
                    const float* src = &blockRgba[(py * 4 + px) * 4];
                    float* dst = &out->rgba[((size_t)dy * (size_t)w + (size_t)dx) * 4];
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                    dst[3] = src[3];
                }
            }
        }
    }
    return true;
}

static Fmt BcModeToRefFmt(TexMode mode) {
    switch (mode) {
        case MODE_BC1:       return FMT_BC1;
        case MODE_BC2:       return FMT_BC2;
        case MODE_BC3:       return FMT_BC3;
        case MODE_BC4:       return FMT_BC4U;
        case MODE_BC4_SNORM: return FMT_BC4S;
        case MODE_BC5:       return FMT_BC5U;
        case MODE_BC5_SNORM: return FMT_BC5S;
        case MODE_BC6H:      return FMT_BC6HU;
        case MODE_BC7:       return FMT_BC7;
        default:             return FMT_COUNT;
    }
}

std::vector<uint8_t> DecodeBcBytesToRgba8(TexMode mode, const uint8_t* bytes, int w, int h) {
    if (!bytes || w <= 0 || h <= 0) return {};
    Fmt fmt = BcModeToRefFmt(mode);
    if (fmt == FMT_COUNT || fmt == FMT_BC4S || fmt == FMT_BC5S || fmt == FMT_BC6HU) return {};

    // DecodeReference validates the layout from w/h; pass the exact tight size the
    // caller's block buffer holds so an undersized buffer fails the check.
    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    size_t tightBytes = (size_t)(byCount - 1) * (size_t)(bxCount * FmtBlockBytes(fmt))
                      + (size_t)(bxCount * FmtBlockBytes(fmt));
    RefImage img;
    if (!DecodeReference(fmt, bytes, tightBytes, w, h, 0, &img)) return {};

    std::vector<uint8_t> out(img.rgba.size());
    for (size_t i = 0; i < img.rgba.size(); i++) {
        float v = img.rgba[i];
        v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        out[i] = (uint8_t)(v * 255.0f + 0.5f);
    }
    return out;
}

std::vector<float> DecodeBcBytesToFloatRgba(TexMode mode, const uint8_t* bytes, int w, int h) {
    if (!bytes || w <= 0 || h <= 0) return {};
    Fmt fmt = BcModeToRefFmt(mode);
    if (fmt != FMT_BC6HU && fmt != FMT_BC6HS) return {};

    int bxCount = std::max(1, (w + 3) / 4);
    int byCount = std::max(1, (h + 3) / 4);
    size_t tightBytes = (size_t)(byCount - 1) * (size_t)(bxCount * FmtBlockBytes(fmt))
                      + (size_t)(bxCount * FmtBlockBytes(fmt));
    RefImage img;
    if (!DecodeReference(fmt, bytes, tightBytes, w, h, 0, &img)) return {};
    return img.rgba;
}

static float SrgbToLinearFloat(float c) {
    if (c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    if (c <= 0.04045f) return c / 12.92f;
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

void LinearizeSrgb(RefImage* img) {
    if (!img) return;
    size_t count = img->rgba.size() / 4;
    for (size_t i = 0; i < count; i++) {
        img->rgba[i * 4 + 0] = SrgbToLinearFloat(img->rgba[i * 4 + 0]);
        img->rgba[i * 4 + 1] = SrgbToLinearFloat(img->rgba[i * 4 + 1]);
        img->rgba[i * 4 + 2] = SrgbToLinearFloat(img->rgba[i * 4 + 2]);
        // Alpha is always linear in sRGB formats
    }
}

Delta ComputeDelta(const float* gpu, int w, int h, int row_floats,
                   const RefImage& ref, unsigned channels, SnormMode mode) {
    Delta d{};
    if (!gpu || w <= 0 || h <= 0 || ref.w != w || ref.h != h) return d;

    double sum[4] = { 0.0, 0.0, 0.0, 0.0 };
    for (int y = 0; y < h; y++) {
        const float* gpuRow = gpu + (size_t)y * (size_t)row_floats;
        const float* refRow = ref.rgba.data() + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            for (int c = 0; c < 4; c++) {
                if ((channels & (1u << c)) == 0) continue;
                float gVal = gpuRow[x * 4 + c];
                if (mode == SNORM_REMAP_2U_MINUS_1 && c < 3) {
                    gVal = 2.0f * gVal - 1.0f;
                }
                float rVal = refRow[x * 4 + c];
                float diff = std::fabs(gVal - rVal);
                if (!std::isfinite(diff)) diff = 9999.0f;
                if (diff > d.max_v[c]) d.max_v[c] = diff;
                sum[c] += (double)diff;
            }
            d.pixels++;
        }
    }
    if (d.pixels > 0) {
        for (int c = 0; c < 4; c++) {
            d.mean_v[c] = (float)(sum[c] / (double)d.pixels);
        }
    }
    return d;
}

SplitDelta ComputeSplitDelta(const float* gpu, int w, int h, int row_floats,
                             const RefImage& ref, unsigned channels, SnormMode mode) {
    SplitDelta sd{};
    if (!gpu || w <= 0 || h <= 0 || ref.w != w || ref.h != h) return sd;

    const bool hasPartialBorder = (((w % 4) != 0) || ((h % 4) != 0));
    const int alignW = (w / 4) * 4;
    const int alignH = (h / 4) * 4;

    double sumFull[4] = {}, sumInt[4] = {}, sumEdge[4] = {};
    for (int y = 0; y < h; y++) {
        const float* gpuRow = gpu + (size_t)y * (size_t)row_floats;
        const float* refRow = ref.rgba.data() + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            const bool isOuterRing = (x == 0 || x == w - 1 || y == 0 || y == h - 1);
            const bool isPartial = hasPartialBorder && (x >= alignW || y >= alignH);
            const bool isEdge = isOuterRing || isPartial;
            for (int c = 0; c < 4; c++) {
                if ((channels & (1u << c)) == 0) continue;
                float gVal = gpuRow[x * 4 + c];
                if (mode == SNORM_REMAP_2U_MINUS_1 && c < 3) {
                    gVal = 2.0f * gVal - 1.0f;
                }
                float rVal = refRow[x * 4 + c];
                float diff = std::fabs(gVal - rVal);
                if (!std::isfinite(diff)) diff = 9999.0f;
                if (diff > sd.full.max_v[c]) sd.full.max_v[c] = diff;
                sumFull[c] += (double)diff;
                if (isEdge) {
                    if (diff > sd.edge.max_v[c]) sd.edge.max_v[c] = diff;
                    sumEdge[c] += (double)diff;
                } else {
                    if (diff > sd.interior.max_v[c]) sd.interior.max_v[c] = diff;
                    sumInt[c] += (double)diff;
                }
            }
            sd.full.pixels++;
            if (isEdge) {
                sd.edge.pixels++;
                sd.edge_pixels++;
            } else {
                sd.interior.pixels++;
                sd.interior_pixels++;
            }
        }
    }
    if (sd.full.pixels > 0) {
        for (int c = 0; c < 4; c++) sd.full.mean_v[c] = (float)(sumFull[c] / (double)sd.full.pixels);
    }
    if (sd.interior.pixels > 0) {
        for (int c = 0; c < 4; c++) sd.interior.mean_v[c] = (float)(sumInt[c] / (double)sd.interior.pixels);
    }
    if (sd.edge.pixels > 0) {
        for (int c = 0; c < 4; c++) sd.edge.mean_v[c] = (float)(sumEdge[c] / (double)sd.edge.pixels);
    }
    return sd;
}

} // namespace bcn
