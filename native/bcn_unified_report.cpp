// bcn_unified_report.cpp — Pure C++ DXVK Engage-Log Parser, Incremental RESULT Writer & Unified Aggregator
#include "bcn_unified_report.hpp"
#include "bcn_courtyard_verify.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace bcn {

// =========================================================================
// IncrementalResultWriter
// =========================================================================
bool IncrementalResultWriter::Open(const char* path) {
    Close();
    if (!path || path[0] == '\0') return false;
    fp_ = std::fopen(path, "wb");
    return fp_ != nullptr;
}

void IncrementalResultWriter::WriteLine(const std::string& line) {
    if (!fp_) return;
    std::fwrite(line.data(), 1, line.size(), fp_);
    std::fwrite("\r\n", 1, 2, fp_);
    std::fflush(fp_);
}

void IncrementalResultWriter::Close() {
    if (fp_) {
        std::fflush(fp_);
        std::fclose(fp_);
        fp_ = nullptr;
    }
}

// =========================================================================
// String Helpers (pure ASCII)
// =========================================================================
static std::string TrimAscii(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

static std::string SanitizeAsciiToken(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c == ' ') out.push_back('_');
        else if (c >= 0x21 && c <= 0x7E) out.push_back((char)c);
    }
    return out.empty() ? std::string("unknown") : out;
}

static std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = (char)std::tolower((unsigned char)c);
    return out;
}

static std::string ExtractKeyVal(const std::string& line, const char* keyEq) {
    size_t pos = line.find(keyEq);
    if (pos == std::string::npos) return "";
    size_t vs = pos + std::strlen(keyEq);
    size_t ve = vs;
    while (ve < line.size() && line[ve] != ' ' && line[ve] != '\t' && line[ve] != '\r' && line[ve] != '\n') {
        ve++;
    }
    return line.substr(vs, ve - vs);
}

static std::string ExtractAdapterVal(const std::string& line) {
    size_t pos = line.find("adapter=");
    if (pos == std::string::npos) return "";
    size_t vs = pos + 8;
    if (vs >= line.size()) return "";

    if (line[vs] == '"') {
        size_t endQ = line.find('"', vs + 1);
        if (endQ != std::string::npos) {
            return TrimAscii(line.substr(vs + 1, endQ - (vs + 1)));
        }
        vs++;
    }

    size_t i = vs;
    while (i < line.size()) {
        if (line[i] == ' ' || line[i] == '\t') {
            size_t j = i;
            while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) j++;
            if (j < line.size()) {
                size_t k = j;
                bool validStart = (std::isalpha((unsigned char)line[k]) || line[k] == '_');
                if (validStart) {
                    while (k < line.size() && (std::isalnum((unsigned char)line[k]) || line[k] == '_')) {
                        k++;
                    }
                    if (k > j && k < line.size() && line[k] == '=') {
                        break;
                    }
                }
            }
        }
        i++;
    }
    return TrimAscii(line.substr(vs, i - vs));
}

