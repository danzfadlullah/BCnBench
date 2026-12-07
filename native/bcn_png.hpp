// bcn_png.hpp — Zero-dependency RFC-2083/1950/1951 lossless uncompressed PNG writer
// Pure C++17 header (no Windows or Direct3D headers) for host testability.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace bcn {

inline std::string SanitizePngToken(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.') {
            out.push_back(ch);
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "case";
    return out;
}

inline uint32_t PngCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

inline uint32_t PngAdler32(const uint8_t* data, size_t len) {
    constexpr uint32_t kModAdler = 65521u;
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (size_t i = 0; i < len; i++) {
        s1 += data[i];
        if (s1 >= kModAdler) s1 -= kModAdler;
        s2 += s1;
        if (s2 >= kModAdler) s2 -= kModAdler;
    }
    return (s2 << 16) | s1;
}

inline void PngAppendU32BE(std::vector<uint8_t>* out, uint32_t v) {
    out->push_back((uint8_t)((v >> 24) & 0xFFu));
    out->push_back((uint8_t)((v >> 16) & 0xFFu));
    out->push_back((uint8_t)((v >> 8) & 0xFFu));
    out->push_back((uint8_t)(v & 0xFFu));
}

inline void PngAppendChunk(std::vector<uint8_t>* out, const char type[4],
                           const uint8_t* data, size_t len) {
    PngAppendU32BE(out, (uint32_t)len);
    size_t typeStart = out->size();
    out->push_back((uint8_t)type[0]);
    out->push_back((uint8_t)type[1]);
    out->push_back((uint8_t)type[2]);
    out->push_back((uint8_t)type[3]);
    if (len > 0 && data) {
        out->insert(out->end(), data, data + len);
    }
    uint32_t crc = PngCrc32(out->data() + typeStart, 4 + len);
    PngAppendU32BE(out, crc);
}

