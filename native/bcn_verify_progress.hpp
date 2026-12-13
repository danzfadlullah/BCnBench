// bcn_verify_progress.hpp — Thread-safe, Windows-header-free verification progress & stall tracker
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace bcn {

// 120s (was 12s, briefly 45s): a single cold pipeline compile on
// PanVK through DXVM legitimately blocks one worker call for tens
// of seconds (observed >50s in the DX12 PSO burst when the GUI
// process also holds the 3D-bench device), which tripped the stall
// banner while the case was progressing normally. Heartbeats
// cannot fire from inside that call. True hangs (e.g. the DX9
// presenter stall) still surface within two minutes.
static constexpr uint64_t kDefaultVerifyStallMs = 120000ull;
// Cooperative stall-abort threshold: if the worker produces no
// heartbeat for this long, the GUI watchdog requests an abort of
// the active case; the worker stops at its next safe point (burst
// loops, sliced fence waits) and the case is recorded as skipped
// with reason=stall_timeout_60s instead of blocking the suite.
// A single driver call that blocks longer than this cannot be
// interrupted mid-call; the abort takes effect right after it
// returns, at the next safe point or at record time. 60s rather
// than 30s: a single cold PanVK pipeline compile legitimately
// blocks for over 50s in-process (observed), while ordinary cases
// finish in well under a second and bursts are timeboxed to 2.5s
// by design, so 60s separates slow-but-healthy from truly stuck.
static constexpr uint64_t kVerifyStallSkipMs = 60000ull;
static constexpr int kProgressDiagCount = 7;

inline uint64_t MonotonicNowMs() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    uint64_t ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return ms == 0 ? 1ull : ms;
}

inline int MapDiagFamilyFromFmtStr(const std::string& fmtStr) {
    if (fmtStr.rfind("BC1", 0) == 0) return 0; // DIAG_BC1
    if (fmtStr.rfind("BC2", 0) == 0) return 1; // DIAG_BC2
    if (fmtStr.rfind("BC3", 0) == 0) return 2; // DIAG_BC3
    if (fmtStr.rfind("BC4", 0) == 0) return 3; // DIAG_BC4
    if (fmtStr.rfind("BC5", 0) == 0) return 4; // DIAG_BC5
    if (fmtStr.rfind("BC6H", 0) == 0) return 5; // DIAG_BC6H
    if (fmtStr.rfind("BC7", 0) == 0) return 6; // DIAG_BC7
    return -1;
}

enum VerifyPhaseState {
    VERIFY_IDLE = 0,
    VERIFY_RUNNING = 1,
    VERIFY_COMPLETED = 2
};

struct VerifyProgressSnapshot {
    VerifyPhaseState state = VERIFY_IDLE;
    int api = 1;                  // 0=DX9, 1=DX11, 2=DX12
    std::string api_tag = "DX11"; // "DX9", "DX11", "DX12"
    bool is_suite = false;
    int suite_step = 1;           // 1..3
    int suite_total = 1;          // 1 or 3

    int total_cases = 0;
    int completed_cases = 0;
    int pass_count = 0;
    int fail_count = 0;
    int skip_count = 0;

    int fmt_total[kProgressDiagCount]{};
    int fmt_done[kProgressDiagCount]{};
    int fmt_pass[kProgressDiagCount]{};
    int fmt_fail[kProgressDiagCount]{};

    int active_fmt = -1;
    std::string active_case;
    std::string active_substep;

    uint64_t started_ms = 0;
    uint64_t last_activity_ms = 0;
    uint64_t finished_ms = 0;
    uint64_t now_ms = 0;

    uint64_t elapsed_ms() const {
        if (state == VERIFY_IDLE || started_ms == 0) return 0;
        uint64_t endMs = (state == VERIFY_COMPLETED && finished_ms >= started_ms)
            ? finished_ms
            : now_ms;
        return endMs > started_ms ? (endMs - started_ms) : 0;
    }

    uint64_t stalled_ms() const {
        if (state != VERIFY_RUNNING || last_activity_ms == 0) return 0;
        return now_ms > last_activity_ms ? (now_ms - last_activity_ms) : 0;
    }

