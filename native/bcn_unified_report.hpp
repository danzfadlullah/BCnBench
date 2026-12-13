// bcn_unified_report.hpp — Pure C++ DXVK Engage-Log Parser, Incremental RESULT Writer & Unified DXVK+VKD3D Report Aggregator
#pragma once

#include "bcn_options.hpp"
#include "bcn_result.hpp"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace bcn {

// =========================================================================
// Incremental ASCII File Writer (append + immediate flush per phase)
// =========================================================================
class IncrementalResultWriter {
public:
    IncrementalResultWriter() = default;
    ~IncrementalResultWriter() { Close(); }

    IncrementalResultWriter(const IncrementalResultWriter&) = delete;
    IncrementalResultWriter& operator=(const IncrementalResultWriter&) = delete;

    bool Open(const char* path);
    void WriteLine(const std::string& line);
    void Close();
    bool IsOpen() const { return fp_ != nullptr; }

private:
    std::FILE* fp_ = nullptr;
};

// =========================================================================
// DXVK / VKD3D Engage-Log Parser (Decision 4 & 6 honesty report)
// =========================================================================
struct DxvkEngageInfo {
    bool logFound = false;
    std::string logPath;
    std::string dxvkVersion = "unknown";
    std::string deviceName = "unknown";
    std::string gplStatus = "unknown";              // supported | not_supported | unknown
    std::string descriptorBufferStatus = "unknown"; // 1 | 0 | unknown
    bool foundConfigEnv = false;
};

DxvkEngageInfo ParseDxvkEngageLogText(const std::string& logText, bool logWasFound = true);
DxvkEngageInfo ParseDxvkEngageLogFile(const char* path);
void MergeDxvkEngageInfo(DxvkEngageInfo& dst, const DxvkEngageInfo& src);
DxvkEngageInfo CollectDxvkEngageInfoFromPaths(const std::vector<std::string>& candidatePaths);
std::string FormatEngageResultComment(const char* apiTag, const DxvkEngageInfo& info);

// =========================================================================
// Unified Cross-API Result Aggregation (DXVK DX9 + DXVK DX11 + VKD3D DX12)
// =========================================================================
struct ParsedApiResult {
    std::string apiTag;     // "DX9", "DX11", "DX12"
    std::string layerName;  // "DXVK-DX9", "DXVK-DX11", "VKD3D-DX12"
    std::string resultPath;
    bool fileFound = false;
    bool hasSummary = false;
    bool hasProcessExit = false;
    int processExitCode = 0;
    bool processDied = false;

    int pass = 0;
    int fail = 0;
    int skipped = 0;
    int requiredSkipped = 0;
    int notRun = 0;
    int limited = 0;
    int uploads = 0;
    int summaryExitCode = 0;

    std::string adapterName;
    std::string engageLine;
    std::string pipelineBurstNote;
    std::string vendorHacksNote;
    std::string modernVkd3dNote;
    std::string panprobeNote;
    std::string courtyardNote;
    std::vector<std::string> failedCases;
    std::vector<std::string> skippedCases;
};

ParsedApiResult ParseApiResultText(const std::string& apiTag,
                                   const std::string& text,
                                   bool fileFound = true,
                                   bool hasProcessExit = false,
                                   int processExitCode = 0);

ParsedApiResult LoadAndParseApiResultFile(const std::string& apiTag,
                                          const std::string& filePath,
                                          bool hasProcessExit = false,
                                          int processExitCode = 0);

std::string FormatUnifiedSuiteReport(const std::vector<ParsedApiResult>& entries,
                                     const char* archTag,
                                     bool heavyMode);

bool WriteUnifiedSuiteReportFile(const char* path,
                                 const std::vector<ParsedApiResult>& entries,
                                 const char* archTag,
                                 bool heavyMode);

inline const char* UnifiedReportFilename(const char* archTag) {
    if (archTag && std::strcmp(archTag, "linux_x64") == 0) {
        return "BCnBench_Suite_Linux_x64_Report.txt";
    }
    if (archTag && archTag[0] == 'x' && archTag[1] == '3' && archTag[2] == '2') {
        return "BCnBench_Suite_x32_Report.txt";
    }
    return "BCnBench_Suite_x64_Report.txt";
}

// =========================================================================
// Pure Host-Testable Device-Unavailable Schema Emitters (DX9, DX11, GL, VK)
// =========================================================================
using SimPhaseRecordFn = std::function<void(const ResultRow& row, bool requiredIfSkipped)>;

void AppendDx9DeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow);
void AppendDx11DeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow);
void AppendGlDeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow);
void AppendVkDeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow);
bool TryClassifyDx9Non4pxBcSkip(int w, int h, ResultRow& row);

} // namespace bcn

