// bcn_result.cpp — Machine-readable RESULT and SUMMARY formatting implementation
#include "bcn_result.hpp"

#include <cstdio>

namespace bcn {

std::string FormatResult(const ResultRow& row) {
    char buf[1024];
    int pos = std::snprintf(buf, sizeof(buf),
        "RESULT case=%s fmt=%s vke=%s size=%dx%d mips=%d layers=%d mode=%s",
        row.case_name.c_str(),
        row.fmt.c_str(),
        row.vke.c_str(),
        row.w,
        row.h,
        row.mips,
        row.layers,
        row.mode.c_str());

    if (row.not_run) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            " not_run=1 reason=%s",
            row.reason.empty() ? "opt_out" : row.reason.c_str());
        if (!row.note.empty()) {
            pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
                " note=%s", row.note.c_str());
        }
        return std::string(buf);
    }

    if (row.skipped) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            " skipped=1 reason=%s",
            row.reason.empty() ? "unknown" : row.reason.c_str());
        if (row.known_limitation) {
            pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
                " known_limitation=first_layer_only");
        }
        if (row.forced) {
            pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos, " forced=1");
        }
        if (!row.note.empty()) {
            pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
                " note=%s", row.note.c_str());
        }
        if (row.ms > 0) {
            std::snprintf(buf + pos, sizeof(buf) - (size_t)pos, " ms=%d", row.ms);
        }
        return std::string(buf);
    }

    int ok = (row.max_delta <= row.limit && row.reason.empty()) ? 1 : 0;
    pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
        " raw=%.3f..%.3f ok=%d max_delta=%.4f limit=%.4f",
        row.raw_min,
        row.raw_max,
        ok,
        row.max_delta,
        row.limit);

    if (row.known_limitation) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            " known_limitation=first_layer_only");
    }
    if (row.forced) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos, " forced=1");
    }
    if (!row.note.empty()) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            " note=%s", row.note.c_str());
    }
    if (!row.reason.empty()) {
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            " reason=%s", row.reason.c_str());
    }
    std::snprintf(buf + pos, sizeof(buf) - (size_t)pos, " ms=%d", row.ms);
    return std::string(buf);
}

int ExitCode(int fail, int required_skipped) {
    if (fail > 0) return 1;
    if (required_skipped > 0) return 2;
    return 0;
}

std::string FormatSummary(int pass, int fail, int skipped, int limited, int uploads,
                          int required_skipped) {
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "SUMMARY pass=%d fail=%d skipped=%d limited=%d uploads=%d exit=%d",
        pass, fail, skipped, limited, uploads, ExitCode(fail, required_skipped));
    return std::string(buf);
}

} // namespace bcn