    bool is_stalled(uint64_t threshold_ms = kDefaultVerifyStallMs) const {
        return state == VERIFY_RUNNING && stalled_ms() >= threshold_ms;
    }

    float api_fraction() const {
        if (state == VERIFY_COMPLETED) return 1.0f;
        if (total_cases <= 0) return 0.0f;
        float f = (float)completed_cases / (float)total_cases;
        if (f < 0.0f) return 0.0f;
        if (f > 1.0f) return 1.0f;
        return f;
    }

    float fraction() const {
        if (state == VERIFY_COMPLETED) return 1.0f;
        if (state == VERIFY_IDLE) return 0.0f;
        int stTotal = suite_total > 0 ? suite_total : 1;
        int stStep = std::max(1, std::min(suite_step, stTotal));
        float overall = ((float)(stStep - 1) + api_fraction()) / (float)stTotal;
        if (overall < 0.0f) return 0.0f;
        if (overall > 1.0f) return 1.0f;
        return overall;
    }
};

class VerifyProgressTracker {
public:
    VerifyProgressTracker() {
        lock_.clear();
    }

    void Start(int api,
               const std::string& apiTag,
               int estimatedTotal,
               const int perFmtTotals[kProgressDiagCount],
               uint64_t nowMs = 0,
               bool isSuite = false,
               int suiteStep = 1,
               int suiteTotal = 1) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        snap_ = VerifyProgressSnapshot{};
        snap_.state = VERIFY_RUNNING;
        snap_.api = api;
        snap_.api_tag = apiTag;
        snap_.is_suite = isSuite;
        snap_.suite_step = std::max(1, suiteStep);
        snap_.suite_total = std::max(1, suiteTotal);
        snap_.total_cases = std::max(0, estimatedTotal);
        if (perFmtTotals) {
            for (int i = 0; i < kProgressDiagCount; i++) {
                snap_.fmt_total[i] = std::max(0, perFmtTotals[i]);
            }
        }
        snap_.started_ms = nowMs;
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
        abort_requested_ = false;
        abort_case_.clear();
    }

    void BeginApiStep(int api,
                      const std::string& apiTag,
                      int estimatedTotal,
                      const int perFmtTotals[kProgressDiagCount],
                      int suiteStep,
                      int suiteTotal,
                      uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING) {
            snap_ = VerifyProgressSnapshot{};
            snap_.state = VERIFY_RUNNING;
            snap_.started_ms = nowMs;
        }
        snap_.api = api;
        snap_.api_tag = apiTag;
        snap_.is_suite = (suiteTotal > 1);
        snap_.suite_step = std::max(1, suiteStep);
        snap_.suite_total = std::max(1, suiteTotal);
        snap_.total_cases = std::max(0, estimatedTotal);
        snap_.completed_cases = 0;
        for (int i = 0; i < kProgressDiagCount; i++) {
            snap_.fmt_total[i] = perFmtTotals ? std::max(0, perFmtTotals[i]) : 0;
            snap_.fmt_done[i] = 0;
            snap_.fmt_pass[i] = 0;
            snap_.fmt_fail[i] = 0;
        }
        snap_.active_fmt = -1;
        snap_.active_case.clear();
        snap_.active_substep.clear();
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
    }

    void BeginCase(const std::string& caseName,
                   int diagFmt,
                   const std::string& substep = std::string(),
                   uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING) return;
        snap_.active_case = caseName;
        snap_.active_fmt = (diagFmt >= 0 && diagFmt < kProgressDiagCount) ? diagFmt : -1;
        snap_.active_substep = substep;
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
    }

    void Heartbeat(const std::string& substep = std::string(), uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING) return;
        if (!substep.empty()) snap_.active_substep = substep;
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
    }

    // Watchdog (called from the GUI thread while verifying): if no
    // heartbeat arrived for thresholdMs, request abort of the active
    // case. Idempotent per case; consumed by TakeAbortRequest().
    void MaybeRequestStallAbort(uint64_t thresholdMs = kVerifyStallSkipMs,
                                uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING || abort_requested_) return;
        if (snap_.last_activity_ms && nowMs >= snap_.last_activity_ms &&
            nowMs - snap_.last_activity_ms >= thresholdMs) {
            abort_requested_ = true;
            abort_case_ = snap_.active_case;
            snap_.active_substep = "stall_timeout_60s (skipping...)";
            snap_.now_ms = nowMs;
        }
    }

    bool ShouldAbortCurrentCase() const {
        Guard g(lock_);
        return abort_requested_;
    }

    // Consume a pending abort request at record time. Returns true
    // once per watchdog request.
    bool TakeAbortRequest() {
        Guard g(lock_);
        if (!abort_requested_) return false;
        abort_requested_ = false;
        abort_case_.clear();
        return true;
    }

    void SetActiveLabel(const std::string& caseName,
                        const std::string& substep = std::string(),
                        uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING) return;
        snap_.active_case = caseName;
        snap_.active_substep = substep;
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
    }

    void RecordCaseResult(const std::string& caseName,
                          int diagFmt,
                          bool passed,
                          bool failed,
                          bool skipped,
                          bool notRun,
                          uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state != VERIFY_RUNNING) return;
        snap_.last_activity_ms = nowMs;
        snap_.now_ms = nowMs;
        snap_.active_case = caseName;
        snap_.active_substep.clear();
        if (notRun) return;

        snap_.completed_cases++;
        if (snap_.total_cases < snap_.completed_cases) {
            snap_.total_cases = snap_.completed_cases;
        }
        if (skipped) {
            snap_.skip_count++;
        } else if (failed || !passed) {
            snap_.fail_count++;
        } else {
            snap_.pass_count++;
        }

        if (diagFmt >= 0 && diagFmt < kProgressDiagCount) {
            snap_.active_fmt = diagFmt;
            snap_.fmt_done[diagFmt]++;
            if (snap_.fmt_total[diagFmt] < snap_.fmt_done[diagFmt]) {
                snap_.fmt_total[diagFmt] = snap_.fmt_done[diagFmt];
            }
            if (!skipped) {
                if (failed || !passed) snap_.fmt_fail[diagFmt]++;
                else snap_.fmt_pass[diagFmt]++;
            }
        }
    }

    void Finish(uint64_t nowMs = 0) {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        if (snap_.state == VERIFY_IDLE) return;
        snap_.state = VERIFY_COMPLETED;
        snap_.finished_ms = nowMs;
        snap_.now_ms = nowMs;
        snap_.active_substep.clear();
    }

    void Reset() {
        Guard g(lock_);
        snap_ = VerifyProgressSnapshot{};
    }

    VerifyProgressSnapshot Snapshot(uint64_t nowMs = 0) const {
        if (nowMs == 0) nowMs = MonotonicNowMs();
        Guard g(lock_);
        VerifyProgressSnapshot copy = snap_;
        copy.now_ms = nowMs;
        return copy;
    }

