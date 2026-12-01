// bcn_options.hpp — Pure CLI option parsing for BCn Bench verification flags
#pragma once

#include <cstring>
#include <string>

namespace bcn {

struct Options {
    bool quick = false;
    bool full = false;
    bool legacy = false;
    bool verify = false;
    std::string formats;
    const char* error = nullptr;
};

inline Options ParseOptions(int argc, char** argv) {
    Options opt{};
    for (int i = 1; i < argc; i++) {
        const char* arg = argv[i];
        if (!arg || arg[0] == '\0') continue;
        if (std::strcmp(arg, "--quick") == 0) {
            opt.quick = true;
            opt.verify = true;
        } else if (std::strcmp(arg, "--full") == 0) {
            opt.full = true;
            opt.verify = true;
        } else if (std::strcmp(arg, "--legacy") == 0) {
            opt.legacy = true;
        } else if (std::strncmp(arg, "--formats=", 10) == 0) {
            const char* val = arg + 10;
            if (val[0] == '\0') {
                opt.error = "Empty --formats= value";
                return opt;
            }
            opt.formats = val;
            opt.verify = true;
        } else {
            opt.error = "Unknown CLI option";
            return opt;
        }
    }
    return opt;
}

inline bool FormatEnabled(const Options& opt, const char* name) {
    if (!name || name[0] == '\0') return false;
    if (opt.formats.empty()) return true;
    size_t start = 0;
    while (start <= opt.formats.size()) {
        size_t comma = opt.formats.find(',', start);
        size_t len = (comma == std::string::npos) ? (opt.formats.size() - start) : (comma - start);
        std::string tok = opt.formats.substr(start, len);
        while (!tok.empty() && tok.front() == ' ') tok.erase(tok.begin());
        while (!tok.empty() && tok.back() == ' ') tok.pop_back();
        if (tok == name) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

} // namespace bcn
