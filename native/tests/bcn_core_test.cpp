// Host unit tests for bcn_core extensions (header-only standalone)
#include "../bcn_core.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static bool Near(float a, float b, float eps) {
    return std::fabs(a - b) <= eps;
}

int main() {
    // 1. Solid red BC2 block: first 8 bytes alpha = 0xFF, bytes 8..15 decode as BC1 red
    uint8_t solidRed[64];
    for (int i = 0; i < 16; i++) {
        solidRed[i * 4 + 0] = 255;
        solidRed[i * 4 + 1] = 0;
        solidRed[i * 4 + 2] = 0;
        solidRed[i * 4 + 3] = 255;
    }
    uint8_t bc2blk[16];
    bcn::EncodeBC2Block(solidRed, bc2blk);
    for (int i = 0; i < 8; i++) assert(bc2blk[i] == 0xFF);
    uint16_t c0 = (uint16_t)(bc2blk[8] | (bc2blk[9] << 8));
    uint16_t c1 = (uint16_t)(bc2blk[10] | (bc2blk[11] << 8));
    int r0, g0, b0, r1, g1, b1;
    bcn::Unpack565(c0, r0, g0, b0);
    bcn::Unpack565(c1, r1, g1, b1);
    assert(r1 == 255 && g1 == 0 && b1 == 0);
    assert(c0 > c1);
    std::printf("PASS: BC2 solid red\n");

    // 2. Alpha ramp 0x00/0x11/.../0xFF in BC2 within 1/15
    uint8_t alphaBlk[64];
    for (int i = 0; i < 16; i++) {
        alphaBlk[i * 4 + 0] = 128;
        alphaBlk[i * 4 + 1] = 64;
        alphaBlk[i * 4 + 2] = 192;
        alphaBlk[i * 4 + 3] = (uint8_t)(i * 0x11);
    }
    bcn::EncodeBC2Block(alphaBlk, bc2blk);
    for (int row = 0; row < 4; row++) {
        uint16_t word = (uint16_t)(bc2blk[row * 2] | (bc2blk[row * 2 + 1] << 8));
        for (int col = 0; col < 4; col++) {
            int i = row * 4 + col;
            uint8_t nib = (uint8_t)((word >> (col * 4)) & 0xF);
            float decodedA = (float)(nib * 17) / 255.0f;
            float expectedA = (float)(i * 0x11) / 255.0f;
            assert(Near(decodedA, expectedA, 1.0f / 15.0f + 1e-4f));
        }
    }
    std::printf("PASS: BC2 4-bit alpha ramp\n");

    // 3. Odd dimensions size checks (17x17 -> 5x5 = 25 blocks)
    std::vector<uint8_t> img17 = bcn::MakeTestImageRGBA(17, 17);
    assert(img17.size() == 17 * 17 * 4);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC1, img17, 17, 17).size() == 25 * 8);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC2, img17, 17, 17).size() == 25 * 16);
    assert(bcn::EncodeBC2Image(img17, 17, 17).size() == 25 * 16);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC3, img17, 17, 17).size() == 25 * 16);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC4, img17, 17, 17).size() == 25 * 8);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC5, img17, 17, 17).size() == 25 * 16);
    assert(bcn::EncodeImageBCn(bcn::MODE_BC7, img17, 17, 17).size() == 25 * 16);
    assert(std::string(bcn::kModeNames[bcn::MODE_BC2]) == "BC2 (DXT3)");
    std::printf("PASS: EncodeImageBCn 17x17 block byte sizes\n");

    // 4. MakeTestImageRGBA bands, gradient quadrant, and 4x4 pattern block
    std::vector<uint8_t> img = bcn::MakeTestImageRGBA(256, 256);
    for (int band = 0; band < 16; band++) {
        int y = band * 8;
        size_t o = ((size_t)y * 256 + 0) * 4;
        uint8_t er = (uint8_t)(band * 8);
        uint8_t eg = (uint8_t)(255 - er);
        uint8_t eb = (uint8_t)((er * 7) & 0xFF);
        assert(img[o + 0] == er && img[o + 1] == eg && img[o + 2] == eb);
    }
    assert(img[((size_t)128 * 256 + 128) * 4 + 0] == 0);
    assert(img[((size_t)128 * 256 + 255) * 4 + 0] == 255);
    uint8_t p0 = img[(size_t)(252) * 4 + 0];
    uint8_t p1 = img[(size_t)(253) * 4 + 0];
    uint8_t p2 = img[(size_t)(254) * 4 + 0];
    uint8_t p3 = img[(size_t)(255) * 4 + 0];
    assert(p0 != p1 && p1 != p2 && p2 != p3 && p0 != p3);
    std::printf("PASS: MakeTestImageRGBA\n");

    // 5. WriteBenchmarkReport extended telemetry & no benchmark score
    {
        bcn::ReportInfo rep;
        rep.platformLabel = "Host Unit Test";
        rep.gamePipelineName = "DOOM Eternal [id Tech 7]";
        rep.gpuName = "Test GPU";
        rep.driverDetail = "Vulkan 1.3 (id Tech 7)";
        rep.driverVersion = "31.0.101.5555";
        rep.shaderModel = "SPIR-V 1.5";
        rep.resolution = 512;
        rep.activeMode = bcn::MODE_BC5;
        rep.liveFps = 144.0;
        rep.liveOnePercentLowFps = 118.0;
        rep.textureSeed = 0xBC702026u;
        rep.sceneChecksum = "doom_et_normal_bc5:avg_rgba=0.250,0.300,0.350,1.000#deadbeef";
        rep.benchDone = true;
        rep.benchFps[bcn::MODE_BC5] = 120.0;
        bcn::FormatTelemetrySummary bc5Sum{};
        bc5Sum.valid = true;
        bc5Sum.avgFps = 120.0;
        bc5Sum.avgMs = 8.33;
        bc5Sum.onePercentLowFps = 95.0;
        bc5Sum.p99Ms = 10.52;
        bc5Sum.minMs = 7.80;
        bc5Sum.maxMs = 11.20;
        bc5Sum.measuredFrames = 180;
        bc5Sum.warmupFrames = 90;
        bc5Sum.seamFrames = 1;
        bc5Sum.diffuseVramBytes = 1048576;
        bc5Sum.normalVramBytes = 262144;
        bc5Sum.totalVramBytes = 1310720;
        bc5Sum.diffuseFmtLabel = "RGBA8 (kept)";
        bc5Sum.normalFmtLabel = "BC5_UNORM";
        rep.benchTelemetry[bcn::MODE_BC5] = bc5Sum;

        const char* repPath = "/tmp/bcn_report_unit_test.txt";
        assert(bcn::WriteBenchmarkReport(repPath, rep));
        std::ifstream ifs(repPath);
        std::string txt((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        std::remove(repPath);

        assert(txt.find("BCnBench Real-Game Pipeline Report (Host Unit Test)") != std::string::npos);
        assert(txt.find("Game Pipeline : DOOM Eternal [id Tech 7]") != std::string::npos);
        assert(txt.find("31.0.101.5555") != std::string::npos);
        assert(txt.find("SPIR-V 1.5") != std::string::npos);
        assert(txt.find("Resolution    : 512x512") != std::string::npos);
        assert(txt.find("0xBC702026") != std::string::npos);
        assert(txt.find("Active Mode   : BC5 (Normal)") != std::string::npos);
        assert(txt.find("Live FPS      : 144") != std::string::npos);
        assert(txt.find("RGBA8 (kept)") != std::string::npos);
        assert(txt.find("BC5_UNORM") != std::string::npos);
        assert(txt.find("No Score") != std::string::npos);
        assert(txt.find("doom_et_normal_bc5") != std::string::npos);
        std::printf("PASS: WriteBenchmarkReport\n");
    }

    // 6. DownsampleRgba2x2 and BuildMipChainFromMip0RGBA
    {
        std::vector<uint8_t> solid4x4(4 * 4 * 4);
        for (int i = 0; i < 16; i++) {
            solid4x4[i * 4 + 0] = 40;
            solid4x4[i * 4 + 1] = 120;
            solid4x4[i * 4 + 2] = 200;
            solid4x4[i * 4 + 3] = 250;
        }
        int dw = 0, dh = 0;
        std::vector<uint8_t> ds = bcn::DownsampleRgba2x2(solid4x4, 4, 4, &dw, &dh);
        assert(dw == 2 && dh == 2 && ds.size() == 2 * 2 * 4);
        for (int i = 0; i < 4; i++) {
            assert(ds[i * 4 + 0] == 40 && ds[i * 4 + 1] == 120 &&
                   ds[i * 4 + 2] == 200 && ds[i * 4 + 3] == 250);
        }

        // Box average rounding check on 2x2 -> 1x1: (1 + 2 + 3 + 4 + 2) / 4 = 3
        std::vector<uint8_t> box2x2 = {
            1, 0, 0, 255,   2, 0, 0, 255,
            3, 0, 0, 255,   4, 0, 0, 255
        };
        std::vector<uint8_t> ds1 = bcn::DownsampleRgba2x2(box2x2, 2, 2, &dw, &dh);
        assert(dw == 1 && dh == 1 && ds1[0] == 3 && ds1[3] == 255);

        auto chain = bcn::BuildMipChainFromMip0RGBA(256, 256, 9);
        assert(chain.size() == 9);
        std::vector<uint8_t> raw0 = bcn::MakeTestImageRGBA(256, 256);
        assert(chain[0].w == 256 && chain[0].h == 256 && chain[0].rgba == raw0);
        for (int m = 1; m < 9; m++) {
            assert(chain[m].w == (256 >> m) && chain[m].h == (256 >> m));
            assert(chain[m].rgba.size() == (size_t)chain[m].w * (size_t)chain[m].h * 4u);
        }
        // Mip 1 derives from mip 0 (differs from MakeTestImageRGBA(128, 128) whose bands match full-res spacing)
        assert(chain[1].rgba != bcn::MakeTestImageRGBA(128, 128));

        auto oddChain = bcn::BuildMipChainFromMip0RGBA(7, 3, 3);
        assert(oddChain.size() == 3);
        assert(oddChain[0].w == 7 && oddChain[0].h == 3);
        assert(oddChain[1].w == 3 && oddChain[1].h == 1);
        assert(oddChain[2].w == 1 && oddChain[2].h == 1);
        std::printf("PASS: DownsampleRgba2x2 & BuildMipChainFromMip0RGBA\n");
    }

    return 0;
}
