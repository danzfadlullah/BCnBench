// bcn_i18n.hpp — 5-Language UI Localization (EN, ID, RU, ZH, AR) and RTL support for BCnBench
#pragma once

#include <string>
#include <vector>

namespace bcn {

enum UiLanguage {
    LANG_EN = 0, // English (Default)
    LANG_ID = 1, // Bahasa Indonesia
    LANG_RU = 2, // Русский
    LANG_ZH = 3, // 简体中文
    LANG_AR = 4, // العربية (RTL)
    LANG_COUNT = 5
};

enum StringId {
    STR_APP_TITLE,
    STR_LANGUAGE,
    STR_TAB_DX9,
    STR_TAB_DX11,
    STR_TAB_DX12,
    STR_TAB_GL,
    STR_TAB_OVERVIEW,
    STR_TAB_VK,
    STR_SEC_COMPAT,
    STR_SEC_BENCH,
    STR_STATUS_READY,
    STR_STATUS_ALL_PASSED,
    STR_STATUS_FAILURES,
    STR_STATUS_UNAVAILABLE,
    STR_STATUS_RUNNING,
    STR_CARD_ALL_PASSED_TITLE,
    STR_CARD_ALL_PASSED_SUB,
    STR_CARD_FAIL_TITLE,
    STR_CARD_FAIL_SUB,
    STR_CARD_READY_TITLE,
    STR_CARD_READY_SUB,
    STR_CARD_UNAVAIL_TITLE,
    STR_CARD_UNAVAIL_SUB,
    STR_BTN_RUN_VERIFY,
    STR_BTN_RUN_ALL,
    STR_BTN_RUN_BENCH,
    STR_BTN_TECH_DETAILS_SHOW,
    STR_BTN_TECH_DETAILS_HIDE,
    STR_BTN_ADV_OPTIONS_SHOW,
    STR_BTN_ADV_OPTIONS_HIDE,
    STR_BTN_COPY_CAPS,
    STR_BTN_SAVE_REPORT,
    STR_BTN_CONSOLE,
    STR_BTN_RERUN,
    STR_LBL_GPU,
    STR_LBL_DRIVER,
    STR_LBL_VRAM,
    STR_LBL_SCENE,
    STR_LBL_RES,
    STR_LBL_VSYNC,
    STR_VSYNC_0,
    STR_VSYNC_1,
    STR_LBL_RT,
    STR_RT_AUTO,
    STR_RT_F32,
    STR_RT_F16,
    STR_RT_B8,
    STR_CHK_FORCE_BC,
    STR_CHK_DUMP_PNG,
    STR_CHK_DX12_HEAVY,
    STR_CHK_DX12_PIPELIB,
    STR_PIPELIB_WARN_ENABLE,
    STR_PIPELIB_WARN_DISABLE,
    STR_CHK_DX12_PSO_BURST,
    STR_PSO_BURST_WARN_ENABLE,
    STR_PSO_BURST_WARN_DISABLE,
    STR_SCENE_CUBE,
    STR_SCENE_COURTYARD,
    STR_PRESET_MASONRY,
    STR_PRESET_ALLOY,
    STR_PRESET_RUNIC,
    STR_TBL_FORMAT,
    STR_TBL_STATUS,
    STR_TBL_CAPS,
    STR_TBL_DELTA,
    STR_TBL_LIMIT,
    STR_TBL_PROGRESS,
    STR_STAT_PASS,
    STR_STAT_FAIL,
    STR_STAT_SKIP,
    STR_STAT_UNAVAIL,
    STR_STAT_NA,
    STR_STAT_READY,
    STR_STAT_TESTING,
    STR_STAT_STALL,
    STR_CARD_RUNNING_TITLE,
    STR_CARD_STALL_TITLE,
    STR_CARD_DX12_SIM_TITLE,
    STR_CARD_DX12_SIM_SUB,
    STR_SIM_PHASE0,
    STR_SIM_PHASE1,
    STR_SIM_PHASE2,
    STR_SIM_PHASE3,
    STR_SIM_PHASE4,
    STR_SIM_PHASE5,
    STR_SIM_PHASE6,
    STR_SIM_PHASE7,
    STR_SIM_PHASE8,
    STR_OVERVIEW_TITLE,
    STR_OVERVIEW_SUB,
    STR_OVERVIEW_VK_CARD,
    STR_OVERVIEW_GL_CARD,
    STR_OVERVIEW_COPY_INFO,
    STR_OVERVIEW_STATUS_READY,
    STR_OVERVIEW_BTN_REFRESH,
    STR_BTN_EXIT,
    STR_RUNALL_SUMMARY_TITLE,
    STR_STRING_COUNT
};

const char* LanguageName(UiLanguage lang);
const char* LanguageCode(UiLanguage lang);
bool IsRtl(UiLanguage lang);

void SetCurrentLanguage(UiLanguage lang);
UiLanguage GetCurrentLanguage();

UiLanguage DetectSystemLanguage();
UiLanguage ParseLanguageCode(const char* code);

const char* Tr(StringId id, UiLanguage lang = GetCurrentLanguage());

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
std::wstring TrW(StringId id, UiLanguage lang = GetCurrentLanguage());
#endif

} // namespace bcn
