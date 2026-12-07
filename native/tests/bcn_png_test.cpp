// Host unit tests for bcn_png
#include "../bcn_png.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static uint32_t ReadU32BE(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static uint16_t ReadU16LE(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static std::vector<uint8_t> VerifyAndExtractIdat(const std::vector<uint8_t>& png,
                                                 uint32_t expW, uint32_t expH, uint8_t expColorType) {
    static const uint8_t kSig[8] = { 0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    assert(png.size() > 8 + 25 + 12);
    assert(std::memcmp(png.data(), kSig, 8) == 0);

    size_t pos = 8;
    bool seenIhdr = false;
    bool seenIend = false;
    std::vector<uint8_t> idatPayload;

    while (pos < png.size()) {
        assert(pos + 12 <= png.size());
        uint32_t len = ReadU32BE(png.data() + pos);
        const uint8_t* typePtr = png.data() + pos + 4;
        assert(pos + 12 + len <= png.size());
        const uint8_t* dataPtr = png.data() + pos + 8;
        uint32_t gotCrc = ReadU32BE(png.data() + pos + 8 + len);
        uint32_t expCrc = bcn::PngCrc32(typePtr, 4 + len);
        assert(gotCrc == expCrc);

        if (std::memcmp(typePtr, "IHDR", 4) == 0) {
            assert(!seenIhdr);
            assert(len == 13);
            assert(ReadU32BE(dataPtr + 0) == expW);
            assert(ReadU32BE(dataPtr + 4) == expH);
            assert(dataPtr[8] == 8);             // bit depth
            assert(dataPtr[9] == expColorType);  // 2=RGB, 6=RGBA
            assert(dataPtr[10] == 0);            // compression
            assert(dataPtr[11] == 0);            // filter
            assert(dataPtr[12] == 0);            // interlace
            seenIhdr = true;
        } else if (std::memcmp(typePtr, "IDAT", 4) == 0) {
            assert(seenIhdr);
            idatPayload.insert(idatPayload.end(), dataPtr, dataPtr + len);
        } else if (std::memcmp(typePtr, "IEND", 4) == 0) {
            assert(len == 0);
            seenIend = true;
        }
        pos += 12 + len;
    }

    assert(pos == png.size());
    assert(seenIhdr && seenIend);
    return idatPayload;
}

static std::vector<uint8_t> UnpackZlibStoredBlocks(const std::vector<uint8_t>& zlib, int* outBlockCount) {
    assert(zlib.size() >= 2 + 5 + 4);
    assert(zlib[0] == 0x78u && zlib[1] == 0x01u);

    size_t pos = 2;
    size_t streamEnd = zlib.size() - 4;
    std::vector<uint8_t> raw;
    int blocks = 0;
    bool bfinal = false;

    while (!bfinal) {
        assert(pos + 5 <= streamEnd);
        uint8_t bhdr = zlib[pos];
        bfinal = (bhdr & 0x01u) != 0;
        uint8_t btype = (bhdr >> 1) & 0x03u;
        assert(btype == 0); // uncompressed stored block
        uint16_t len = ReadU16LE(zlib.data() + pos + 1);
        uint16_t nlen = ReadU16LE(zlib.data() + pos + 3);
        assert((uint16_t)(~len) == nlen);
        pos += 5;
        assert(pos + len <= streamEnd);
        raw.insert(raw.end(), zlib.data() + pos, zlib.data() + pos + len);
        pos += len;
        blocks++;
    }

    assert(pos == streamEnd);
    uint32_t gotAdler = ReadU32BE(zlib.data() + streamEnd);
    uint32_t expAdler = bcn::PngAdler32(raw.data(), raw.size());
    assert(gotAdler == expAdler);
    if (outBlockCount) *outBlockCount = blocks;
    return raw;
}

int main() {
    // 1. Small 2x2 RGB (color type 2)
    {
        const uint8_t rgb[2 * 2 * 3] = {
            255, 0, 0,   0, 255, 0,
            0, 0, 255,   255, 255, 255
        };
        std::vector<uint8_t> png;
        assert(bcn::EncodePngBytes(rgb, 2, 2, 3, &png));
        std::vector<uint8_t> idat = VerifyAndExtractIdat(png, 2, 2, 2);
        int blocks = 0;
        std::vector<uint8_t> scan = UnpackZlibStoredBlocks(idat, &blocks);
        assert(blocks == 1);
        assert(scan.size() == (1 + 2 * 3) * 2);
        assert(scan[0] == 0x00u && scan[7] == 0x00u); // scanline filter byte 0x00
        assert(std::memcmp(&scan[1], &rgb[0], 6) == 0);
        assert(std::memcmp(&scan[8], &rgb[6], 6) == 0);
    }

    // 2. Large 200x200 RGBA (color type 6) -> forces multi-block DEFLATE stored blocks (>65535 bytes)
    {
        const int W = 200, H = 200;
        std::vector<uint8_t> rgba((size_t)W * H * 4);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                size_t idx = ((size_t)y * W + x) * 4;
                rgba[idx + 0] = (uint8_t)(x & 0xFF);
                rgba[idx + 1] = (uint8_t)(y & 0xFF);
                rgba[idx + 2] = (uint8_t)((x + y) & 0xFF);
                rgba[idx + 3] = (uint8_t)(200 + (x & 31));
            }
        }
        std::vector<uint8_t> png;
        assert(bcn::EncodePngBytes(rgba.data(), W, H, 4, &png));
        std::vector<uint8_t> idat = VerifyAndExtractIdat(png, (uint32_t)W, (uint32_t)H, 6);
        int blocks = 0;
        std::vector<uint8_t> scan = UnpackZlibStoredBlocks(idat, &blocks);
        assert(blocks == 3); // 160200 bytes -> 65535 + 65535 + 29130
        const size_t stride = 1u + (size_t)W * 4u;
        assert(scan.size() == stride * H);
        for (int y = 0; y < H; y++) {
            assert(scan[(size_t)y * stride] == 0x00u);
            assert(std::memcmp(&scan[(size_t)y * stride + 1], &rgba[(size_t)y * W * 4], (size_t)W * 4) == 0);
        }
    }

    // 3. FloatRgbaToRgba8 clamping + NaN/Inf + WritePngFromFloatRgba
    {
        const float floats[2 * 4] = {
            -0.5f, 0.5f, 1.8f, 1.0f,
            0.0f / 0.0f, 1.0f, 0.0f, 0.25f
        };
        std::vector<uint8_t> u8 = bcn::FloatRgbaToRgba8(floats, 2, 1, false);
        assert(u8[0] == 0 && u8[1] == 128 && u8[2] == 255 && u8[3] == 255);
        assert(u8[4] == 0 && u8[5] == 255 && u8[6] == 0 && u8[7] == 64);

        const char* tmpPath = "/tmp/bcn_png_unit_test.png";
        assert(bcn::WritePngFromFloatRgba(tmpPath, floats, 2, 1, false));
        FILE* f = std::fopen(tmpPath, "rb");
        assert(f != nullptr);
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        std::vector<uint8_t> fileBytes((size_t)sz);
        assert(std::fread(fileBytes.data(), 1, (size_t)sz, f) == (size_t)sz);
        std::fclose(f);
        std::remove(tmpPath);
        VerifyAndExtractIdat(fileBytes, 2, 1, 6);
    }

    // 4. Deterministic RGBA Checksum (float vs uint8 parity & token format)
    {
        const uint8_t pxU8[4 * 4] = {
            255,   0,   0, 255,
              0, 255,   0, 255,
              0,   0, 255, 255,
            255, 255, 255, 255
        };
        const float pxF32[4 * 4] = {
            1.0f, 0.0f, 0.0f, 1.0f,
            0.0f, 1.0f, 0.0f, 1.0f,
            0.0f, 0.0f, 1.0f, 1.0f,
            1.0f, 1.0f, 1.0f, 1.0f
        };
        bcn::RgbaChecksum cU8 = bcn::ComputeRgba8Checksum(pxU8, 2, 2);
        bcn::RgbaChecksum cF32 = bcn::ComputeRgbaChecksum(pxF32, 2, 2, false);
        assert(cU8.fnv1a == cF32.fnv1a);
        assert(std::fabs(cU8.avg[0] - 0.5f) < 1e-4f);
        assert(std::fabs(cU8.avg[1] - 0.5f) < 1e-4f);
        assert(std::fabs(cU8.avg[2] - 0.5f) < 1e-4f);
        assert(std::fabs(cU8.avg[3] - 1.0f) < 1e-4f);

        std::string tok = bcn::FormatRgbaChecksumToken(cU8);
        assert(tok.find("avg_rgba=0.500,0.500,0.500,1.000#") == 0);
    }

    std::printf("PASS: bcn_png_test\n");
    return 0;
}