// =========================================================================
// DXVK Engage-Log Parser
// =========================================================================
DxvkEngageInfo ParseDxvkEngageLogText(const std::string& logText, bool logWasFound) {
    DxvkEngageInfo info{};
    info.logFound = logWasFound;
    if (!logWasFound || logText.empty()) return info;

    std::istringstream iss(logText);
    std::string line;
    while (std::getline(iss, line)) {
        std::string trim = TrimAscii(line);
        std::string low = ToLowerAscii(trim);

        // Example: "info:  DXVK: v2.4.1" or "DXVK: v2.5.1-12-g..."
        // Only accept strict "DXVK: v<digit>" so lines like "dxvk: Using ..." do not shadow version.
        if (info.dxvkVersion == "unknown") {
            size_t searchFrom = 0;
            while (searchFrom < trim.size()) {
                size_t p = trim.find("DXVK:", searchFrom);
                if (p == std::string::npos) break;
                size_t after = p + 5;
                while (after < trim.size() && (trim[after] == ' ' || trim[after] == '\t')) {
                    after++;
                }
                if (after + 1 < trim.size() &&
                    (trim[after] == 'v' || trim[after] == 'V') &&
                    std::isdigit((unsigned char)trim[after + 1])) {
                    size_t endTok = trim.find_first_of(" \t\r\n", after);
                    std::string tok = (endTok == std::string::npos)
                        ? trim.substr(after)
                        : trim.substr(after, endTok - after);
                    info.dxvkVersion = SanitizeAsciiToken(tok);
                    break;
                }
                searchFrom = p + 5;
            }
        }

        // Example: "info:  Found config env: ..."
        if (low.find("found config env") != std::string::npos ||
            low.find("effective configuration:") != std::string::npos) {
            info.foundConfigEnv = true;
        }

        // Example: "info:  Graphics pipeline libraries supported" or "not supported"
        if (low.find("graphics pipeline librar") != std::string::npos) {
            if (low.find("not supported") != std::string::npos ||
                low.find("disabled") != std::string::npos) {
                info.gplStatus = "not_supported";
            } else if (low.find("supported") != std::string::npos ||
                       low.find("enabled") != std::string::npos) {
                info.gplStatus = "supported";
            }
        }
        if (low.find("vk_ext_graphics_pipeline_library") != std::string::npos &&
            info.gplStatus == "unknown") {
            info.gplStatus = "supported";
        }

        // Example: "info:  VK_EXT_descriptor_buffer" or "descriptorBuffer: 1"
        if (low.find("descriptorbuffer") != std::string::npos ||
            low.find("vk_ext_descriptor_buffer") != std::string::npos) {
            if (low.find(": 0") != std::string::npos ||
                low.find("=0") != std::string::npos ||
                low.find("not supported") != std::string::npos ||
                low.find("disabled") != std::string::npos) {
                info.descriptorBufferStatus = "0";
            } else {
                info.descriptorBufferStatus = "1";
            }
        }

        // Example: "info:  Found device: DXVM(Mali-G615 MC2) 0.5.10" or "Adapter: ..." or "Device Name: ..."
        if (info.deviceName == "unknown") {
            const char* markers[] = { "found device:", "adapter:", "device name:" };
            for (const char* m : markers) {
                size_t mp = low.find(m);
                if (mp != std::string::npos) {
                    std::string rest = TrimAscii(trim.substr(mp + std::strlen(m)));
                    if (!rest.empty()) {
                        info.deviceName = SanitizeAsciiToken(rest);
                        break;
                    }
                }
            }
        }
    }
    return info;
}

DxvkEngageInfo ParseDxvkEngageLogFile(const char* path) {
    if (!path || path[0] == '\0') return ParseDxvkEngageLogText("", false);
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        DxvkEngageInfo info{};
        info.logPath = path;
        return info;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    DxvkEngageInfo info = ParseDxvkEngageLogText(oss.str(), true);
    info.logPath = path;
    return info;
}

void MergeDxvkEngageInfo(DxvkEngageInfo& dst, const DxvkEngageInfo& src) {
    if (!src.logFound) return;
    if (!dst.logFound) {
        dst = src;
        return;
    }
    dst.foundConfigEnv = dst.foundConfigEnv || src.foundConfigEnv;
    if (dst.dxvkVersion == "unknown" && src.dxvkVersion != "unknown") {
        dst.dxvkVersion = src.dxvkVersion;
    }
    if (dst.deviceName == "unknown" && src.deviceName != "unknown") {
        dst.deviceName = src.deviceName;
    }
    if (dst.gplStatus == "unknown" && src.gplStatus != "unknown") {
        dst.gplStatus = src.gplStatus;
    }
    if (dst.descriptorBufferStatus == "unknown" && src.descriptorBufferStatus != "unknown") {
        dst.descriptorBufferStatus = src.descriptorBufferStatus;
    }
}

DxvkEngageInfo CollectDxvkEngageInfoFromPaths(const std::vector<std::string>& candidatePaths) {
    DxvkEngageInfo merged{};
    for (const auto& p : candidatePaths) {
        if (p.empty()) continue;
        DxvkEngageInfo cur = ParseDxvkEngageLogFile(p.c_str());
        if (cur.logFound) {
            MergeDxvkEngageInfo(merged, cur);
        }
    }
    return merged;
}

std::string FormatEngageResultComment(const char* apiTag, const DxvkEngageInfo& info) {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "ENGAGE api=%s log=%d dxvk_ver=%s gpl=%s desc_buf=%s config_env=%d dev=%s",
        apiTag ? apiTag : "unknown",
        info.logFound ? 1 : 0,
        info.dxvkVersion.c_str(),
        info.gplStatus.c_str(),
        info.descriptorBufferStatus.c_str(),
        info.foundConfigEnv ? 1 : 0,
        info.deviceName.c_str());
    return std::string(buf);
}