// Encodes 8-bit RGB (channels=3 -> colorType=2) or RGBA (channels=4 -> colorType=6) into a valid PNG byte stream.
inline bool EncodePngBytes(const uint8_t* pixels, int width, int height, int channels,
                           std::vector<uint8_t>* outPng) {
    if (!pixels || !outPng || width <= 0 || height <= 0) return false;
    if (channels != 3 && channels != 4) return false;

    outPng->clear();
    // 1. 8-byte PNG signature
    static const uint8_t kPngSig[8] = { 0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    outPng->insert(outPng->end(), kPngSig, kPngSig + 8);

    // 2. Exact 13-byte IHDR chunk
    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    PngAppendU32BE(&ihdr, (uint32_t)width);
    PngAppendU32BE(&ihdr, (uint32_t)height);
    ihdr.push_back(8u); // bit depth = 8
    ihdr.push_back(channels == 3 ? 2u : 6u); // color type: 2=RGB, 6=RGBA
    ihdr.push_back(0u); // compression method = 0 (deflate)
    ihdr.push_back(0u); // filter method = 0 (adaptive)
    ihdr.push_back(0u); // interlace method = 0 (none)
    PngAppendChunk(outPng, "IHDR", ihdr.data(), ihdr.size());

    // 3. Filtered scanline buffer: CRITICAL 0x00 filter byte before EVERY scanline row
    const size_t rowBytes = (size_t)width * (size_t)channels;
    const size_t scanStride = 1u + rowBytes;
    std::vector<uint8_t> filtered(scanStride * (size_t)height);
    for (int y = 0; y < height; y++) {
        uint8_t* dstRow = filtered.data() + (size_t)y * scanStride;
        dstRow[0] = 0x00u; // Filter type 0 = None
        const uint8_t* srcRow = pixels + (size_t)y * rowBytes;
        for (size_t x = 0; x < rowBytes; x++) {
            dstRow[1 + x] = srcRow[x];
        }
    }

    // 4. Zlib stream wrapping uncompressed DEFLATE stored blocks (<= 65535 B each)
    std::vector<uint8_t> idat;
    idat.reserve(2 + filtered.size() + (filtered.size() / 65535u + 1u) * 5u + 4);
    idat.push_back(0x78u); // CMF: CM=8, CINFO=7
    idat.push_back(0x01u); // FLG: no preset dict, FCHECK valid (0x7801 % 31 == 0)

    size_t offset = 0;
    const size_t total = filtered.size();
    do {
        size_t chunkLen = std::min<size_t>(65535u, total - offset);
        bool isFinal = (offset + chunkLen) >= total;
        idat.push_back(isFinal ? 0x01u : 0x00u); // BFINAL | BTYPE=00 (stored)
        uint16_t len16 = (uint16_t)chunkLen;
        uint16_t nlen16 = (uint16_t)(~len16);
        idat.push_back((uint8_t)(len16 & 0xFFu));
        idat.push_back((uint8_t)((len16 >> 8) & 0xFFu));
        idat.push_back((uint8_t)(nlen16 & 0xFFu));
        idat.push_back((uint8_t)((nlen16 >> 8) & 0xFFu));
        if (chunkLen > 0) {
            idat.insert(idat.end(), filtered.data() + offset, filtered.data() + offset + chunkLen);
        }
        offset += chunkLen;
    } while (offset < total);

    uint32_t adler = PngAdler32(filtered.data(), filtered.size());
    PngAppendU32BE(&idat, adler);
    PngAppendChunk(outPng, "IDAT", idat.data(), idat.size());

    // 5. IEND chunk
    PngAppendChunk(outPng, "IEND", nullptr, 0);
    return true;
}

inline bool WritePngBytes(const char* path, const uint8_t* pixels, int width, int height, int channels) {
    if (!path || path[0] == '\0') return false;
    std::vector<uint8_t> png;
    if (!EncodePngBytes(pixels, width, height, channels, &png)) return false;
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    size_t written = std::fwrite(png.data(), 1, png.size(), f);
    std::fclose(f);
    return written == png.size();
}

inline std::vector<uint8_t> FloatRgbaToRgba8(const float* rgba, int width, int height,
                                             bool mapSignedMinus1To1 = false) {
    std::vector<uint8_t> out((size_t)width * (size_t)height * 4u, 0u);
    if (!rgba || width <= 0 || height <= 0) return out;
    const size_t count = (size_t)width * (size_t)height * 4u;
    for (size_t i = 0; i < count; i++) {
        float v = rgba[i];
        if (!std::isfinite(v)) {
            v = std::signbit(v) ? -1.0f : 1.0f;
            if (!std::isinf(rgba[i])) v = 0.0f; // NaN -> 0
        }
        if (mapSignedMinus1To1 && ((i & 3u) != 3u)) {
            v = v * 0.5f + 0.5f;
        }
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        out[i] = (uint8_t)(v * 255.0f + 0.5f);
    }
    return out;
}

inline bool WritePngFromFloatRgba(const char* path, const float* rgba, int width, int height,
                                  bool mapSignedMinus1To1 = false) {
    std::vector<uint8_t> u8 = FloatRgbaToRgba8(rgba, width, height, mapSignedMinus1To1);
    return WritePngBytes(path, u8.data(), width, height, 4);
}

inline std::string WriteFailPngPair(const char* apiTag, const char* archTag,
                                    const std::string& caseName,
                                    const float* gpuRgba, const float* refRgba,
                                    int w, int h,
                                    bool gpuSignedMinus1To1, bool refSignedMinus1To1) {
    if (!gpuRgba || !refRgba || w <= 0 || h <= 0) return "";
    std::string prefix = std::string("BCnBench_Dumps/") +
        SanitizePngToken(apiTag ? apiTag : "dx") + "_" +
        SanitizePngToken(archTag ? archTag : "x64") + "_" +
        SanitizePngToken(caseName);
    std::string gpuPath = prefix + "_gpu.png";
    std::string refPath = prefix + "_ref.png";
    bool okG = WritePngFromFloatRgba(gpuPath.c_str(), gpuRgba, w, h, gpuSignedMinus1To1);
    bool okR = WritePngFromFloatRgba(refPath.c_str(), refRgba, w, h, refSignedMinus1To1);
    return (okG && okR) ? prefix : "";
}

struct RgbaChecksum {
    float avg[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    uint32_t fnv1a = 2166136261u;
};

inline RgbaChecksum ComputeRgbaChecksum(const float* rgba, int w, int h,
                                        bool mapSignedMinus1To1 = false) {
    RgbaChecksum cs{};
    if (!rgba || w <= 0 || h <= 0) return cs;
    double sum[4] = { 0.0, 0.0, 0.0, 0.0 };
    const size_t n = (size_t)w * (size_t)h;
    uint32_t hsh = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 4; c++) {
            float v = rgba[i * 4 + c];
            if (!std::isfinite(v)) v = 0.0f;
            if (mapSignedMinus1To1 && c != 3) v = v * 0.5f + 0.5f;
            sum[c] += (double)v;
            float clamped = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
            uint8_t q = (uint8_t)(clamped * 255.0f + 0.5f);
            hsh ^= q;
            hsh *= 16777619u;
        }
    }
    for (int c = 0; c < 4; c++) cs.avg[c] = (float)(sum[c] / (double)n);
    cs.fnv1a = hsh;
    return cs;
}

inline RgbaChecksum ComputeRgba8Checksum(const uint8_t* rgba, int w, int h) {
    RgbaChecksum cs{};
    if (!rgba || w <= 0 || h <= 0) return cs;
    double sum[4] = { 0.0, 0.0, 0.0, 0.0 };
    const size_t n = (size_t)w * (size_t)h;
    uint32_t hsh = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        for (int c = 0; c < 4; c++) {
            uint8_t q = rgba[i * 4 + c];
            sum[c] += (double)q / 255.0;
            hsh ^= q;
            hsh *= 16777619u;
        }
    }
    for (int c = 0; c < 4; c++) cs.avg[c] = (float)(sum[c] / (double)n);
    cs.fnv1a = hsh;
    return cs;
}

inline std::string FormatRgbaChecksumToken(const RgbaChecksum& cs) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "avg_rgba=%.3f,%.3f,%.3f,%.3f#%08x",
                  cs.avg[0], cs.avg[1], cs.avg[2], cs.avg[3], (unsigned)cs.fnv1a);
    return std::string(buf);
}

} // namespace bcn
