// bcn_zip_bundle_test.cpp — Pure C++ Host Tests for Zero-Dependency ZIP Bundle Writer
#include "../bcn_zip_bundle.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

static uint16_t Rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t Rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

int main() {
    // 1. Filenames
    assert(std::string(bcn::UnifiedBundleFilename("x64")) == "BCnBench_Suite_x64_Bundle.zip");
    assert(std::string(bcn::UnifiedBundleFilename("x32")) == "BCnBench_Suite_x32_Bundle.zip");

    // 2. Standard IEEE 802.3 CRC-32 vectors
    const char* vec = "123456789";
    assert(bcn::ZipCrc32(reinterpret_cast<const uint8_t*>(vec), 9) == 0xCBF43926u);
    assert(bcn::ZipCrc32(nullptr, 0) == 0u);

    // 3. Normalization & archive path helpers
    assert(bcn::NormalizeZipEntryPath(".\\logs//dx9\\test.log/") == "logs/dx9/test.log");
    assert(bcn::MakeApiResultArchivePath("BCnBench_DX11_x64_RESULT.txt") == "results/BCnBench_DX11_x64_RESULT.txt");
    assert(bcn::MakeApiCapsArchivePath("BCnBench_DX9_x64_Caps.txt") == "caps/BCnBench_DX9_x64_Caps.txt");
    assert(bcn::MakeApiLogArchivePath("DX11", "BCnBench_x64_dxgi.log") == "logs/dx11_BCnBench_x64_dxgi.log");
    assert(bcn::MakeDumpArchivePath("BCnBench_Dumps\\shot.png") == "BCnBench_Dumps/shot.png");

    // 4. Wrapper log matcher
    assert(bcn::IsWrapperLogFilename("dxgi.log"));
    assert(bcn::IsWrapperLogFilename("BCnBench_x64_d3d11.log"));
    assert(bcn::IsWrapperLogFilename("BCnBench_VKD3D_dx12.log"));
    assert(bcn::IsWrapperLogFilename("MyTool_d3d9.log", "MyTool"));
    assert(bcn::IsWrapperLogFilename("MyTool_custom.log", "MyTool"));
    assert(!bcn::IsWrapperLogFilename("unrelated_app.log", "BCnBench_x64"));
    assert(!bcn::IsWrapperLogFilename("BCnBench_Suite_x64_Report.txt", "BCnBench_x64"));

    // 5. Manifest section
    std::string man = bcn::AppendBundleManifestSection("HEADER\r\n", {
        "BCnBench_Suite_x64_Report.txt",
        "results/BCnBench_DX11_x64_RESULT.txt",
        "BCnBench_Dumps/shot.png"
    });
    assert(man.find("--- Bundle Contents (3 files) ---") != std::string::npos);
    assert(man.find("  * results/BCnBench_DX11_x64_RESULT.txt") != std::string::npos);
    for (unsigned char c : man) {
        assert(c == '\r' || c == '\n' || (c >= 0x20 && c <= 0x7E));
    }

    // 6. Full ZIP construction, deduplication, binary + empty entries & parser round-trip
    std::vector<bcn::ZipBundleEntry> entries;
    bcn::AddTextZipEntry(entries, "BCnBench_Suite_x64_Report.txt", man);
    bcn::AddTextZipEntry(entries, "results/BCnBench_DX11_x64_RESULT.txt", "SUMMARY pass=1 fail=0 exit=0\r\n");
    bcn::AddTextZipEntry(entries, "logs/dx11_dxgi.log", "old");
    bcn::AddTextZipEntry(entries, "logs/dx11_dxgi.log", "info: DXVK: v2.5.1\n"); // overwrite duplicate

    bcn::ZipBundleEntry pngEntry;
    pngEntry.archivePath = "BCnBench_Dumps/shot.png";
    pngEntry.data = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0xFF, 0x42 };
    entries.push_back(pngEntry);

    bcn::ZipBundleEntry emptyEntry;
    emptyEntry.archivePath = "logs/dx9_empty.log";
    entries.push_back(emptyEntry);

    std::vector<uint8_t> zipBytes = bcn::BuildZipArchiveBytes(entries, 1770000000);
    assert(bcn::ValidateZipArchiveBytes(zipBytes, 5)); // 6 pushed, 1 duplicate merged -> 5

    // Verify every entry in Central Directory matches its Local File Header and payload CRC-32
    size_t eocdOff = zipBytes.size() - 22u;
    uint32_t cdSize = Rd32(zipBytes.data() + eocdOff + 12u);
    uint32_t cdOff = Rd32(zipBytes.data() + eocdOff + 16u);
    assert(cdOff + cdSize == eocdOff);

    size_t cur = cdOff;
    bool sawPng = false;
    bool sawUpdatedLog = false;
    bool sawEmpty = false;
    for (int i = 0; i < 5; i++) {
        assert(Rd32(zipBytes.data() + cur) == 0x02014B50u);
        uint16_t method = Rd16(zipBytes.data() + cur + 10u);
        uint32_t crc = Rd32(zipBytes.data() + cur + 16u);
        uint32_t compSz = Rd32(zipBytes.data() + cur + 20u);
        uint32_t uncompSz = Rd32(zipBytes.data() + cur + 24u);
        uint16_t nlen = Rd16(zipBytes.data() + cur + 28u);
        uint32_t lOff = Rd32(zipBytes.data() + cur + 42u);
        assert(method == 0u);
        assert(compSz == uncompSz);

        std::string name(reinterpret_cast<const char*>(zipBytes.data() + cur + 46u), nlen);
        assert(Rd32(zipBytes.data() + lOff) == 0x04034B50u);
        uint16_t lNlen = Rd16(zipBytes.data() + lOff + 26u);
        uint16_t lElen = Rd16(zipBytes.data() + lOff + 28u);
        const uint8_t* payload = zipBytes.data() + lOff + 30u + lNlen + lElen;
        assert(bcn::ZipCrc32(payload, compSz) == crc);

        if (name == "BCnBench_Dumps/shot.png") {
            sawPng = true;
            assert(compSz == pngEntry.data.size());
            assert(std::memcmp(payload, pngEntry.data.data(), compSz) == 0);
        } else if (name == "logs/dx11_dxgi.log") {
            sawUpdatedLog = true;
            std::string logStr(reinterpret_cast<const char*>(payload), compSz);
            assert(logStr == "info: DXVK: v2.5.1\n");
        } else if (name == "logs/dx9_empty.log") {
            sawEmpty = true;
            assert(compSz == 0);
        }
        cur += 46u + nlen;
    }
    assert(sawPng && sawUpdatedLog && sawEmpty);

    // 7. Atomic file write + cleanup verification
    const char* testZipPath = "/tmp/bcn_test_bundle.zip";
    const char* testTmpPath = "/tmp/bcn_test_bundle.zip.tmp";
    std::remove(testZipPath);
    std::remove(testTmpPath);
    assert(bcn::WriteZipArchiveAtomic(testZipPath, entries, 1770000000));

    std::vector<uint8_t> readBack;
    assert(bcn::ReadBinaryFile(testZipPath, &readBack));
    assert(readBack == zipBytes);
    assert(bcn::ValidateZipArchiveBytes(readBack, 5));

    // Temp file must not linger after atomic rename
    std::vector<uint8_t> tmpCheck;
    assert(!bcn::ReadBinaryFile(testTmpPath, &tmpCheck));
    std::remove(testZipPath);

    // Nonexistent directory must return false cleanly
    assert(!bcn::WriteZipArchiveAtomic("/nonexistent_dir_bcn_12345/out.zip", entries));

    std::printf("bcn_zip_bundle_test: ALL PASS\n");
    return 0;
}