// =========================================================================
// Unified Cross-API Result Aggregation
// =========================================================================
static std::string MapLayerName(const std::string& apiTag) {
    std::string low = ToLowerAscii(apiTag);
    if (low == "dx9") return "DXVK-DX9";
    if (low == "dx11") return "DXVK-DX11";
    if (low == "dx12") return "VKD3D-DX12";
    if (low == "gl") return "Native-GL";
    if (low == "vk") return "Native-VK";
    return apiTag;
}

ParsedApiResult ParseApiResultText(const std::string& apiTag,
                                   const std::string& text,
                                   bool fileFound,
                                   bool hasProcessExit,
                                   int processExitCode) {
    ParsedApiResult res{};
    res.apiTag = apiTag;
    res.layerName = MapLayerName(apiTag);
    res.fileFound = fileFound;
    res.hasProcessExit = hasProcessExit;
    res.processExitCode = processExitCode;

    if (!fileFound || text.empty()) {
        if (hasProcessExit && processExitCode != 0) {
            res.processDied = true;
            res.summaryExitCode = processExitCode;
        }
        return res;
    }

    int rowPass = 0;
    int rowFail = 0;
    int rowSkip = 0;
    int rowNotRun = 0;
    int rowLim = 0;

    std::istringstream iss(text);
    std::string line;
    bool firstNonEmpty = true;
    while (std::getline(iss, line)) {
        std::string trim = TrimAscii(line);
        if (trim.empty()) continue;

        if (firstNonEmpty) {
            firstNonEmpty = false;
            std::string ad = ExtractAdapterVal(trim);
            if (!ad.empty()) res.adapterName = ad;
        }

        if (trim.rfind("ENGAGE ", 0) == 0) {
            res.engageLine = trim;
            continue;
        }

        if (trim.rfind("RESULT ", 0) == 0) {
            std::string cname = ExtractKeyVal(trim, "case=");
            std::string nr = ExtractKeyVal(trim, "not_run=");
            std::string sk = ExtractKeyVal(trim, "skipped=");
            std::string ok = ExtractKeyVal(trim, "ok=");
            std::string kl = ExtractKeyVal(trim, "known_limitation=");
            std::string fc = ExtractKeyVal(trim, "forced=");
            std::string reason = ExtractKeyVal(trim, "reason=");
            std::string note = ExtractKeyVal(trim, "note=");

            if (kl == "first_layer_only" || fc == "1") rowLim++;

            if (nr == "1") {
                rowNotRun++;
            } else if (sk == "1") {
                rowSkip++;
                if (res.skippedCases.size() < 8) {
                    res.skippedCases.push_back(cname + (reason.empty() ? "" : (":" + reason)));
                }
            } else if (ok == "1") {
                rowPass++;
            } else if (ok == "0") {
                rowFail++;
                if (res.failedCases.size() < 12) {
                    res.failedCases.push_back(cname + (reason.empty() ? "" : (":" + reason)));
                }
            }

            // Capture key category notes for executive digest
            if (cname.find("pipeline_burst") != std::string::npos ||
                cname.find("pso_cache") != std::string::npos) {
                std::string st = (nr == "1") ? "NOT_RUN" : ((sk == "1") ? "SKIP" : ((ok == "1") ? "PASS" : "FAIL"));
                res.pipelineBurstNote = cname + "=" + st + (note.empty() ? "" : ("(" + note + ")"));
            }
            if (cname.find("dx9_vendor_") != std::string::npos ||
                cname.find("dx9ex_") != std::string::npos) {
                std::string st = (nr == "1") ? "NR" : ((sk == "1") ? "SKIP" : ((ok == "1") ? "PASS" : "FAIL"));
                if (!res.vendorHacksNote.empty()) res.vendorHacksNote += " ";
                res.vendorHacksNote += cname + "=" + st;
            }
            if (cname.rfind("sim_phase8_", 0) == 0 || cname.rfind("sim_phase9_", 0) == 0) {
                std::string st = (nr == "1") ? "NR" : ((sk == "1") ? "SKIP" : ((ok == "1") ? "PASS" : "FAIL"));
                if (res.modernVkd3dNote.size() < 200) {
                    if (!res.modernVkd3dNote.empty()) res.modernVkd3dNote += " ";
                    res.modernVkd3dNote += cname.substr(11) + "=" + st;
                }
            }
            if (cname.rfind("sim_d9_panprobe_", 0) == 0 ||
                cname.rfind("sim_d11_panprobe_", 0) == 0 ||
                cname.rfind("sim_phase10_panprobe_", 0) == 0 ||
                cname.rfind("sim_gl_panprobe_", 0) == 0 ||
                cname.rfind("sim_vk_panprobe_", 0) == 0) {
                std::string st = (nr == "1") ? "NR" : ((sk == "1") ? "SKIP" : ((ok == "1") ? "PASS" : "FAIL"));
                size_t pp = cname.find("panprobe_");
                std::string shortName = (pp != std::string::npos) ? cname.substr(pp + 9) : cname;
                std::string msVal = ExtractKeyVal(trim, "ms=");
                std::string tok = shortName + "=" + st;
                if (!msVal.empty() && nr != "1" && sk != "1") {
                    tok += "(" + msVal + "ms)";
                }
                if (res.panprobeNote.size() < 512) {
                    if (!res.panprobeNote.empty()) res.panprobeNote += " ";
                    res.panprobeNote += tok;
                }
            }
            if (cname.rfind("courtyard_bc", 0) == 0) {
                std::string st = (nr == "1") ? "NR" : ((sk == "1") ? "SKIP" : ((ok == "1") ? "PASS" : "FAIL"));
                std::string shortName = cname.substr(10);
                std::string msVal = ExtractKeyVal(trim, "ms=");
                std::string deltaVal = ExtractKeyVal(trim, "max_delta=");
                std::string tok = shortName + "=" + st;
                std::string detail;
                if (nr == "1" || sk == "1") {
                    if (!reason.empty()) detail = reason;
                } else if (ok == "1") {
                    if (!msVal.empty()) detail = msVal + "ms";
                    if (!deltaVal.empty()) {
                        if (!detail.empty()) detail += ",";
                        detail += deltaVal;
                    }
                } else {
                    if (!reason.empty()) detail = reason;
                    if (!msVal.empty()) {
                        if (!detail.empty()) detail += ",";
                        detail += msVal + "ms";
                    }
                    if (!deltaVal.empty() && reason == "courtyard_delta_exceeded") {
                        detail += "," + deltaVal;
                    }
                }
                if (!detail.empty()) tok += "(" + detail + ")";
                if (res.courtyardNote.size() < 512) {
                    if (!res.courtyardNote.empty()) res.courtyardNote += " ";
                    res.courtyardNote += tok;
                }
            }
            continue;
        }

        if (trim.rfind("SUMMARY ", 0) == 0) {
            res.hasSummary = true;
            std::string sp = ExtractKeyVal(trim, "pass=");
            std::string sf = ExtractKeyVal(trim, "fail=");
            std::string ss = ExtractKeyVal(trim, "skipped=");
            std::string sl = ExtractKeyVal(trim, "limited=");
            std::string su = ExtractKeyVal(trim, "uploads=");
            std::string se = ExtractKeyVal(trim, "exit=");
            if (!sp.empty()) res.pass = std::atoi(sp.c_str());
            if (!sf.empty()) res.fail = std::atoi(sf.c_str());
            if (!ss.empty()) res.skipped = std::atoi(ss.c_str());
            if (!sl.empty()) res.limited = std::atoi(sl.c_str());
            if (!su.empty()) res.uploads = std::atoi(su.c_str());
            if (!se.empty()) res.summaryExitCode = std::atoi(se.c_str());
            if (res.summaryExitCode == 2 && res.fail == 0) {
                res.requiredSkipped = 1;
            }
        }
    }

    res.notRun = rowNotRun;
    if (!res.hasSummary) {
        res.pass = rowPass;
        res.fail = rowFail;
        res.skipped = rowSkip;
        res.limited = rowLim;
        if (hasProcessExit) {
            res.processDied = true;
            res.summaryExitCode = (processExitCode != 0) ? processExitCode : 1;
        } else {
            res.summaryExitCode = (rowFail > 0) ? 1 : 0;
        }
    } else if (hasProcessExit && processExitCode != 0 && processExitCode != 1 && processExitCode != 2) {
        res.processDied = true;
        res.summaryExitCode = processExitCode;
    }

    return res;
}

