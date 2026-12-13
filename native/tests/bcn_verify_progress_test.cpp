// native/tests/bcn_verify_progress_test.cpp — Host unit tests for verification progress, hang/stall detection, CLI formatting, and incremental RESULT line parsing
#include "../bcn_verify_progress.hpp"
#include "../bcn_bench_verify.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

static bool IsPureAsciiLine(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c > 0x7E) return false;
    }
    return true;
}

int main() {
    std::printf("[test:verify_progress] Running progress & stall detection tests...\n");

    // 1. Start, BeginCase, Heartbeat, and deterministic Stall threshold (12000ms)
    bcn::VerifyProgressTracker tracker;
    const int perFmt[bcn::DIAG_COUNT] = { 10, 2, 4, 2, 2, 12, 3 };
    tracker.Start(1, "DX11", 50, perFmt, 1000ull, false, 1, 1);

    bcn::VerifyProgressSnapshot s0 = tracker.Snapshot(1500ull);
    assert(s0.state == bcn::VERIFY_RUNNING);
    assert(s0.api == 1 && s0.api_tag == "DX11");
    assert(s0.total_cases == 50);
    assert(s0.completed_cases == 0);
    assert(s0.elapsed_ms() == 500ull);
    assert(s0.stalled_ms() == 500ull);
    assert(s0.is_stalled(12000ull) == false);

    tracker.BeginCase("BC1_mips9", bcn::DIAG_BC1, "mip 1/9", 2000ull);
    // 11.999s without activity -> not stalled yet
    bcn::VerifyProgressSnapshot sPreStall = tracker.Snapshot(13999ull);
    assert(sPreStall.active_case == "BC1_mips9");
    assert(sPreStall.active_fmt == bcn::DIAG_BC1);
    assert(sPreStall.active_substep == "mip 1/9");
    assert(sPreStall.stalled_ms() == 11999ull);
    assert(sPreStall.is_stalled(12000ull) == false);

    // >= 12s without activity -> automatically flags stall
    bcn::VerifyProgressSnapshot sStalled = tracker.Snapshot(14000ull);
    assert(sStalled.stalled_ms() == 12000ull);
    assert(sStalled.is_stalled(12000ull) == true);

    // Heartbeat clears stall & updates substep
    tracker.Heartbeat("mip 2/9", 14500ull);
    bcn::VerifyProgressSnapshot sRecover = tracker.Snapshot(14600ull);
    assert(sRecover.active_substep == "mip 2/9");
    assert(sRecover.stalled_ms() == 100ull);
    assert(sRecover.is_stalled(12000ull) == false);

    // 2. RecordCaseResult counts PASS, FAIL, SKIP, and ignores notRun
    tracker.RecordCaseResult("BC1_mips9", bcn::DIAG_BC1, true, false, false, false, 15000ull);
    tracker.RecordCaseResult("BC2_UNORM", bcn::DIAG_BC2, false, true, false, false, 15200ull);
    tracker.RecordCaseResult("BC3_subrect", bcn::DIAG_BC3, false, false, true, false, 15400ull);
    tracker.RecordCaseResult("sim_phase8_heap_1m", -1, false, false, false, true, 15600ull);

    bcn::VerifyProgressSnapshot sCounts = tracker.Snapshot(16000ull);
    assert(sCounts.completed_cases == 3);
    assert(sCounts.pass_count == 1);
    assert(sCounts.fail_count == 1);
    assert(sCounts.skip_count == 1);
    assert(sCounts.fmt_done[bcn::DIAG_BC1] == 1 && sCounts.fmt_pass[bcn::DIAG_BC1] == 1);
    assert(sCounts.fmt_done[bcn::DIAG_BC2] == 1 && sCounts.fmt_fail[bcn::DIAG_BC2] == 1);
    assert(sCounts.fmt_done[bcn::DIAG_BC3] == 1 && sCounts.fmt_pass[bcn::DIAG_BC3] == 0);
    assert(std::fabs(sCounts.api_fraction() - (3.0f / 50.0f)) < 1e-4f);

    // 3. Suite fraction across 3 APIs ([2/3 DX11] at ~50% -> ~0.50 overall)
    tracker.Start(0, "DX9", 20, perFmt, 10000ull, true, 1, 3);
    tracker.BeginApiStep(1, "DX11", 40, perFmt, 2, 3, 20000ull);
    for (int i = 0; i < 20; i++) {
        tracker.RecordCaseResult("case_x", bcn::DIAG_BC1, true, false, false, false, 20100ull + (uint64_t)i * 10);
    }
    bcn::VerifyProgressSnapshot sSuite = tracker.Snapshot(25000ull);
    assert(sSuite.is_suite == true);
    assert(sSuite.suite_step == 2 && sSuite.suite_total == 3);
    assert(std::fabs(sSuite.api_fraction() - 0.5f) < 1e-4f);
    assert(std::fabs(sSuite.fraction() - 0.5f) < 1e-4f);

    // 4. Finish locks elapsed_ms and clears stall
    tracker.Finish(28500ull);
    bcn::VerifyProgressSnapshot sFin = tracker.Snapshot(99999ull);
    assert(sFin.state == bcn::VERIFY_COMPLETED);
    assert(sFin.elapsed_ms() == 18500ull);
    assert(sFin.is_stalled(12000ull) == false);

    // 5. Formatting helpers & 7-bit ASCII invariant
    assert(bcn::FormatDurationCompact(0ull) == "00:00.0");
    assert(bcn::FormatDurationCompact(65300ull) == "01:05.3");

    std::string cliActive = bcn::FormatCliProgressLine(sCounts, 1);
    assert(IsPureAsciiLine(cliActive));
    assert(cliActive.find("[/]") != std::string::npos);
    assert(cliActive.find("DX11") != std::string::npos);

    // Default-threshold stall formatting: a single long driver call
    // (cold PanVK pipeline compile) legitimately exceeds the old 12s
    // threshold, so the default is now 45s (see bcn_verify_progress.hpp).
    bcn::VerifyProgressTracker stallTracker;
    stallTracker.Start(2, "DX12", 105, perFmt, 1000ull, false, 1, 1);
    stallTracker.BeginCase("sim_phase9_pso_cache_burst", bcn::DIAG_BC5, "pso_cold_3", 2000ull);
    bcn::VerifyProgressSnapshot sStalled45 =
        stallTracker.Snapshot(2000ull + bcn::kDefaultVerifyStallMs);
    assert(sStalled45.is_stalled());
    std::string cliStall = bcn::FormatCliProgressLine(sStalled45, 2);
    assert(IsPureAsciiLine(cliStall));
    assert(cliStall.find("STALL 120.0s") != std::string::npos);
    assert(cliStall.find("sim_phase9_pso_cache_b") != std::string::npos); // label truncated to 23 chars

    std::string cliFin = bcn::FormatCliProgressLine(sFin, 0);
    assert(IsPureAsciiLine(cliFin));
    assert(cliFin.find("[OK]") != std::string::npos);
    assert(cliFin.find("00:18.5") != std::string::npos);

    // 6. Incremental RESULT line parsing
    std::string cname, fmtStr;
    bool ok = false, failed = false, skipped = false, notRun = false;
    assert(bcn::ParseIncrementalResultLine(
        "RESULT case=BC1_UNORM fmt=BC1_UNORM vke=BC1_RGBA_UNORM_BLOCK w=256 h=256 mips=1 layers=1 mode=shader raw_min=0.0000 raw_max=1.0000 max_delta=0.0118 limit=0.0235 ok=1 ms=4",
        &cname, &fmtStr, &ok, &failed, &skipped, &notRun));
    assert(cname == "BC1_UNORM" && fmtStr == "BC1_UNORM");
    assert(ok && !failed && !skipped && !notRun);
    assert(bcn::MapDiagFamilyFromFmtStr(fmtStr) == bcn::DIAG_BC1);

    assert(bcn::ParseIncrementalResultLine(
        "RESULT case=BC3_subrect fmt=BC3_UNORM ok=0 skipped=1 reason=d3d11_no_subrect_update",
        &cname, &fmtStr, &ok, &failed, &skipped, &notRun));
    assert(cname == "BC3_subrect" && skipped && !ok && !failed && !notRun);

    assert(bcn::ParseIncrementalResultLine(
        "RESULT case=sim_phase8_heap_1m fmt=DX12_SIM ok=0 not_run=1 reason=requires_flag_dx12_heavy",
        &cname, &fmtStr, &ok, &failed, &skipped, &notRun));
    assert(notRun && !ok && !failed && !skipped);

    assert(bcn::ParseIncrementalResultLine("# summary pass=10 fail=0", &cname, &fmtStr, &ok, &failed, &skipped, &notRun) == false);

    // 7. EstimateVerificationTotals sanity across APIs (incl. PanProbe, Courtyard, --sim=panprobe, and --quick)
    {
        bcn::Options opt{};
        opt.full = true;
        int est9 = 0, est11 = 0, est12 = 0, estGl = 0, estVk = 0;
        int fmt9[bcn::DIAG_COUNT]{}, fmt11[bcn::DIAG_COUNT]{}, fmt12[bcn::DIAG_COUNT]{};
        bcn::EstimateVerificationTotals(opt, bcn::API_DX9, &est9, fmt9);
        bcn::EstimateVerificationTotals(opt, bcn::API_DX11, &est11, fmt11);
        bcn::EstimateVerificationTotals(opt, bcn::API_DX12, &est12, fmt12);
        bcn::EstimateVerificationTotals(opt, bcn::API_GL, &estGl, nullptr);
        bcn::EstimateVerificationTotals(opt, bcn::API_VK, &estVk, nullptr);
        assert(est9 == 49 && est11 == 76 && est12 == 79);
        assert(estGl == 62 && estVk == 62);
        assert(fmt11[bcn::DIAG_BC1] > 0 && fmt11[bcn::DIAG_BC6H] > 0 && fmt11[bcn::DIAG_BC7] > 0);

        bcn::Options optNoCourt = opt;
        setenv("BCNBENCH_NO_COURTYARD", "1", 1);
        int est9Off = 0, est11Off = 0, estGlOff = 0;
        bcn::EstimateVerificationTotals(optNoCourt, bcn::API_DX9, &est9Off, nullptr);
        bcn::EstimateVerificationTotals(optNoCourt, bcn::API_DX11, &est11Off, nullptr);
        bcn::EstimateVerificationTotals(optNoCourt, bcn::API_GL, &estGlOff, nullptr);
        unsetenv("BCNBENCH_NO_COURTYARD");
        assert(est9Off == 45 && est11Off == 72 && estGlOff == 58);

        bcn::Options optCourtOnly{};
        optCourtOnly.verify = true;
        optCourtOnly.formats = "courtyard";
        int estCourt = 0;
        bcn::EstimateVerificationTotals(optCourtOnly, bcn::API_DX11, &estCourt, nullptr);
        // 4 courtyard cases + 22 DX11 sim/panprobe rows (matching EstimateVerificationTotals design)
        assert(estCourt == 26);

        bcn::Options optPp{};
        optPp.verify = true;
        optPp.sim = "panprobe";
        int pp9 = 0, pp11 = 0, pp12 = 0;
        bcn::EstimateVerificationTotals(optPp, bcn::API_DX9, &pp9, nullptr);
        bcn::EstimateVerificationTotals(optPp, bcn::API_DX11, &pp11, nullptr);
        bcn::EstimateVerificationTotals(optPp, bcn::API_DX12, &pp12, nullptr);
        assert(pp9 == 5 && pp11 == 7 && pp12 == 7);

        bcn::Options optQuick{};
        optQuick.quick = true;
        optQuick.verify = true;
        int q9 = 0, q11 = 0, q12 = 0;
        bcn::EstimateVerificationTotals(optQuick, bcn::API_DX9, &q9, nullptr);
        bcn::EstimateVerificationTotals(optQuick, bcn::API_DX11, &q11, nullptr);
        bcn::EstimateVerificationTotals(optQuick, bcn::API_DX12, &q12, nullptr);
        assert(q9 == 5 && q11 == 5 && q12 == 6);
    }

    // 7. Stall-abort watchdog: request at >=30s without activity, consumed once
    {
        bcn::VerifyProgressTracker t2;
        t2.Start(2, "DX12", 105, perFmt, 1000ull, false, 1, 1);
        t2.BeginCase("some_long_case", bcn::DIAG_BC1, "sub", 2000ull);
        t2.MaybeRequestStallAbort(bcn::kVerifyStallSkipMs, 61999ull);
        assert(!t2.ShouldAbortCurrentCase());
        t2.MaybeRequestStallAbort(bcn::kVerifyStallSkipMs, 62000ull);
        assert(t2.ShouldAbortCurrentCase());
        assert(t2.TakeAbortRequest());
        assert(!t2.TakeAbortRequest());
        assert(!t2.ShouldAbortCurrentCase());
    }

    std::printf("[test:verify_progress] All verification progress & stall detection tests PASSED.\n");
    return 0;
}
