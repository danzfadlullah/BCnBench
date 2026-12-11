// Host unit tests for bcn_verify (reference decode & delta)
#include "../bcn_verify.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static bool Near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

int main() {
    // 1. FmtBlockBytes
    assert(bcn::FmtBlockBytes(bcn::FMT_BC1) == 8);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC4U) == 8);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC4S) == 8);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC2) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC3) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC5U) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC5S) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC6HU) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC6HS) == 16);
    assert(bcn::FmtBlockBytes(bcn::FMT_BC7) == 16);
    std::printf("PASS: FmtBlockBytes\n");

    // 2. BC1 solid red
    const uint8_t red_bc1[8] = {0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0};
    bcn::RefImage ref;
    assert(bcn::DecodeReference(bcn::FMT_BC1, red_bc1, sizeof(red_bc1), 4, 4, 8, &ref));
    assert(!ref.snorm);
    assert(ref.w == 4 && ref.h == 4);
    for (int i = 0; i < 16; i++) {
        assert(Near(ref.rgba[i * 4 + 0], 1.0f));
        assert(Near(ref.rgba[i * 4 + 1], 0.0f));
        assert(Near(ref.rgba[i * 4 + 2], 0.0f));
        assert(Near(ref.rgba[i * 4 + 3], 1.0f));
    }
    std::printf("PASS: BC1 solid red\n");

    // 3. BC1 4-colour ramp (c0=white, c1=black, row0 indices 0,1,2,3 -> 0b11_10_01_00 = 0xE4)
    const uint8_t ramp_bc1[8] = {0xFF, 0xFF, 0x00, 0x00, 0xE4, 0xE4, 0xE4, 0xE4};
    assert(bcn::DecodeReference(bcn::FMT_BC1, ramp_bc1, sizeof(ramp_bc1), 4, 4, 8, &ref));
    assert(Near(ref.rgba[0 * 4 + 0], 1.0f, 1.0f / 255.0f));
    assert(Near(ref.rgba[1 * 4 + 0], 0.0f, 1.0f / 255.0f));
    assert(Near(ref.rgba[2 * 4 + 0], 2.0f / 3.0f, 1.0f / 255.0f));
    assert(Near(ref.rgba[3 * 4 + 0], 1.0f / 3.0f, 1.0f / 255.0f));
    std::printf("PASS: BC1 4-colour interpolation\n");

    // 4. BC4 UNORM: e0=255, e1=0, 8-value mode with indices 0..7 in texels 0..7 and 8..15
    const uint8_t bc4u[8] = {255, 0, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA};
    assert(bcn::DecodeReference(bcn::FMT_BC4U, bc4u, sizeof(bc4u), 4, 4, 8, &ref));
    assert(!ref.snorm);
    const float eps4u = 1.0f / 255.0f + 1e-4f;
    assert(Near(ref.rgba[0 * 4 + 0], 1.0f, eps4u));
    assert(Near(ref.rgba[1 * 4 + 0], 0.0f, eps4u));
    assert(Near(ref.rgba[2 * 4 + 0], 6.0f / 7.0f, eps4u));
    assert(Near(ref.rgba[3 * 4 + 0], 5.0f / 7.0f, eps4u));
    assert(Near(ref.rgba[4 * 4 + 0], 4.0f / 7.0f, eps4u));
    assert(Near(ref.rgba[5 * 4 + 0], 3.0f / 7.0f, eps4u));
    assert(Near(ref.rgba[6 * 4 + 0], 2.0f / 7.0f, eps4u));
    assert(Near(ref.rgba[7 * 4 + 0], 1.0f / 7.0f, eps4u));
    std::printf("PASS: BC4 UNORM decode\n");

    // 5. BC4 SNORM: e0=127, e1=-127 (0x81), 8-value mode with indices 0..7
    const uint8_t bc4s[8] = {127, 0x81, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA};
    assert(bcn::DecodeReference(bcn::FMT_BC4S, bc4s, sizeof(bc4s), 4, 4, 8, &ref));
    assert(ref.snorm);
    assert(Near(ref.rgba[0 * 4 + 0],  1.0f));
    assert(Near(ref.rgba[1 * 4 + 0], -1.0f));
    assert(Near(ref.rgba[2 * 4 + 0],  5.0f / 7.0f));
    assert(Near(ref.rgba[3 * 4 + 0],  3.0f / 7.0f));
    assert(Near(ref.rgba[4 * 4 + 0],  1.0f / 7.0f));
    assert(Near(ref.rgba[5 * 4 + 0], -1.0f / 7.0f));
    assert(Near(ref.rgba[6 * 4 + 0], -3.0f / 7.0f));
    assert(Near(ref.rgba[7 * 4 + 0], -5.0f / 7.0f));
    // Replicated into R,G,B; A=1
    assert(Near(ref.rgba[2 * 4 + 1], 5.0f / 7.0f));
    assert(Near(ref.rgba[2 * 4 + 2], 5.0f / 7.0f));
    assert(Near(ref.rgba[2 * 4 + 3], 1.0f));
    std::printf("PASS: BC4 SNORM decode\n");

    // 6. Too-small buffer rejected
    assert(!bcn::DecodeReference(bcn::FMT_BC1, red_bc1, 7, 4, 4, 8, &ref));
    assert(!bcn::DecodeReference(bcn::FMT_BC3, red_bc1, 8, 4, 4, 16, &ref));
    std::printf("PASS: Truncated buffer rejection\n");

    // 7. ComputeDelta zero, +0.25 offset, and SNORM_REMAP_2U_MINUS_1
    assert(bcn::DecodeReference(bcn::FMT_BC1, red_bc1, sizeof(red_bc1), 4, 4, 8, &ref));
    std::vector<float> gpu = ref.rgba;
    bcn::Delta d0 = bcn::ComputeDelta(gpu.data(), 4, 4, 16, ref, bcn::ChannelsRGBA(), bcn::SNORM_NONE);
    assert(d0.pixels == 16);
    assert(Near(d0.max_v[0], 0.0f) && Near(d0.max_v[1], 0.0f) && Near(d0.max_v[2], 0.0f) && Near(d0.max_v[3], 0.0f));

    gpu[0] -= 0.25f;
    bcn::Delta d1 = bcn::ComputeDelta(gpu.data(), 4, 4, 16, ref, bcn::ChannelsRGB(), bcn::SNORM_NONE);
    assert(d1.pixels == 16);
    assert(Near(d1.max_v[0], 0.25f));
    assert(Near(d1.max_v[1], 0.0f));

    // SNORM remap test: ref has -1.0 (t3) and +1.0 (t0) in bc4s
    assert(bcn::DecodeReference(bcn::FMT_BC4S, bc4s, sizeof(bc4s), 4, 4, 8, &ref));
    std::vector<float> gpuUnorm(16 * 4, 0.5f);
    for (int i = 0; i < 16; i++) {
        float u = (ref.rgba[i * 4 + 0] + 1.0f) * 0.5f;
        gpuUnorm[i * 4 + 0] = u;
        gpuUnorm[i * 4 + 1] = u;
        gpuUnorm[i * 4 + 2] = u;
        gpuUnorm[i * 4 + 3] = 1.0f;
    }
    // Texel 1 has ref -1.0 -> u = 0.0 -> 2*u - 1 = -1.0; texel 0 has ref +1.0 -> u = 1.0 -> 2*u - 1 = +1.0
    assert(Near(gpuUnorm[1 * 4 + 0], 0.0f));
    assert(Near(gpuUnorm[0 * 4 + 0], 1.0f));
    bcn::Delta dSnorm = bcn::ComputeDelta(gpuUnorm.data(), 4, 4, 16, ref, bcn::ChannelsRGB(), bcn::SNORM_REMAP_2U_MINUS_1);
    assert(Near(dSnorm.max_v[0], 0.0f));
    std::printf("PASS: ComputeDelta & SNORM remap\n");

    // 8. ComputeSplitDelta for odd-size interior vs edge ring separation
    {
        auto makeZeroRef = [](int w, int h) {
            bcn::RefImage r;
            r.w = w;
            r.h = h;
            r.snorm = false;
            r.rgba.assign((size_t)w * (size_t)h * 4u, 0.5f);
            return r;
        };

        // 7x3: alignH = 0 (height < one block), so every texel is in a
        // partial block -> edge-only (interior = 0, edge = 21 px)
        bcn::RefImage ref7x3 = makeZeroRef(7, 3);
        std::vector<float> gpu7x3 = ref7x3.rgba;
        gpu7x3[0] += 0.10f;                    // outer corner (0,0) -> edge
        gpu7x3[(1 * 7 + 3) * 4 + 0] += 0.02f;  // interior (3,1) -> interior
        bcn::SplitDelta sd7 = bcn::ComputeSplitDelta(gpu7x3.data(), 7, 3, 7 * 4, ref7x3,
                                                     bcn::ChannelsRGB(), bcn::SNORM_NONE);
        assert(sd7.interior_pixels == 0 && sd7.edge_pixels == 21);
        assert(Near(sd7.interior.max_v[0], 0.0f));
        assert(Near(sd7.edge.max_v[0], 0.10f));
        assert(Near(sd7.full.max_v[0], 0.10f));

        // 15x17: w>=5 && h>=5 -> outer 1px ring + partial-block border (x>=12 or y>=16)
        // Interior = x=1..11 (11) * y=1..15 (15) = 165 px, edge = 255 - 165 = 90 px
        bcn::RefImage ref15x17 = makeZeroRef(15, 17);
        std::vector<float> gpu15x17 = ref15x17.rgba;
        gpu15x17[(10 * 15 + 13) * 4 + 0] += 0.08f; // partial block column x=13 -> edge
        gpu15x17[(5 * 15 + 5) * 4 + 0] += 0.01f;   // interior (5,5)
        bcn::SplitDelta sd15 = bcn::ComputeSplitDelta(gpu15x17.data(), 15, 17, 15 * 4, ref15x17,
                                                      bcn::ChannelsRGB(), bcn::SNORM_NONE);
        assert(sd15.interior_pixels == 165 && sd15.edge_pixels == 90);
        assert(Near(sd15.interior.max_v[0], 0.01f));
        assert(Near(sd15.edge.max_v[0], 0.08f));

        // 130x66: interior x=1..127 (127) * y=1..63 (63) = 8001 px, edge = 8580 - 8001 = 579 px
        bcn::RefImage ref130 = makeZeroRef(130, 66);
        std::vector<float> gpu130 = ref130.rgba;
        gpu130[(64 * 130 + 64) * 4 + 0] += 0.09f; // partial block row y=64 -> edge
        bcn::SplitDelta sd130 = bcn::ComputeSplitDelta(gpu130.data(), 130, 66, 130 * 4, ref130,
                                                       bcn::ChannelsRGB(), bcn::SNORM_NONE);
        assert(sd130.interior_pixels == 8001 && sd130.edge_pixels == 579);
        assert(Near(sd130.interior.max_v[0], 0.0f));
        assert(Near(sd130.edge.max_v[0], 0.09f));

        // 2x2: edge-only (interior_pixels == 0)
        bcn::RefImage ref2 = makeZeroRef(2, 2);
        bcn::SplitDelta sd2 = bcn::ComputeSplitDelta(ref2.rgba.data(), 2, 2, 2 * 4, ref2,
                                                     bcn::ChannelsRGB(), bcn::SNORM_NONE);
        assert(sd2.interior_pixels == 0 && sd2.edge_pixels == 4);
        std::printf("PASS: ComputeSplitDelta\n");
    }

    return 0;
}