ParsedApiResult LoadAndParseApiResultFile(const std::string& apiTag,
                                          const std::string& filePath,
                                          bool hasProcessExit,
                                          int processExitCode) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open()) {
        ParsedApiResult r = ParseApiResultText(apiTag, "", false, hasProcessExit, processExitCode);
        r.resultPath = filePath;
        return r;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    ParsedApiResult r = ParseApiResultText(apiTag, oss.str(), true, hasProcessExit, processExitCode);
    r.resultPath = filePath;
    return r;
}

static std::string StripNonAscii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c == '\r' || c == '\n' || c == '\t' || (c >= 0x20 && c <= 0x7E)) {
            out.push_back((char)c);
        } else {
            out.push_back('?');
        }
    }
    return out;
}

std::string FormatUnifiedSuiteReport(const std::vector<ParsedApiResult>& entries,
                                     const char* archTag,
                                     bool heavyMode) {
    std::string out;
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "=== BCnBench Unified Translation Suite Report (DXVK + VKD3D-Proton) ===\r\n"
        "Arch      : %s\r\n"
        "Mode      : %s\r\n\r\n",
        archTag ? archTag : "x64",
        heavyMode ? "heavy (pipeline_burst + dxvk_config_prefer_enable)" : "standard (safe_default)");
    out += hdr;

    int totPass = 0;
    int totFail = 0;
    int totSkip = 0;
    int totNotRun = 0;
    int totReqSkip = 0;
    int apisRun = 0;
    int apisDied = 0;

    for (const auto& e : entries) {
        if (!e.fileFound && !e.hasProcessExit) continue;
        apisRun++;
        totPass += e.pass;
        totFail += e.fail;
        totSkip += e.skipped;
        totNotRun += e.notRun;
        totReqSkip += e.requiredSkipped;
        if (e.processDied) apisDied++;

        const char* verdict = "PASS";
        if (e.processDied) verdict = "FAIL_PROCESS_DIED";
        else if (e.fail > 0) verdict = "FAIL";
        else if (e.requiredSkipped > 0 || e.summaryExitCode == 2) verdict = "REQUIRED_SKIP";
        else if (e.skipped > 0) verdict = "PASS_WITH_INFO_SKIPS";

        char sec[512];
        std::snprintf(sec, sizeof(sec),
            "--- [%s] (%s) ---\r\n"
            "Verdict   : %s (exit=%d%s)\r\n"
            "Counts    : pass=%d fail=%d skipped=%d not_run=%d uploads=%d\r\n",
            e.layerName.c_str(),
            e.apiTag.c_str(),
            verdict,
            e.summaryExitCode,
            e.processDied ? ", subprocess_died_mid_run" : "",
            e.pass, e.fail, e.skipped, e.notRun, e.uploads);
        out += sec;

        if (!e.adapterName.empty()) {
            out += "Adapter   : " + StripNonAscii(e.adapterName) + "\r\n";
        }
        if (!e.engageLine.empty()) {
            out += "Engage    : " + StripNonAscii(e.engageLine) + "\r\n";
        }
        if (!e.pipelineBurstNote.empty()) {
            out += "CacheBurst: " + StripNonAscii(e.pipelineBurstNote) + "\r\n";
        }
        if (!e.vendorHacksNote.empty()) {
            out += "DX9Hacks  : " + StripNonAscii(e.vendorHacksNote) + "\r\n";
        }
        if (!e.modernVkd3dNote.empty()) {
            out += "VKD3DMod  : " + StripNonAscii(e.modernVkd3dNote) + "\r\n";
        }
        if (!e.panprobeNote.empty()) {
            out += "PanProbe  : " + StripNonAscii(e.panprobeNote) + "\r\n";
        }
        if (!e.courtyardNote.empty()) {
            out += "Courtyard : " + StripNonAscii(e.courtyardNote) + "\r\n";
        }
        if (!e.failedCases.empty()) {
            out += "Failures  : ";
            for (size_t i = 0; i < e.failedCases.size(); i++) {
                if (i > 0) out += ", ";
                out += StripNonAscii(e.failedCases[i]);
            }
            out += "\r\n";
        }
        if (!e.skippedCases.empty()) {
            out += "Skips     : ";
            for (size_t i = 0; i < e.skippedCases.size(); i++) {
                if (i > 0) out += ", ";
                out += StripNonAscii(e.skippedCases[i]);
            }
            out += "\r\n";
        }
        out += "\r\n";
    }

    int combinedExit = 0;
    if (totFail > 0 || apisDied > 0) combinedExit = 1;
    else if (totReqSkip > 0) combinedExit = 2;

    const char* overallVerdict = "ALL_OK";
    if (apisDied > 0) overallVerdict = "PARTIAL_PROCESS_DIED";
    else if (totFail > 0) overallVerdict = "FAILED";
    else if (totReqSkip > 0) overallVerdict = "REQUIRED_CAPABILITY_MISSING";
    else if (totSkip > 0) overallVerdict = "PASS_WITH_INFO_SKIPS";

    char sum[512];
    std::snprintf(sum, sizeof(sum),
        "Overall   : %s\r\n"
        "UNIFIED_SUMMARY pass=%d fail=%d skipped=%d not_run=%d apis_run=%d apis_died=%d exit=%d\r\n",
        overallVerdict,
        totPass, totFail, totSkip, totNotRun, apisRun, apisDied, combinedExit);
    out += sum;
    return out;
}

