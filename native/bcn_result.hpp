// bcn_result.hpp — Machine-readable RESULT and SUMMARY formatters
#pragma once

#include <string>

namespace bcn {

struct ResultRow {
    std::string case_name;
    std::string fmt;
    std::string vke;
    std::string mode;
    std::string note;
    std::string reason;
    int w = 0;
    int h = 0;
    int mips = 1;
    int layers = 1;
    bool skipped = false;
    bool not_run = false;
    bool known_limitation = false;
    bool forced = false;
    float raw_min = 0.0f;
    float raw_max = 0.0f;
    float max_delta = 0.0f;
    float limit = 0.0f;
    int ms = 0;
};

std::string FormatResult(const ResultRow& row);
int ExitCode(int fail, int required_skipped);
std::string FormatSummary(int pass, int fail, int skipped, int limited, int uploads,
                          int required_skipped = 0);

} // namespace bcn
