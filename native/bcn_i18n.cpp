// bcn_i18n.cpp — Implementation of 5-language UI localization for real-game BCnBench suites
#include "bcn_i18n.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cstdlib>
#include <cstring>
#endif

namespace bcn {

static UiLanguage gCurrentLang = LANG_EN;

const char* LanguageName(UiLanguage lang) {
    switch (lang) {
        case LANG_ID: return "Bahasa Indonesia";
        case LANG_RU: return u8"Русский";
        case LANG_ZH: return u8"简体中文";
        case LANG_AR: return u8"العربية";
        case LANG_EN:
        default:      return "English";
    }
}

const char* LanguageCode(UiLanguage lang) {
    switch (lang) {
        case LANG_ID: return "id";
        case LANG_RU: return "ru";
        case LANG_ZH: return "zh";
        case LANG_AR: return "ar";
        case LANG_EN:
        default:      return "en";
    }
}

bool IsRtl(UiLanguage lang) {
    return lang == LANG_AR;
}

void SetCurrentLanguage(UiLanguage lang) {
    if (lang >= 0 && lang < LANG_COUNT) {
        gCurrentLang = lang;
    }
}

UiLanguage GetCurrentLanguage() {
    return gCurrentLang;
}

UiLanguage ParseLanguageCode(const char* code) {
    if (!code) return LANG_EN;
    if (code[0] == 'i' && (code[1] == 'd' || code[1] == 'n')) return LANG_ID;
    if (code[0] == 'r' && code[1] == 'u') return LANG_RU;
    if (code[0] == 'z' && code[1] == 'h') return LANG_ZH;
    if (code[0] == 'a' && code[1] == 'r') return LANG_AR;
    return LANG_EN;
}

UiLanguage DetectSystemLanguage() {
#if defined(_WIN32)
    LANGID langId = GetUserDefaultUILanguage();
    WORD pri = PRIMARYLANGID(langId);
    if (pri == 0x21) return LANG_ID; // LANG_INDONESIAN
    if (pri == 0x19) return LANG_RU; // LANG_RUSSIAN
    if (pri == 0x04) return LANG_ZH; // LANG_CHINESE
    if (pri == 0x01) return LANG_AR; // LANG_ARABIC
    return LANG_EN;
#else
    const char* envs[] = { "LC_ALL", "LC_MESSAGES", "LANG" };
    for (const char* envKey : envs) {
        const char* val = std::getenv(envKey);
        if (val && val[0] != '\0') {
            if (std::strncmp(val, "id", 2) == 0 || std::strncmp(val, "in", 2) == 0) return LANG_ID;
            if (std::strncmp(val, "ru", 2) == 0) return LANG_RU;
            if (std::strncmp(val, "zh", 2) == 0) return LANG_ZH;
            if (std::strncmp(val, "ar", 2) == 0) return LANG_AR;
        }
    }
    return LANG_EN;
#endif
}

static const char* const kTranslations[STR_STRING_COUNT][LANG_COUNT] = {
    // STR_APP_TITLE
    { "BCnBench", "BCnBench", "BCnBench", "BCnBench", "BCnBench" },

    // STR_LANGUAGE
    { "Language", "Bahasa", u8"Язык", u8"语言", u8"اللغة" },

    // STR_TAB_OVERVIEW
    { "Overview", "Ringkasan", u8"Обзор", u8"概览", u8"نظرة عامة" },

    // STR_TAB_DX9
    { "Direct3D 9", "Direct3D 9", "Direct3D 9", "Direct3D 9", "Direct3D 9" },

    // STR_TAB_DX11
    { "Direct3D 11", "Direct3D 11", "Direct3D 11", "Direct3D 11", "Direct3D 11" },

    // STR_TAB_DX12
    { "Direct3D 12", "Direct3D 12", "Direct3D 12", "Direct3D 12", "Direct3D 12" },

    // STR_TAB_GL
    { "OpenGL", "OpenGL", "OpenGL", "OpenGL", "OpenGL" },

    // STR_TAB_VK
    { "Vulkan", "Vulkan", "Vulkan", "Vulkan", "Vulkan" },

    // STR_SEC_GAME_VIEWPORT
    { "Real-Game Rendering Viewport",
      "Viewport Render Game Nyata",
      u8"Окно игрового рендеринга",
      u8"真实游戏管线视口",
      u8"منفذ عرض محرك اللعبة" },

    // STR_SEC_PASS_RESULTS
    { "Game Pipeline Passes & BCn Verification",
      "Tahap Pipeline Game & Verifikasi BCn",
      u8"Игровые проходы и проверка BCn",
      u8"游戏着色器阶段与 BCn 验证",
      u8"مراحل عرض اللعبة وفحص BCn" },

    // STR_GAME_NAME_DX9
    { "Need for Speed: Most Wanted (2005) [EAGL]",
      "Need for Speed: Most Wanted (2005) [EAGL]",
      "Need for Speed: Most Wanted (2005) [EAGL]",
      "Need for Speed: Most Wanted (2005) [EAGL]",
      "Need for Speed: Most Wanted (2005) [EAGL]" },

    // STR_GAME_DESC_DX9
    { "SM2.0/3.0 Fresnel car paint + sky cubemap, wet asphalt normals, Visual Treatment bloom & sepia.",
      "Cat mobil Fresnel SM2.0/3.0 + cubemap langit, normal aspal basah, bloom & sepia Visual Treatment.",
      u8"Френелевская окраска авто SM2.0/3.0 + кубмапа, мокрый асфальт, bloom и сепия Visual Treatment.",
      u8"SM2.0/3.0 菲涅尔车漆与天空立方体贴图、湿润路面法线及 Visual Treatment 泛光后处理。",
      u8"طلاء سيارة فرينل SM2.0/3.0 مع خريطة سماء، إسفلت رطب، وتوهج Visual Treatment." },

    // STR_GAME_NAME_DX11
    { "Naruto Storm 3 Full Burst [CyberConnect2 NUCC]",
      "Naruto Storm 3 Full Burst [CyberConnect2 NUCC]",
      "Naruto Storm 3 Full Burst [CyberConnect2 NUCC]",
      "Naruto Storm 3 Full Burst [CyberConnect2 NUCC]",
      "Naruto Storm 3 Full Burst [CyberConnect2 NUCC]" },

    // STR_GAME_DESC_DX11
    { "2D cel-ramp LUT toon shading, inverted-hull outline extrusion, PCF shadows & Rasengan chakra VFX.",
      "Cel-shading LUT 2D, outline inverted-hull, bayangan PCF & efek cakra Rasengan.",
      u8"2D cel-LUT шейдинг, инвертированный контур обводки, тени PCF и эффекты чакры.",
      u8"2D 卡通色阶查表着色、反向壳描边、PCF 阴影与螺旋丸查克拉特效。",
      u8"تظليل كرتوني 2D LUT، حدود هيكل معكوس، ظلال PCF ومؤثرات تشاكرا." },

    // STR_GAME_NAME_DX12
    { "AAA GPU-Driven Deferred PBR Engine",
      "Engine AAA GPU-Driven Deferred PBR",
      u8"AAA GPU-Driven Deferred PBR движок",
      u8"现代 AAA GPU 驱动延迟 PBR 引擎",
      u8"محرك AAA PBR المؤجل المقاد بوحدة الرسوميات" },

    // STR_GAME_DESC_DX12
    { "Compute frustum cull -> ExecuteIndirect, bindless SM6.5 fallback, MRT G-Buffer GGX PBR & ACES.",
      "Compute frustum cull -> ExecuteIndirect, fallback bindless SM6.5, MRT G-Buffer GGX PBR & ACES.",
      u8"Compute отсечение -> ExecuteIndirect, MRT G-Buffer GGX PBR, Enhanced Barriers и ACES.",
      u8"计算剔除 -> ExecuteIndirect、MRT G-Buffer GGX PBR、动态资源与 ACES 色调映射。",
      u8"حساب الإخفاء -> ExecuteIndirect مع MRT G-Buffer GGX PBR و ACES." },

    // STR_GAME_NAME_GL
    { "DOOM (2016) [id Tech 6 AZDO]",
      "DOOM (2016) [id Tech 6 AZDO]",
      "DOOM (2016) [id Tech 6 AZDO]",
      "DOOM (2016) [id Tech 6 AZDO]",
      "DOOM (2016) [id Tech 6 AZDO]" },

    // STR_GAME_DESC_GL
    { "AZDO Direct State Access, persistent coherent map + glFenceSync, MultiDrawIndirect & MegaTexture PBR.",
      "AZDO Direct State Access, persistent coherent map + glFenceSync, MultiDrawIndirect & MegaTexture PBR.",
      u8"AZDO DSA, постоянный маппинг буфера + glFenceSync, MultiDrawIndirect и MegaTexture PBR.",
      u8"AZDO 直接状态访问、持久一致性映射 + glFenceSync、多重间接绘制与 MegaTexture PBR。",
      u8"وصول مباشر للحالة AZDO ورسم متعدد غير مباشر مع MegaTexture PBR." },

    // STR_GAME_NAME_VK
    { "DOOM Eternal [id Tech 7]",
      "DOOM Eternal [id Tech 7]",
      "DOOM Eternal [id Tech 7]",
      "DOOM Eternal [id Tech 7]",
      "DOOM Eternal [id Tech 7]" },

    // STR_GAME_DESC_VK
    { "Compute culling, Timeline Semaphores, descriptor indexing / Dynamic Rendering, Clustered Forward PBR.",
      "Compute culling, Timeline Semaphore, descriptor indexing / Dynamic Rendering, Clustered Forward PBR.",
      u8"Compute culling, Timeline семафоры, descriptor indexing, Dynamic Rendering и Clustered PBR.",
      u8"计算剔除、时间线信号量、描述符索引、动态渲染与 Clustered Forward PBR。",
      u8"إخفاء حسابي، إشارات زمنية، فهرسة الواصفات، عرض ديناميكي و PBR عنقودي." },

    // STR_STATUS_READY
    { "Ready. Click 'Run Game Suite' to execute the full game rendering & BCn test.",
      "Siap. Klik 'Jalankan Suite Game' untuk menjalankan pengujian game penuh & BCn.",
      u8"Готово. Нажмите «Запустить тест игры» для полной проверки конвейера и BCn.",
      u8"就绪。点击“运行游戏测试套件”执行完整游戏管线与 BCn 验证。",
      u8"جاهز. انقر فوق 'تشغيل حزمة اللعبة' لبدء اختبار المحرك الكامل و BCn." },

    // STR_STATUS_ALL_PASSED
    { "Game suite passed! All pipeline shaders and BCn formats rendered accurately.",
      "Suite game lulus! Semua shader pipeline dan format BCn terender akurat.",
      u8"Игровой тест пройден! Все шейдеры и форматы BCn отображены корректно.",
      u8"游戏测试套件通过！所有着色器阶段与 BCn 纹理渲染准确。",
      u8"نجحت حزمة اللعبة! تم عرض جميع المراحل وتنسيقات BCn بدقة." },

    // STR_STATUS_FAILURES
    { "Issues detected. Check failed game passes or BCn accuracy deltas below.",
      "Masalah terdeteksi. Periksa tahap game atau selisih akurasi BCn di bawah.",
      u8"Обнаружены ошибки. Проверьте проблемные проходы и отклонения BCn ниже.",
      u8"检测到问题。请在下方查看失败的游戏阶段或 BCn 精度偏差。",
      u8"تم اكتشاف أخطاء. راجع مراحل اللعبة أو انحرافات BCn أدناه." },

    // STR_STATUS_UNAVAILABLE
    { "API unavailable on this system.",
      "API tidak tersedia di sistem ini.",
      u8"API недоступен в этой системе.",
      u8"API 在此系统上不可用。",
      u8"واجهة API غير متوفرة على هذا النظام." },

    // STR_STATUS_RUNNING
    { "Running real-game rendering suite...",
      "Menjalankan suite rendering game nyata...",
      u8"Выполняется игровой тестовый конвейер...",
      u8"正在运行真实游戏渲染套件...",
      u8"جارٍ تشغيل حزمة محرك اللعبة..." },

    // STR_CARD_ALL_PASSED_TITLE
    { "Pass / Game Pipeline Verified",
      "Lulus / Pipeline Game Terverifikasi",
      u8"Пройдено / Игровой конвейер подтвержден",
      u8"通过 / 游戏管线已验证",
      u8"نجح / تم التحقق من مسار اللعبة" },

    // STR_CARD_ALL_PASSED_SUB
    { "All game shader stages, features, and BC1-BC7 materials matched RGBA8 reference.",
      "Semua tahap shader game, fitur, dan material BC1-BC7 sesuai referensi RGBA8.",
      u8"Все игровые шейдеры и текстуры BC1-BC7 совпали с эталоном RGBA8.",
      u8"所有游戏着色器阶段、特性与 BC1-BC7 材质均与 RGBA8 参考帧匹配。",
      u8"تطابقت جميع مراحل التظليل وخامات BC1-BC7 مع المرجع RGBA8." },

    // STR_CARD_FAIL_TITLE
    { "Game Suite Failures Detected",
      "Kegagalan Suite Game Terdeteksi",
      u8"Обнаружены сбои игрового теста",
      u8"检测到游戏测试失败",
      u8"تم اكتشاف إخفاقات في حزمة اللعبة" },

    // STR_CARD_FAIL_SUB
    { "One or more game passes failed or exceeded accuracy limits. Inspect Details below.",
      "Satu atau lebih tahap game gagal atau melewati batas akurasi. Periksa Detail di bawah.",
      u8"Один или несколько игровых проходов завершились с ошибкой.",
      u8"一个或多个游戏阶段失败或超出精度限制。请在下方查看详情。",
      u8"فشلت مرحلة أو أكثر أو تجاوزت حدود الدقة. تحقق من التفاصيل أدناه." },

    // STR_CARD_READY_TITLE
    { "Not Run Yet",
      "Belum Dijalankan",
      u8"Еще не запускалось",
      u8"尚未运行",
      u8"لم يتم التشغيل بعد" },

    // STR_CARD_READY_SUB
    { "Click 'Run Game Suite' to render the live game scene and validate BC1-BC7 vs RGBA8.",
      "Klik 'Jalankan Suite Game' untuk merender adegan game dan memvalidasi BC1-BC7 vs RGBA8.",
      u8"Нажмите «Запустить тест игры» для рендера сцены и сравнения BC1-BC7 с RGBA8.",
      u8"点击“运行游戏测试套件”以渲染游戏场景并对比 BC1-BC7 与 RGBA8。",
      u8"انقر فوق 'تشغيل حزمة اللعبة' لعرض المشهد والتحقق من BC1-BC7 مقابل RGBA8." },

    // STR_CARD_UNAVAIL_TITLE
    { "Device Unavailable",
      "Perangkat Tidak Tersedia",
      u8"Устройство недоступно",
      u8"设备不可用",
      u8"الجهاز غير متوفر" },

    // STR_CARD_UNAVAIL_SUB
    { "Hardware graphics context could not be initialized for this API.",
      "Konteks grafis perangkat keras tidak dapat diinisialisasi untuk API ini.",
      u8"Не удалось инициализировать аппаратный контекст для этого API.",
      u8"无法为此 API 初始化硬件图形上下文。",
      u8"تعذر تهيئة سياق الرسوميات لهذه الواجهة." },

    // STR_CARD_RUNNING_TITLE
    { "Running Real-Game Suite...",
      "Menjalankan Suite Game Nyata...",
      u8"Выполняется игровой тест...",
      u8"正在运行游戏套件...",
      u8"جارٍ تشغيل حزمة اللعبة..." },

    // STR_CARD_STALL_TITLE
    { "Possible Hang / Stall Detected",
      "Terdeteksi Macet / Stall",
      u8"Обнаружено зависание / пауза",
      u8"检测到可能卡死 / 停顿",
      u8"تم اكتشاف توقف أو تعليق محتمل" },

    // STR_BTN_RUN_GAME_SUITE
    { "Run Game Suite",
      "Jalankan Suite Game",
      u8"Запустить тест игры",
      u8"运行游戏测试套件",
      u8"تشغيل حزمة اللعبة" },

    // STR_BTN_RUN_ALL_SUITES
    { "Run All Game Suites",
      "Jalankan Semua Suite Game",
      u8"Запустить все игровые тесты",
      u8"运行全部游戏套件",
      u8"تشغيل كافة حزم الألعاب" },

    // STR_BTN_TECH_DETAILS_SHOW
    { "+ Technical Details",
      "+ Detail Teknis",
      u8"+ Технические детали",
      u8"+ 技术细节",
      u8"+ التفاصيل التقنية" },

    // STR_BTN_TECH_DETAILS_HIDE
    { "- Hide Details",
      "- Sembunyikan Detail",
      u8"- Скрыть детали",
      u8"- 隐藏细节",
      u8"- إخفاء التفاصيل" },

    // STR_BTN_ADV_OPTIONS_SHOW
    { "+ Advanced Options",
      "+ Opsi Lanjutan",
      u8"+ Дополнительные опции",
      u8"+ 高级选项",
      u8"+ خيارات متقدمة" },

    // STR_BTN_ADV_OPTIONS_HIDE
    { "- Hide Advanced",
      "- Sembunyikan Opsi",
      u8"- Скрыть опции",
      u8"- 隐藏高级选项",
      u8"- إخفاء الخيارات" },

    // STR_BTN_COPY_CAPS
    { "Copy Caps", "Salin Caps", u8"Копировать Caps", u8"复制 Caps", u8"نسخ Caps" },

    // STR_BTN_SAVE_REPORT
    { "Save Report", "Simpan Laporan", u8"Сохранить отчет", u8"保存报告", u8"حفظ التقرير" },

    // STR_BTN_CONSOLE
    { "< Console", "< Konsol", u8"< Консоль", u8"< 控制台", u8"< لوحة التحكم" },

    // STR_LBL_GPU
    { "Detected GPU", "GPU Terdeteksi", u8"Обнаруженный GPU", u8"检测到的 GPU", u8"وحدة الرسوميات" },

    // STR_LBL_DRIVER
    { "Driver", "Driver", u8"Драйвер", u8"驱动程序", u8"برنامج التشغيل" },

    // STR_LBL_VRAM
    { "VRAM", "VRAM", u8"Видеопамять", u8"显存", u8"ذاكرة الفيديو" },

    // STR_LBL_RES
    { "Texture Resolution", "Resolusi Tekstur", u8"Разрешение текстур", u8"纹理分辨率", u8"دقة النسيج" },

    // STR_CHK_FORCE_BC
    { "Force BC (bypass caps)", "Paksa BC (lewati caps)", u8"Принудительно BC (без caps)", u8"强制 BC (跳过 caps)", u8"فرض BC (تجاوز caps)" },

    // STR_CHK_DUMP_PNG
    { "Dump PNG on fail", "Simpan PNG saat gagal", u8"Сохранять PNG при сбое", u8"失败时保存 PNG", u8"تفريغ PNG عند الفشل" },

    // STR_CHK_CLEAN_CACHE
    { "Clean shader cache (no disk PSO/shader reuse)",
      "Bersihkan cache shader (tanpa reuse PSO disk)",
      u8"Чистый кэш шейдеров (без кэша на диске)",
      u8"清除着色器缓存（禁用磁盘缓存）",
      u8"تنظيف ذاكرة المظللات المؤقتة" },

    // STR_TBL_GAME_PASS
    { "Game Pass / Format", "Tahap Game / Format", u8"Игровой проход", u8"游戏阶段 / 格式", u8"مرحلة اللعبة / التنسيق" },

    // STR_TBL_STATUS
    { "Status", "Status", u8"Статус", u8"状态", u8"الحالة" },

    // STR_TBL_MS
    { "Time (ms)", "Waktu (ms)", u8"Время (мс)", u8"耗时 (ms)", u8"الوقت (مللي ثانية)" },

    // STR_TBL_DELTA
    { "Max Delta", "Delta Maks", u8"Макс Delta", u8"最大偏移", u8"أقصى فرق" },

    // STR_TBL_LIMIT
    { "Limit / Note", "Batas / Catatan", u8"Лимит / Прим.", u8"限值 / 备注", u8"الحد / ملاحظة" },

    // STR_TBL_PROGRESS
    { "Progress", "Kemajuan", u8"Прогресс", u8"进度", u8"التقدم" },

    // STR_STAT_PASS
    { "PASS", "LULUS", u8"УСПЕХ", u8"通过", u8"نجح" },

    // STR_STAT_FAIL
    { "FAIL", "GAGAL", u8"СБОЙ", u8"失败", u8"فشل" },

    // STR_STAT_SKIP
    { "SKIP", "LEWAT", u8"ПРОПУСК", u8"跳过", u8"تخطي" },

    // STR_STAT_UNAVAIL
    { "UNAVAIL", "TIDAK ADA", u8"НЕДОСТ", u8"不可用", u8"غير متاح" },

    // STR_STAT_NA
    { "N/A", "N/A", "N/A", "N/A", "N/A" },

    // STR_STAT_READY
    { "READY", "SIAP", u8"ГОТОВ", u8"就绪", u8"جاهز" },

    // STR_STAT_TESTING
    { "TESTING", "MENGUJI", u8"ТЕСТ", u8"测试中", u8"فحص" },

    // STR_STAT_STALL
    { "STALLED", "MACET", u8"ЗАВИС", u8"停顿", u8"متوقف" },

    // STR_OVERVIEW_TITLE
    { "Hardware & Native API Overview",
      "Ringkasan Perangkat Keras & API Native",
      u8"Обзор оборудования и API",
      u8"硬件与原生 API 概览",
      u8"نظرة عامة على العتاد والواجهات" },

    // STR_OVERVIEW_SUB
    { "Live Vulkan & OpenGL diagnostics. Click 'Run All Game Suites' or pick an API tab to run its game pipeline.",
      "Diagnostik langsung Vulkan & OpenGL. Klik 'Jalankan Semua Suite Game' atau pilih tab API.",
      u8"Диагностика Vulkan и OpenGL. Запустите все игровые тесты или выберите нужный API.",
      u8"实时 Vulkan 与 OpenGL 诊断。点击“运行全部游戏套件”或选择具体 API 标签页。",
      u8"تشخيص مباشر لـ Vulkan و OpenGL. شغّل كافة الحزم أو اختر تبويب API." },

    // STR_OVERVIEW_VK_CARD
    { "Vulkan Info (DOOM Eternal)", "Info Vulkan (DOOM Eternal)", u8"Инфо Vulkan (DOOM Eternal)", u8"Vulkan 信息 (DOOM Eternal)", u8"معلومات Vulkan (DOOM Eternal)" },

    // STR_OVERVIEW_GL_CARD
    { "OpenGL Info (DOOM 2016 AZDO)", "Info OpenGL (DOOM 2016 AZDO)", u8"Инфо OpenGL (DOOM 2016 AZDO)", u8"OpenGL 信息 (DOOM 2016 AZDO)", u8"معلومات OpenGL (DOOM 2016 AZDO)" },

    // STR_OVERVIEW_COPY_INFO
    { "Copy Vulkan & OpenGL Info", "Salin Info Vulkan & OpenGL", u8"Копировать Vulkan и OpenGL", u8"复制 Vulkan 与 OpenGL 信息", u8"نسخ معلومات Vulkan و OpenGL" },

    // STR_OVERVIEW_STATUS_READY
    { "Overview: Vulkan & OpenGL probed. Ready to launch real-game suites.",
      "Ringkasan: Vulkan & OpenGL diperiksa. Siap menjalankan suite game nyata.",
      u8"Обзор: Vulkan и OpenGL проверены. Готово к запуску.",
      u8"概览: Vulkan 与 OpenGL 已探测。可运行游戏套件。",
      u8"نظرة عامة: تم فحص Vulkan و OpenGL وجاهز للتشغيل." },

    // STR_OVERVIEW_BTN_REFRESH
    { "Refresh Probe", "Segarkan Probe", u8"Обновить", u8"刷新探测", u8"تحديث الفحص" },

    // STR_BTN_EXIT
    { "Exit", "Keluar", u8"Выход", u8"退出", u8"خروج" },

    // STR_RUNALL_SUMMARY_TITLE
    { "All Game Suites Summary",
      "Ringkasan Semua Suite Game",
      u8"Итоги всех игровых тестов",
      u8"全部游戏套件摘要",
      u8"ملخص كافة حزم الألعاب" }
};

const char* Tr(StringId id, UiLanguage lang) {
    if (id < 0 || id >= STR_STRING_COUNT) return "";
    int l = (lang >= 0 && lang < LANG_COUNT) ? lang : LANG_EN;
    const char* s = kTranslations[id][l];
    if (!s || s[0] == '\0') {
        s = kTranslations[id][LANG_EN];
    }
    return s ? s : "";
}

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int count = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (count <= 1) return L"";
    std::wstring wide(count - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &wide[0], count);
    return wide;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int count = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (count <= 1) return "";
    std::string utf8(count - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, &utf8[0], count, nullptr, nullptr);
    return utf8;
}

std::wstring TrW(StringId id, UiLanguage lang) {
    return Utf8ToWide(Tr(id, lang));
}
#endif

} // namespace bcn