bool WriteUnifiedSuiteReportFile(const char* path,
                                 const std::vector<ParsedApiResult>& entries,
                                 const char* archTag,
                                 bool heavyMode) {
    if (!path || path[0] == '\0') return false;
    std::string body = FormatUnifiedSuiteReport(entries, archTag, heavyMode);
    std::FILE* fp = std::fopen(path, "wb");
    if (!fp) return false;
    bool ok = (std::fwrite(body.data(), 1, body.size(), fp) == body.size());
    std::fflush(fp);
    std::fclose(fp);
    return ok;
}

// =========================================================================
// Host-Testable Device-Unavailable Schema Emitters (DX9 & DX11)
// =========================================================================
void AppendDx9DeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow) {
    auto emitSkip = [&](int phase, const char* cname, const char* fmt, const char* vke,
                        int w, int h, const char* mode, bool req, const char* note) {
        if (!SimPhaseEnabled(opt, phase)) return;
        ResultRow r{};
        r.case_name = cname;
        r.fmt = fmt;
        r.vke = vke;
        r.w = w; r.h = h; r.mips = 1; r.layers = 1;
        r.mode = mode;
        r.skipped = true;
        r.reason = "device_unavailable";
        if (note && note[0] != '\0') r.note = note;
        recordRow(r, req);
    };

    emitSkip(0, "sim_d9_phase0_caps", "DX9_CAPS", "Direct3DCreate9Ex", 1, 1, "probe", true, "dx9_device_unavailable");
    emitSkip(1, "sim_d9_phase1_ffp_sm3", "DX9_FFP_SM3", "VS30_PS30_Instancing", 64, 64, "dxvk", true, "");
    emitSkip(2, "sim_d9_phase2_pools_stateblock", "DX9_POOLS_SB", "Managed_Dynamic_StateBlock", 64, 64, "dxvk", true, "");
    emitSkip(3, "sim_d9_phase3_mrt_query_stretch", "DX9_MRT4_QUERY", "MRT4_Occlusion_StretchRect", 64, 64, "dxvk", false, "");
    emitSkip(5, "sim_d9_phase5_pipeline_burst", "DX9_PIPE_BURST", "ColdWarmStatePermutations", 64, 64, "dxvk", false, "");
    // D9-4 runs last in DX9 (PresentEx + vendor hacks are informational capability-gated)
    emitSkip(4, "sim_d9_phase4_dx9ex_intz", "DX9EX_INTZ", "FOURCC_INTZ", 64, 64, "dxvk", false, "");
    emitSkip(4, "sim_d9_phase4_dx9ex_null_rt", "DX9EX_NULL", "FOURCC_NULL", 64, 64, "dxvk", false, "");
    emitSkip(4, "sim_d9_phase4_dx9ex_resz_atoc", "DX9EX_RESZ_ATOC", "FOURCC_RESZ_ATOC", 64, 64, "dxvk", false, "");

    // D9-6: PanProbe-adapted DX9 patterns (excluded in --quick)
    if (IsPanProbePhaseEnabled(opt, API_DX9)) {
        auto emitPp = [&](const char* cname, const char* fmt, const char* vke) {
            ResultRow r{};
            r.case_name = cname;
            r.fmt = fmt;
            r.vke = vke;
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "dxvk";
            r.skipped = true;
            r.reason = "device_unavailable";
            recordRow(r, false);
        };
        emitPp("sim_d9_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex+StartIndex+Inst");
        emitPp("sim_d9_panprobe_strip_restart", "PP_STRIP_ISOLATION", "DegenerateTriStripIdx");
        emitPp("sim_d9_panprobe_border_color", "PP_BORDER_COLOR", "D3DTADDRESS_BORDER");
        emitPp("sim_d9_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw");
        emitPp("sim_d9_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC");
    }

    if (IsCourtyardVerifyEnabled(opt)) {
        for (const auto& sp : CourtyardVerifySpecs()) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            ResultRow r = MakeCourtyardSkippedRow(sp, "device_unavailable");
            const bool req = (sp.texMode != MODE_BC7);
            recordRow(r, req);
        }
    }
}

