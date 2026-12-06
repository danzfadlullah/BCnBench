// bcn_diag.hpp — Pure-C++ automatic shader & device diagnostic logger (zero Windows/D3D headers)
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace bcn {

inline std::string SanitizeDiagText(const char* raw, size_t maxLen = 220) {
    if (!raw) return "";
    std::string out;
    out.reserve(128);
    bool lastSpace = false;
    for (size_t i = 0; raw[i] != '\0'; i++) {
        char ch = raw[i];
        if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
        else if (ch == '"') ch = '\'';
        else if ((unsigned char)ch < 32 || (unsigned char)ch > 126) ch = ' ';

        if (ch == ' ') {
            if (out.empty() || lastSpace) continue;
            lastSpace = true;
        } else {
            lastSpace = false;
        }
        out.push_back(ch);
        if (out.size() >= maxLen) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

struct DiagEntry {
    std::string api;
    std::string stage;
    std::string target;
    uint32_t hr = 0;
    std::string caps;
    std::string errMsg;
};

struct ShaderDiagLog {
    std::vector<DiagEntry> entries;

    void Clear() { entries.clear(); }

    void Record(const std::string& api,
                const std::string& stage,
                const std::string& target,
                uint32_t hr,
                const std::string& caps,
                const std::string& errMsg = "") {
        DiagEntry e;
        e.api = api.empty() ? "unknown" : SanitizeDiagText(api.c_str(), 16);
        e.stage = stage.empty() ? "unknown" : SanitizeDiagText(stage.c_str(), 48);
        e.target = target.empty() ? "none" : SanitizeDiagText(target.c_str(), 32);
        e.hr = hr;
        e.caps = caps.empty() ? "none" : SanitizeDiagText(caps.c_str(), 48);
        e.errMsg = SanitizeDiagText(errMsg.c_str(), 220);
        entries.push_back(e);
    }

    static std::string FormatEntry(const DiagEntry& e) {
        char buf[640];
        if (e.errMsg.empty()) {
            std::snprintf(buf, sizeof(buf),
                "DIAG api=%s stage=%s target=%s hr=0x%08x caps=%s",
                e.api.c_str(), e.stage.c_str(), e.target.c_str(),
                (unsigned)e.hr, e.caps.c_str());
        } else {
            std::snprintf(buf, sizeof(buf),
                "DIAG api=%s stage=%s target=%s hr=0x%08x caps=%s err=\"%s\"",
                e.api.c_str(), e.stage.c_str(), e.target.c_str(),
                (unsigned)e.hr, e.caps.c_str(), e.errMsg.c_str());
        }
        return std::string(buf);
    }

    std::vector<std::string> FormatAllLines() const {
        std::vector<std::string> out;
        out.reserve(entries.size());
        for (const auto& e : entries) out.push_back(FormatEntry(e));
        return out;
    }

    bool HasErrors() const {
        for (const auto& e : entries) {
            if ((e.hr & 0x80000000u) != 0) return true;
        }
        return false;
    }

    std::string BuildErrorSummary() const {
        for (const auto& e : entries) {
            if ((e.hr & 0x80000000u) != 0) {
                char buf[384];
                if (!e.errMsg.empty()) {
                    std::snprintf(buf, sizeof(buf), "%s (%s) failed hr=0x%08x: %s",
                        e.stage.c_str(), e.target.c_str(), (unsigned)e.hr, e.errMsg.c_str());
                } else {
                    std::snprintf(buf, sizeof(buf), "%s (%s) failed hr=0x%08x (caps=%s)",
                        e.stage.c_str(), e.target.c_str(), (unsigned)e.hr, e.caps.c_str());
                }
                return std::string(buf);
            }
        }
        return "";
    }
};

} // namespace bcn
