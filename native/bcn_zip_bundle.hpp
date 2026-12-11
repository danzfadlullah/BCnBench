// bcn_zip_bundle.hpp — Zero-dependency standard ZIP (STORE + CRC-32) archive writer & Run All bundle helpers
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace bcn {

inline const char* UnifiedBundleFilename(const char* archTag) {
    if (archTag && std::strcmp(archTag, "linux_x64") == 0) {
        return "BCnBench_Suite_Linux_x64_Bundle.zip";
    }
    if (archTag && archTag[0] == 'x' && archTag[1] == '3' && archTag[2] == '2') {
        return "BCnBench_Suite_x32_Bundle.zip";
    }
    return "BCnBench_Suite_x64_Bundle.zip";
}

struct ZipBundleEntry {
    std::string archivePath;
    std::vector<uint8_t> data;
};

uint32_t ZipCrc32(const uint8_t* data, size_t size);
std::string NormalizeZipEntryPath(const std::string& path);

std::string MakeApiResultArchivePath(const std::string& resultFilename);
std::string MakeApiCapsArchivePath(const std::string& capsFilename);
std::string MakeApiLogArchivePath(const std::string& apiTag, const std::string& logFilename);
std::string MakeDumpArchivePath(const std::string& dumpFilename);
bool IsWrapperLogFilename(const std::string& filename, const std::string& exePrefix = "");

std::string AppendBundleManifestSection(const std::string& reportBody,
                                        const std::vector<std::string>& archivePaths);

void AddTextZipEntry(std::vector<ZipBundleEntry>& entries,
                     const std::string& archivePath,
                     const std::string& text);

bool ReadBinaryFile(const char* diskPath, std::vector<uint8_t>* out);

bool ReadFileToZipEntry(const char* diskPath,
                        const std::string& archivePath,
                        ZipBundleEntry* out);

std::vector<uint8_t> BuildZipArchiveBytes(const std::vector<ZipBundleEntry>& entries,
                                          std::time_t modTime = 0);

bool ValidateZipArchiveBytes(const std::vector<uint8_t>& zipBytes,
                             size_t expectedEntryCount);

bool WriteZipArchiveAtomic(const char* destPath,
                           const std::vector<ZipBundleEntry>& entries,
                           std::time_t modTime = 0);

} // namespace bcn
