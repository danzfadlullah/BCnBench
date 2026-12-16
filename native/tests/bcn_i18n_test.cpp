// native/tests/bcn_i18n_test.cpp — Host unit test for 5-language dictionary, RTL detection, and strict 7-bit ASCII log invariant
#include "../bcn_i18n.hpp"
#include "../bcn_bench_verify.hpp"
#include "../bcn_result.hpp"
#include "../bcn_unified_report.hpp"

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
    assert(bcn::ParseLanguageCode("xyz") == bcn::LANG_EN);

    // 3. Right-to-Left (RTL) reading order checks
    assert(bcn::IsRtl(bcn::LANG_AR) == true);
    assert(bcn::IsRtl(bcn::LANG_EN) == false);
    assert(bcn::IsRtl(bcn::LANG_ID) == false);
    assert(bcn::IsRtl(bcn::LANG_RU) == false);
    assert(bcn::IsRtl(bcn::LANG_ZH) == false);
    std::printf("  - RTL detection verified (Arabic is RTL, other 4 are LTR).\n");

    // 4. Non-ASCII presence check: Localized UI strings for RU, ZH, AR contain non-ASCII characters
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_RU)));
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_ZH)));
    assert(HasNonAscii(bcn::Tr(bcn::STR_CARD_ALL_PASSED_TITLE, bcn::LANG_AR)));
    assert(HasNonAscii(bcn::Tr(bcn::STR_BTN_RUN_GAME_SUITE, bcn::LANG_AR)));
    std::printf("  - Confirmed non-English translations contain non-ASCII code points.\n");

    // 5. Strict 7-bit ASCII Log Invariant across all 5 active languages
    bcn::Options fullOpt{};
    fullOpt.full = true;
    const auto vkCases = bcn::GameSuiteCases(bcn::API_VK, fullOpt);
    assert(vkCases.size() == 7);

    for (int l = 0; l < bcn::LANG_COUNT; l++) {
        bcn::SetCurrentLanguage((bcn::UiLanguage)l);

        bcn::GamePassEval eval{};
        eval.ok = true;
        eval.rawMin = 0.02f;
        eval.rawMax = 0.98f;
        eval.maxDelta = 0.014f;
        eval.checksumToken = "avg_rgba=0.320,0.280,0.410,1.000#a1b2c3d4";

        bcn::ResultRow rPass = bcn::MakeGamePassResultRow(vkCases[2], "VK", eval, 19);
        assert(IsPureAscii(bcn::FormatResult(rPass)));

        bcn::ResultRow rFeat = bcn::MakeGameFeaturePassRow(vkCases[0], "VK", "timeline_bindless_ok", 3);
        assert(IsPureAscii(bcn::FormatResult(rFeat)));

        bcn::ResultRow rSkip = bcn::MakeGameSkippedRow(vkCases[1], "VK", "vk_dynamic_rendering_unsupported", vkCases[1].fallbackNote, 0);
        assert(IsPureAscii(bcn::FormatResult(rSkip)));

        bcn::DxvkEngageInfo eng{};
        eng.logFound = true;
        eng.dxvkVersion = "v2.5.1";
        eng.gplStatus = "supported";
        eng.descriptorBufferStatus = "1";
        eng.foundConfigEnv = true;
        eng.deviceName = "NVIDIA_GeForce_RTX_4090";
        assert(IsPureAscii(bcn::FormatEngageResultComment("dx11", eng)));

        bcn::ParsedApiResult apiRes = bcn::ParseApiResultText(
            "VK",
            "BCnBench x64 api=vk adapter=RADV_Test\n" +
            bcn::FormatResult(rFeat) + "\n" +
            bcn::FormatResult(rPass) + "\n" +
            "SUMMARY pass=2 fail=0 skipped=0 limited=0 uploads=2 exit=0\n",
            true, true, 0);
        std::string report = bcn::FormatUnifiedSuiteReport({ apiRes }, "x64", false);
        assert(IsPureAscii(report));
    }
    std::printf("  - Strict 7-bit ASCII Invariant verified across all 5 active languages.\n");

    std::printf("[test:i18n] All i18n & ASCII invariant tests PASSED.\n");
    return 0;
}
