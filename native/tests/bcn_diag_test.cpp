// Host unit tests for bcn_diag
#include "../bcn_diag.hpp"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main() {
    // 1. Header must stay free of Windows/D3D headers
    {
        std::ifstream f("native/bcn_diag.hpp");
        assert(f.good());
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        assert(content.find("<windows.h>") == std::string::npos);
        assert(content.find("<d3d") == std::string::npos);
    }

    // 2. SanitizeDiagText flattens multiline D3DCompile blobs & replaces double quotes
    {
        std::string s = bcn::SanitizeDiagText("  (12,5): error X3004:\n\tundeclared \"sampler3D\"\r\n  ");
        assert(s == "(12,5): error X3004: undeclared 'sampler3D'");
        assert(s.find('\n') == std::string::npos);
        assert(s.find('\r') == std::string::npos);
    }

    // 3. ShaderDiagLog formats DIAG entries and summarizes first failure
    {
        bcn::ShaderDiagLog log;
        log.Record("dx9", "compile_vs", "vs_3_0", 0x00000000u, "vs=3.0,ps=3.0", "");
        log.Record("dx9", "compile_vs", "vs_3_0", 0x80004005u, "vs=3.0,ps=3.0",
                   "(4,1): error X3501: 'VSMain' error\n");
        auto lines = log.FormatAllLines();
        assert(lines.size() == 2);
        assert(lines[0] == "DIAG api=dx9 stage=compile_vs target=vs_3_0 hr=0x00000000 caps=vs=3.0,ps=3.0");
        assert(lines[1].find("DIAG api=dx9 stage=compile_vs target=vs_3_0 hr=0x80004005 caps=vs=3.0,ps=3.0 err=\"(4,1): error X3501:") != std::string::npos);
        assert(log.HasErrors());
        std::string sum = log.BuildErrorSummary();
        assert(sum.find("compile_vs (vs_3_0) failed hr=0x80004005") != std::string::npos);
        assert(sum.find("X3501") != std::string::npos);
    }

    std::printf("PASS: bcn_diag_test\n");
    return 0;
}
