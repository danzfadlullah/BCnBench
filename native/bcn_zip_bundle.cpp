// bcn_zip_bundle.cpp — Zero-dependency standard ZIP (STORE + CRC-32) archive writer & Run All bundle helpers
#include "bcn_zip_bundle.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace bcn {

namespace {

static void AppendLe16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

static void AppendLe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

static uint16_t ReadLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t ReadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static std::string ExtractBasename(const std::string& p) {
    size_t pos = p.find_last_of("\\/");
    return (pos == std::string::npos) ? p : p.substr(pos + 1);
}

static std::string ToLowerAsciiZip(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

static bool HasNonAscii(const std::string& s) {
    for (unsigned char c : s) {
        if (c >= 0x80u) return true;
    }
    return false;
}

static void ComputeDosDateTime(std::time_t t, uint16_t* outTime, uint16_t* outDate) {
    if (t <= 0) t = std::time(nullptr);
    std::tm tmBuf{};
    std::tm* ptm = nullptr;
#if defined(_WIN32)
    if (localtime_s(&tmBuf, &t) == 0) ptm = &tmBuf;
#else
    ptm = localtime_r(&t, &tmBuf);
#endif
    if (!ptm) {
        *outTime = 0;
        *outDate = (uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1);
        return;
    }
    int year = ptm->tm_year + 1900;
    if (year < 1980) year = 1980;
    if (year > 2107) year = 2107;
    int mon = ptm->tm_mon + 1;
    int day = ptm->tm_mday;
    int hour = ptm->tm_hour;
    int min = ptm->tm_min;
    int sec = ptm->tm_sec / 2;
    *outTime = static_cast<uint16_t>(((hour & 0x1F) << 11) | ((min & 0x3F) << 5) | (sec & 0x1F));
    *outDate = static_cast<uint16_t>((((year - 1980) & 0x7F) << 9) | ((mon & 0x0F) << 5) | (day & 0x1F));
}

} // namespace

uint32_t ZipCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    if (!data || size == 0) return 0u;
    for (size_t i = 0; i < size; i++) {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

std::string NormalizeZipEntryPath(const std::string& path) {
    std::string out;
    out.reserve(path.size());
    bool prevSlash = false;
    for (char ch : path) {
        char c = (ch == '\\') ? '/' : ch;
        if (c == '/') {
            if (!out.empty() && !prevSlash) {
                out.push_back('/');
                prevSlash = true;
            }
        } else {
            out.push_back(c);
            prevSlash = false;
        }
    }
    while (out.rfind("./", 0) == 0) {
        out = out.substr(2);
    }
    while (!out.empty() && out.back() == '/') {
        out.pop_back();
    }
    return out;
}

std::string MakeApiResultArchivePath(const std::string& resultFilename) {
    std::string base = ExtractBasename(resultFilename);
    return base.empty() ? std::string() : (std::string("results/") + base);
}

std::string MakeApiCapsArchivePath(const std::string& capsFilename) {
    std::string base = ExtractBasename(capsFilename);
    return base.empty() ? std::string() : (std::string("caps/") + base);
}

std::string MakeApiLogArchivePath(const std::string& apiTag, const std::string& logFilename) {
    std::string base = ExtractBasename(logFilename);
    if (base.empty()) return "";
    std::string lowApi = ToLowerAsciiZip(apiTag);
    if (lowApi.empty()) lowApi = "api";
    return std::string("logs/") + lowApi + "_" + base;
}

std::string MakeDumpArchivePath(const std::string& dumpFilename) {
    std::string base = ExtractBasename(dumpFilename);
    return base.empty() ? std::string() : (std::string("BCnBench_Dumps/") + base);
}

bool IsWrapperLogFilename(const std::string& filename, const std::string& exePrefix) {
    std::string base = ToLowerAsciiZip(ExtractBasename(filename));
    if (base.size() < 5 || base.rfind(".log") != base.size() - 4) return false;
    if (base == "dxgi.log" || base == "d3d9.log" || base == "d3d11.log" ||
        base == "d3d12.log" || base == "vkd3d-proton.log") {
        return true;
    }
    if (base.rfind("bcnbench_dxvk_", 0) == 0 || base.rfind("bcnbench_vkd3d_", 0) == 0) {
        return true;
    }
    auto endsWith = [&](const char* sfx) {
        size_t slen = std::strlen(sfx);
        return base.size() >= slen && base.compare(base.size() - slen, slen, sfx) == 0;
    };
    if (endsWith("_dxgi.log") || endsWith("_d3d9.log") ||
        endsWith("_d3d11.log") || endsWith("_d3d12.log")) {
        return true;
    }
    if (!exePrefix.empty()) {
        std::string pfx = ToLowerAsciiZip(exePrefix) + "_";
        if (base.rfind(pfx, 0) == 0) return true;
    }
    return false;
}

std::string AppendBundleManifestSection(const std::string& reportBody,
                                        const std::vector<std::string>& archivePaths) {
    std::string out = reportBody;
    if (!out.empty() && out.back() != '\n') out += "\r\n";
    out += "\r\n--- Bundle Contents (";
    out += std::to_string(archivePaths.size());
    out += " files) ---\r\n";
    for (const auto& p : archivePaths) {
        std::string norm = NormalizeZipEntryPath(p);
        out += "  * ";
        for (unsigned char c : norm) {
            if (c >= 0x20 && c <= 0x7E) out.push_back(static_cast<char>(c));
            else out.push_back('?');
        }
        out += "\r\n";
    }
    return out;
}

void AddTextZipEntry(std::vector<ZipBundleEntry>& entries,
                     const std::string& archivePath,
                     const std::string& text) {
    ZipBundleEntry e;
    e.archivePath = NormalizeZipEntryPath(archivePath);
    if (e.archivePath.empty()) return;
    e.data.assign(text.begin(), text.end());
    entries.push_back(std::move(e));
}

bool ReadBinaryFile(const char* diskPath, std::vector<uint8_t>* out) {
    if (!out) return false;
    out->clear();
    if (!diskPath || diskPath[0] == '\0') return false;
    std::ifstream ifs(diskPath, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz < 0) return false;
    out->resize(static_cast<size_t>(sz));
    if (sz > 0) {
        ifs.seekg(0, std::ios::beg);
        if (!ifs.read(reinterpret_cast<char*>(out->data()), sz)) {
            out->clear();
            return false;
        }
    }
    return true;
}

bool ReadFileToZipEntry(const char* diskPath,
                        const std::string& archivePath,
                        ZipBundleEntry* out) {
    if (!out) return false;
    out->archivePath = NormalizeZipEntryPath(archivePath);
    if (out->archivePath.empty()) return false;
    return ReadBinaryFile(diskPath, &out->data);
}

std::vector<uint8_t> BuildZipArchiveBytes(const std::vector<ZipBundleEntry>& entries,
                                          std::time_t modTime) {
    // Deduplicate normalized paths, keeping the latest payload in order of first appearance.
    std::vector<ZipBundleEntry> dedup;
    dedup.reserve(entries.size());
    std::unordered_map<std::string, size_t> indexByPath;
    for (const auto& raw : entries) {
        std::string norm = NormalizeZipEntryPath(raw.archivePath);
        if (norm.empty() || norm.size() > 0xFFFFu) continue;
        auto it = indexByPath.find(norm);
        if (it != indexByPath.end()) {
            dedup[it->second].data = raw.data;
        } else {
            indexByPath[norm] = dedup.size();
            dedup.push_back(ZipBundleEntry{ norm, raw.data });
        }
    }

    uint16_t dosTime = 0, dosDate = 0;
    ComputeDosDateTime(modTime, &dosTime, &dosDate);

    struct CentralRec {
        std::string name;
        uint16_t flags = 0;
        uint32_t crc32 = 0;
        uint32_t size = 0;
        uint32_t localOffset = 0;
    };

    std::vector<uint8_t> out;
    std::vector<CentralRec> central;
    central.reserve(dedup.size());

    for (const auto& e : dedup) {
        if (e.data.size() > 0xFFFFFFFFull || out.size() > 0xFFFFFFFFull) {
            return {};
        }
        CentralRec rec;
        rec.name = e.archivePath;
        rec.flags = HasNonAscii(rec.name) ? 0x0800u : 0x0000u;
        rec.crc32 = ZipCrc32(e.data.data(), e.data.size());
        rec.size = static_cast<uint32_t>(e.data.size());
        rec.localOffset = static_cast<uint32_t>(out.size());

        uint16_t nameLen = static_cast<uint16_t>(rec.name.size());
        // Local file header (30 bytes)
        AppendLe32(out, 0x04034B50u);
        AppendLe16(out, 20u);          // version needed to extract (2.0)
        AppendLe16(out, rec.flags);    // general purpose bit flag
        AppendLe16(out, 0u);           // compression method: 0 (STORE)
        AppendLe16(out, dosTime);
        AppendLe16(out, dosDate);
        AppendLe32(out, rec.crc32);
        AppendLe32(out, rec.size);     // compressed size
        AppendLe32(out, rec.size);     // uncompressed size
        AppendLe16(out, nameLen);
        AppendLe16(out, 0u);           // extra field length
        out.insert(out.end(), rec.name.begin(), rec.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());

        central.push_back(std::move(rec));
    }

    uint32_t cdOffset = static_cast<uint32_t>(out.size());
    for (const auto& rec : central) {
        uint16_t nameLen = static_cast<uint16_t>(rec.name.size());
        // Central directory file header (46 bytes)
        AppendLe32(out, 0x02014B50u);
        AppendLe16(out, 20u);          // version made by (MS-DOS, 2.0)
        AppendLe16(out, 20u);          // version needed to extract
        AppendLe16(out, rec.flags);
        AppendLe16(out, 0u);           // compression method: STORE
        AppendLe16(out, dosTime);
        AppendLe16(out, dosDate);
        AppendLe32(out, rec.crc32);
        AppendLe32(out, rec.size);
        AppendLe32(out, rec.size);
        AppendLe16(out, nameLen);
        AppendLe16(out, 0u);           // extra len
        AppendLe16(out, 0u);           // comment len
        AppendLe16(out, 0u);           // disk number start
        AppendLe16(out, 0u);           // internal file attrs
        AppendLe32(out, 0x20u);        // external file attrs (archive bit)
        AppendLe32(out, rec.localOffset);
        out.insert(out.end(), rec.name.begin(), rec.name.end());
    }

    uint32_t cdSize = static_cast<uint32_t>(out.size()) - cdOffset;
    uint16_t totalEntries = static_cast<uint16_t>(central.size());

    // End of central directory record (22 bytes)
    AppendLe32(out, 0x06054B50u);
    AppendLe16(out, 0u);               // number of this disk
    AppendLe16(out, 0u);               // disk where central directory starts
    AppendLe16(out, totalEntries);
    AppendLe16(out, totalEntries);
    AppendLe32(out, cdSize);
    AppendLe32(out, cdOffset);
    AppendLe16(out, 0u);               // ZIP file comment length

    return out;
}

bool ValidateZipArchiveBytes(const std::vector<uint8_t>& zipBytes,
                             size_t expectedEntryCount) {
    if (zipBytes.size() < 22u) return false;
    size_t eocdOff = zipBytes.size() - 22u;
    if (ReadLe32(zipBytes.data() + eocdOff) != 0x06054B50u) return false;

    uint16_t countDisk = ReadLe16(zipBytes.data() + eocdOff + 8u);
    uint16_t countTotal = ReadLe16(zipBytes.data() + eocdOff + 10u);
    uint32_t cdSize = ReadLe32(zipBytes.data() + eocdOff + 12u);
    uint32_t cdOffset = ReadLe32(zipBytes.data() + eocdOff + 16u);
    if (countDisk != countTotal || countTotal != expectedEntryCount) return false;
    if (static_cast<size_t>(cdOffset) + static_cast<size_t>(cdSize) != eocdOff) return false;

    size_t cur = cdOffset;
    for (uint16_t i = 0; i < countTotal; i++) {
        if (cur + 46u > eocdOff) return false;
        if (ReadLe32(zipBytes.data() + cur) != 0x02014B50u) return false;
        uint16_t nameLen = ReadLe16(zipBytes.data() + cur + 28u);
        uint16_t extraLen = ReadLe16(zipBytes.data() + cur + 30u);
        uint16_t cmtLen = ReadLe16(zipBytes.data() + cur + 32u);
        uint32_t localOff = ReadLe32(zipBytes.data() + cur + 42u);
        if (localOff + 30u > cdOffset) return false;
        if (ReadLe32(zipBytes.data() + localOff) != 0x04034B50u) return false;
        cur += 46u + nameLen + extraLen + cmtLen;
    }
    return cur == eocdOff;
}

bool WriteZipArchiveAtomic(const char* destPath,
                           const std::vector<ZipBundleEntry>& entries,
                           std::time_t modTime) {
    if (!destPath || destPath[0] == '\0' || entries.empty()) return false;
    std::vector<uint8_t> zipBytes = BuildZipArchiveBytes(entries, modTime);
    if (zipBytes.empty()) return false;

    // Count unique valid entries to match ValidateZipArchiveBytes
    std::unordered_map<std::string, bool> uniq;
    for (const auto& e : entries) {
        std::string norm = NormalizeZipEntryPath(e.archivePath);
        if (!norm.empty() && norm.size() <= 0xFFFFu) uniq[norm] = true;
    }
    if (uniq.empty() || !ValidateZipArchiveBytes(zipBytes, uniq.size())) {
        return false;
    }

    std::string tmpPath = std::string(destPath) + ".tmp";
    std::FILE* fp = std::fopen(tmpPath.c_str(), "wb");
    if (!fp) return false;
    size_t written = std::fwrite(zipBytes.data(), 1, zipBytes.size(), fp);
    bool flushOk = (std::fflush(fp) == 0);
    std::fclose(fp);

    if (written != zipBytes.size() || !flushOk) {
        std::remove(tmpPath.c_str());
        return false;
    }

    // Read back size check before replacing target archive
    std::vector<uint8_t> checkBytes;
    if (!ReadBinaryFile(tmpPath.c_str(), &checkBytes) ||
        checkBytes.size() != zipBytes.size() ||
        !ValidateZipArchiveBytes(checkBytes, uniq.size())) {
        std::remove(tmpPath.c_str());
        return false;
    }

    std::remove(destPath);
    if (std::rename(tmpPath.c_str(), destPath) != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

} // namespace bcn