private:
    struct Guard {
        std::atomic_flag& flag_;
        explicit Guard(std::atomic_flag& f) : flag_(f) {
            while (flag_.test_and_set(std::memory_order_acquire)) {}
        }
        ~Guard() {
            flag_.clear(std::memory_order_release);
        }
    };

    mutable std::atomic_flag lock_ = ATOMIC_FLAG_INIT;
    bool abort_requested_ = false;
    std::string abort_case_;
    VerifyProgressSnapshot snap_{};
};

inline std::string FormatDurationCompact(uint64_t ms) {
    uint64_t totalTenths = ms / 100ull;
    uint64_t tenths = totalTenths % 10ull;
    uint64_t totalSec = totalTenths / 10ull;
    uint64_t sec = totalSec % 60ull;
    uint64_t min = totalSec / 60ull;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02llu:%02llu.%llu",
                  (unsigned long long)min,
                  (unsigned long long)sec,
                  (unsigned long long)tenths);
    return std::string(buf);
}

inline std::string FormatCliProgressLine(const VerifyProgressSnapshot& snap,
                                         int frameIdx,
                                         uint64_t stallThresholdMs = kDefaultVerifyStallMs) {
    const std::string dur = FormatDurationCompact(snap.elapsed_ms());
    if (snap.state == VERIFY_COMPLETED) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "[%s] %s done: %d PASS, %d FAIL, %d SKIP (%s)",
                      snap.fail_count == 0 ? "OK" : "FAIL",
                      snap.is_suite ? "ALL" : snap.api_tag.c_str(),
                      snap.pass_count, snap.fail_count, snap.skip_count,
                      dur.c_str());
        return std::string(buf);
    }

    static const char kSpin[4] = { '|', '/', '-', '\\' };
    const char spinChar = kSpin[(frameIdx & 3)];
    const bool stalled = snap.is_stalled(stallThresholdMs);

    char scope[32];
    if (snap.is_suite) {
        std::snprintf(scope, sizeof(scope), "[%d/%d %s]",
                      snap.suite_step, snap.suite_total, snap.api_tag.c_str());
    } else {
        std::snprintf(scope, sizeof(scope), "%s", snap.api_tag.c_str());
    }

    constexpr int kBarW = 14;
    char bar[kBarW + 1];
    float frac = snap.api_fraction();
    if (snap.total_cases > 0) {
        int filled = (int)std::floor(frac * (float)kBarW);
        if (filled < 0) filled = 0;
        if (filled > kBarW) filled = kBarW;
        for (int i = 0; i < kBarW; i++) {
            if (i < filled) bar[i] = '=';
            else if (i == filled && snap.state == VERIFY_RUNNING) bar[i] = '>';
            else bar[i] = ' ';
        }
    } else {
        int pulsePos = (frameIdx % (kBarW - 2));
        for (int i = 0; i < kBarW; i++) {
            bar[i] = (i >= pulsePos && i < pulsePos + 3) ? '=' : ' ';
        }
    }
    bar[kBarW] = '\0';

    std::string label = snap.active_case.empty() ? "initializing" : snap.active_case;
    if (!snap.active_substep.empty()) {
        label += " (" + snap.active_substep + ")";
    }
    if (label.size() > 26) {
        label = label.substr(0, 23) + "...";
    }

    char countBuf[24];
    if (snap.total_cases > 0) {
        std::snprintf(countBuf, sizeof(countBuf), "%d/%d", snap.completed_cases, snap.total_cases);
    } else {
        std::snprintf(countBuf, sizeof(countBuf), "%d", snap.completed_cases);
    }

    char out[256];
    if (stalled) {
        double stallSec = (double)snap.stalled_ms() / 1000.0;
        std::snprintf(out, sizeof(out),
                      "[!] STALL %.1fs %s [%s] %s %s | %s",
                      stallSec, scope, bar, countBuf, label.c_str(), dur.c_str());
    } else {
        std::snprintf(out, sizeof(out),
                      "[%c] %s [%s] %s %s | %s",
                      spinChar, scope, bar, countBuf, label.c_str(), dur.c_str());
    }
    return std::string(out);
}