void AppendDx11DeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow) {
    auto emitSkip = [&](int phase, const char* cname, const char* fmt, const char* vke,
                        int w, int h, const char* mode, bool req, const char* note) {
        if (!SimPhaseEnabled(opt, phase)) return;
        ResultRow r{};
        r.case_name = cname;
        r.fmt = fmt;
        r.vke = vke;
        r.w = w; r.h = h; r.mips = 1; r.layers = 1;
        r.mode = mode;
        r.skipped = true;
        r.reason = "device_unavailable";
        if (note && note[0] != '\0') r.note = note;
        recordRow(r, req);
    };

    emitSkip(0, "sim_d11_phase0_caps", "DX11_CAPS", "D3D11_FEATURE_OPTIONS", 1, 1, "probe", true, "dx11_device_unavailable");
    emitSkip(1, "sim_d11_phase1_deferred_ctx", "DEFERRED_CMDLIST", "FinishCommandList", 64, 64, "dxvk", true, "");
    emitSkip(2, "sim_d11_phase2_compute_uav", "CS_UAV_ATOMIC", "StructuredRawTypedUAV", 64, 1, "dxvk", true, "");
    emitSkip(3, "sim_d11_phase3_indirect_query", "INDIRECT_QUERY", "DrawDispatchIndirect_Occlusion", 64, 64, "dxvk", true, "");
    emitSkip(3, "sim_d11_phase3_predication", "PREDICATE_QUERY", "D3D11_QUERY_OCCLUSION_PREDICATE", 64, 64, "dxvk", false, "");
    emitSkip(4, "sim_d11_phase4_gs_streamout", "GS_STREAM_OUT", "SO_Buffer_Readback", 64, 1, "dxvk", false, "");
    emitSkip(4, "sim_d11_phase4_tessellation", "HULL_DOMAIN_TESS", "PatchControl_3_Quad", 64, 64, "dxvk", false, "");
    emitSkip(5, "sim_d11_phase5_blend_depth_msaa", "BLEND_DEPTH_MSAA", "DualSrc_PCF_Resolve4x", 64, 64, "dxvk", false, "");
    emitSkip(6, "sim_d11_phase6_dynmap_copy", "DYNMAP_SUBRES", "MapDiscardNoOverwrite_Copy", 64, 64, "dxvk", true, "");
    emitSkip(7, "sim_d11_phase7_pipeline_burst", "D3D11_PIPE_BURST", "ColdWarmStatePermutations", 64, 64, "dxvk", false, "");
    emitSkip(8, "sim_d11_diag_rgba8_array2", "RGBA8_ARRAY2", "Texture2DArray_FullSRV", 64, 64, "dxvk", false, "");
    emitSkip(8, "sim_d11_diag_bc3_array2_full", "BC3_ARRAY2_FULL", "Texture2DArray_FullSRV", 64, 64, "dxvk", false, "");
    emitSkip(8, "sim_d11_diag_bc1_3d2_full", "BC1_3D2_FULL", "Texture3D_FullSRV", 64, 64, "dxvk", false, "");

    // D11-8: PanProbe-adapted DX11 patterns (excluded in --quick)
    if (IsPanProbePhaseEnabled(opt, API_DX11)) {
        auto emitPp = [&](const char* cname, const char* fmt, const char* vke) {
            ResultRow r{};
            r.case_name = cname;
            r.fmt = fmt;
            r.vke = vke;
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "dxvk";
            r.skipped = true;
            r.reason = "device_unavailable";
            recordRow(r, false);
        };
        emitPp("sim_d11_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_StartInst");
        emitPp("sim_d11_panprobe_strip_restart", "PP_STRIP_ISOLATION", "DegenerateTriStripIdx");
        emitPp("sim_d11_panprobe_border_color", "PP_BORDER_COLOR", "CustomBorderRGBA");
        emitPp("sim_d11_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "RTArray_PipeSO_Stats");
        emitPp("sim_d11_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw");
        emitPp("sim_d11_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh");
        emitPp("sim_d11_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC");
    }

    if (IsCourtyardVerifyEnabled(opt)) {
        for (const auto& sp : CourtyardVerifySpecs()) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            ResultRow r = MakeCourtyardSkippedRow(sp, "device_unavailable");
            recordRow(r, true);
        }
    }
}

void AppendGlDeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow) {
    if (opt.sim.empty() || SimPhaseEnabled(opt, 0)) {
        ResultRow r{};
        r.case_name = "sim_gl_phase0_caps";
        r.fmt = "GL_CAPS";
        r.vke = "GL_CONTEXT_PROFILE";
        r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
        r.mode = "probe";
        r.skipped = true;
        r.reason = "device_unavailable";
        r.note = "gl_device_unavailable";
        recordRow(r, true);
    }
    if (IsPanProbePhaseEnabled(opt, API_GL)) {
        auto emitPp = [&](const char* cname, const char* fmt, const char* vke) {
            ResultRow r{};
            r.case_name = cname;
            r.fmt = fmt;
            r.vke = vke;
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "opengl";
            r.skipped = true;
            r.reason = "device_unavailable";
            recordRow(r, false);
        };
        emitPp("sim_gl_panprobe_draw_params", "PP_DRAW_PARAMS", "BaseVertex_BaseInstance");
        emitPp("sim_gl_panprobe_strip_restart", "PP_STRIP_RESTART", "GL_PRIMITIVE_RESTART_16_32");
        emitPp("sim_gl_panprobe_border_color", "PP_BORDER_COLOR", "GL_CLAMP_TO_BORDER_RGBA");
        emitPp("sim_gl_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "LayeredFBO_PrimGenQuery");
        emitPp("sim_gl_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw");
        emitPp("sim_gl_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh");
        emitPp("sim_gl_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC");
    }

    if (IsCourtyardVerifyEnabled(opt)) {
        for (const auto& sp : CourtyardVerifySpecs()) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            ResultRow r = MakeCourtyardSkippedRow(sp, "device_unavailable");
            recordRow(r, false);
        }
    }
}

