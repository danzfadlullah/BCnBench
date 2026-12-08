// native/tests/bcn_i18n_test.cpp — Host unit test for i18n dictionary, locale detection, and strict 7-bit ASCII log invariant
#include "../bcn_i18n.hpp"
#include "../bcn_result.hpp"
#include "../bcn_dx12_sim.hpp"
#include "../bcn_diag.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

static bool IsPureAscii(const std::string& str) {
    for (unsigned char c : str) {
        if (c < 0x20 && c != '\r' && c != '\n' && c != '\t') return false;
        if (c > 0x7E) return false;
    }
    return true;
}

static bool HasNonAscii(const std::string& str) {
    for (unsigned char c : str) {
        if (c > 0x7E) return true;
    }
    return false;
}

int main() {
    std::printf("[test:i18n] Running 5-language dictionary & ASCII invariant tests...\n");

    // 1. Completeness test: All string IDs must have valid, non-empty text in all 5 languages
    for (int l = 0; l < bcn::LANG_COUNT; l++) {
        bcn::UiLanguage lang = (bcn::UiLanguage)l;
        assert(bcn::LanguageName(lang) != nullptr && std::strlen(bcn::LanguageName(lang)) > 0);
        assert(bcn::LanguageCode(lang) != nullptr && std::strlen(bcn::LanguageCode(lang)) > 0);

        for (int s = 0; s < bcn::STR_STRING_COUNT; s++) {
            bcn::StringId sid = (bcn::StringId)s;
            const char* tr = bcn::Tr(sid, lang);
            assert(tr != nullptr);
            assert(std::strlen(tr) > 0);
        }
    }
    std::printf("  - 5-language dictionary completeness verified across %d string IDs.\n", (int)bcn::STR_STRING_COUNT);

    // 2. Language codes & names
    assert(std::string(bcn::LanguageCode(bcn::LANG_EN)) == "en");
    assert(std::string(bcn::LanguageCode(bcn::LANG_ID)) == "id");
    assert(std::string(bcn::LanguageCode(bcn::LANG_RU)) == "ru");
    assert(std::string(bcn::LanguageCode(bcn::LANG_ZH)) == "zh");
    assert(std::string(bcn::LanguageCode(bcn::LANG_AR)) == "ar");

    assert(bcn::ParseLanguageCode("en") == bcn::LANG_EN);
    assert(bcn::ParseLanguageCode("en_US") == bcn::LANG_EN);
    assert(bcn::ParseLanguageCode("id") == bcn::LANG_ID);
    assert(bcn::ParseLanguageCode("id_ID") == bcn::LANG_ID);
    assert(bcn::ParseLanguageCode("in") == bcn::LANG_ID);
    assert(bcn::ParseLanguageCode("ru") == bcn::LANG_RU);
    assert(bcn::ParseLanguageCode("ru_RU") == bcn::LANG_RU);
    assert(bcn::ParseLanguageCode("zh") == bcn::LANG_ZH);
    assert(bcn::ParseLanguageCode("zh_CN") == bcn::LANG_ZH);
    assert(bcn::ParseLanguageCode("ar") == bcn::LANG_AR);
    assert(bcn::ParseLanguageCode("ar_SA") == bcn::LANG_AR);
    assert(bcn::ParseLanguageCode("xyz") == bcn::LANG_EN); // fallback

    // 3. Right-to-Left (RTL) reading order checks
    assert(bcn::IsRtl(bcn::LANG_AR) == true);
    assert(bcn::IsRtl(bcn::LANG_EN) == false);
    assert(bcn::IsRtl(bcn::LANG_ID) == false);
    assert(bcn::IsRtl(bcn::LANG_RU) == false);
    assert(bcn::IsRtl(bcn::LANG_ZH) == false);
    std::printf("  - RTL detection verified (Arabic is RTL, other 4 are LTR).\n");

    // 4. Non-ASCII presence check: Localized UI strings for ID, RU, ZH, AR contain non-ASCII characters
    // This establishes the invariant that if localized UI strings ever leak into machine logs,
    // the pure ASCII test will guaranteed fail.
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_RU)));
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_ZH)));
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_AR)));
    std::printf("  - Confirmed non-English translations contain non-ASCII code points.\n");

    // 5. Strict 7-bit ASCII Log Invariant:
    // Regardless of which language is active, RESULT log lines and Caps reports MUST be 100% 7-bit ASCII.
    for (int l = 0; l < bcn::LANG_COUNT; l++) {
        bcn::SetCurrentLanguage((bcn::UiLanguage)l);

        // A. FormatResult for standard passing row
        bcn::ResultRow r1{};
        r1.case_name = "BC7_UNORM_mips9";
        r1.fmt = "BC7_UNORM";
        r1.vke = "BC7_UNORM_BLOCK";
        r1.mode = "shader";
        r1.w = 256;
        r1.h = 256;
        r1.mips = 9;
        r1.layers = 1;
        r1.raw_min = 0.0f;
        r1.raw_max = 1.0f;
        r1.max_delta = 0.0125f;
        r1.limit = 0.0235f;
        r1.ms = 42;
        std::string s1 = bcn::FormatResult(r1);
        assert(IsPureAscii(s1));

        // B. FormatResult for skipped row with reason
        bcn::ResultRow r2{};
        r2.case_name = "sim_phase0_device";
        r2.fmt = "DX12_SIM";
        r2.vke = "VK_FORMAT_UNDEFINED";
        r2.mode = "sim";
        r2.skipped = true;
        r2.reason = "device_unavailable";
        std::string s2 = bcn::FormatResult(r2);
        assert(IsPureAscii(s2));

        // C. FormatResult for not_run row
        bcn::ResultRow r3{};
        r3.case_name = "sim_phase8_heap_1m";
        r3.fmt = "DX12_SIM";
        r3.vke = "VK_FORMAT_UNDEFINED";
        r3.mode = "sim";
        r3.not_run = true;
        r3.reason = "requires_flag_dx12_heavy";
        std::string s3 = bcn::FormatResult(r3);
        assert(IsPureAscii(s3));

        // D. DX12 Caps Report
        bcn::Dx12ProbeReport rep{};
        rep.deviceCreated = true;
        rep.adapterName = "NVIDIA GeForce RTX 4090";
        rep.driverVersion = "560.94";
        rep.negotiatedFeatureLevel = 0xc200;
        rep.highestShaderModel = 0x66;
        rep.optionsQueried = true;
        rep.resourceBindingTier = 3;
        rep.conservativeRasterTier = 3;
        rep.tiledResourcesTier = 3;
        rep.rootSigQueried = true;
        rep.maxRootSigVersion = 2;
        rep.options7Queried = true;
        rep.meshShaderTier = 10;
        rep.bcnFormats.push_back({"DXGI_FORMAT_BC7_UNORM", 0x1u, 0x0u, true});
        std::string capsReport = bcn::FormatDx12CapsReport(rep, "BCnBench DX12");
        assert(IsPureAscii(capsReport));
    }
    std::printf("  - Strict 7-bit ASCII Invariant verified across all 5 active languages.\n");

    std::printf("[test:i18n] All i18n & ASCII invariant tests PASSED.\n");
    return 0;
}