inline bool ParseIncrementalResultLine(const std::string& line,
                                       std::string* outCaseName,
                                       std::string* outFmtStr,
                                       bool* outPassed,
                                       bool* outFailed,
                                       bool* outSkipped,
                                       bool* outNotRun) {
    if (line.rfind("RESULT ", 0) != 0) return false;
    auto extractTok = [&](const char* key) -> std::string {
        std::string pat = std::string(" ") + key + "=";
        size_t pos = line.find(pat);
        if (pos == std::string::npos) return "";
        size_t valStart = pos + pat.size();
        size_t valEnd = line.find(' ', valStart);
        if (valEnd == std::string::npos) valEnd = line.size();
        while (valEnd > valStart && (line[valEnd - 1] == '\r' || line[valEnd - 1] == '\n')) valEnd--;
        return line.substr(valStart, valEnd - valStart);
    };

    if (outCaseName) *outCaseName = extractTok("case");
    if (outFmtStr) *outFmtStr = extractTok("fmt");

    bool isNotRun = (line.find(" not_run=1") != std::string::npos);
    bool isSkipped = (line.find(" skipped=1") != std::string::npos);
    bool isOk1 = (line.find(" ok=1") != std::string::npos);
    bool isOk0 = (line.find(" ok=0") != std::string::npos);

    if (outNotRun) *outNotRun = isNotRun;
    if (outSkipped) *outSkipped = isSkipped;
    if (outPassed) *outPassed = (!isNotRun && !isSkipped && isOk1);
    if (outFailed) *outFailed = (!isNotRun && !isSkipped && (isOk0 || !isOk1));
    return true;
}

} // namespace bcn