void AppendVkDeviceUnavailableRows(const Options& opt, const SimPhaseRecordFn& recordRow) {
    if (opt.sim.empty() || SimPhaseEnabled(opt, 0)) {
        ResultRow r{};
        r.case_name = "sim_vk_phase0_caps";
        r.fmt = "VK_CAPS";
        r.vke = "VkPhysicalDeviceFeatures";
        r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
        r.mode = "probe";
        r.skipped = true;
        r.reason = "device_unavailable";
        r.note = "vk_device_unavailable";
        recordRow(r, true);
    }
    if (IsPanProbePhaseEnabled(opt, API_VK)) {
        auto emitPp = [&](const char* cname, const char* fmt, const char* vke) {
            ResultRow r{};
            r.case_name = cname;
            r.fmt = fmt;
            r.vke = vke;
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "vulkan";
            r.skipped = true;
            r.reason = "device_unavailable";
            recordRow(r, false);
        };
        emitPp("sim_vk_panprobe_draw_params", "PP_DRAW_PARAMS", "VertexOffset_FirstInstance");
        emitPp("sim_vk_panprobe_strip_restart", "PP_STRIP_RESTART", "PrimitiveRestart_16_32");
        emitPp("sim_vk_panprobe_border_color", "PP_BORDER_COLOR", "VK_EXT_custom_border_color");
        emitPp("sim_vk_panprobe_gs_layers_queries", "PP_GS_LAYERS_QUERY", "LayerView_PipelineStats");
        emitPp("sim_vk_panprobe_large_draw", "PP_LARGE_DRAW", "Index32_MultiDraw");
        emitPp("sim_vk_panprobe_tess_perf", "PP_TESS_PERF", "QuadFracEven_LowHigh");
        emitPp("sim_vk_panprobe_bc_perf", "PP_BC_PERF", "MipChain_ColdWarmBC");
    }

    if (IsCourtyardVerifyEnabled(opt)) {
        for (const auto& sp : CourtyardVerifySpecs()) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            ResultRow r = MakeCourtyardSkippedRow(sp, "device_unavailable");
            recordRow(r, false);
        }
    }
}

bool TryClassifyDx9Non4pxBcSkip(int w, int h, ResultRow& row) {
    if (w > 0 && h > 0 && (w % 4) == 0 && (h % 4) == 0) {
        return false;
    }
    row.skipped = true;
    row.reason = "dx9_non_4px_bcn_unsupported";
    row.note = "upstream_dxvk_d3d9_requires_mult4";
    row.max_delta = 0.0f;
    return true;
}

} // namespace bcn
