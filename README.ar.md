<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-light.svg?v=2">
    <img src="assets/logo.svg?v=2" width="120" height="120" alt="شعار BCnBench">
  </picture>
</p>

# BCnBench

[![Build](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml/badge.svg)](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml)

[English](README.md) · [Bahasa Indonesia](README.id.md) · [中文](README.zh.md) · **العربية** · [Русский](README.ru.md)

حزمة معايير وقياس أصلية لضغط نسيج BCn‏ (BC1 وBC2 وBC3 وBC4 وBC5 وBC6H وBC7) على Windows‏ (Direct3D 9 و11 و12، ‏x64 وx32) وLinux‏ (OpenGL/GLX، ‏x64).

يفتح كلا إصداري سطح المكتب في وحدة تحكم مشغّل خاملة عند حمل ثلاثي الأبعاد 0%. ويستخدم مشغّل Windows عناصر تحكم Win32 فاتحة كلاسيكية ومنفذ عرض ثلاثي الأبعاد فرعي مؤجل، لذا يبدأ بنظافة على إصدارات Windows القديمة وتحت Wine، بما في ذلك حاويات Winlator وDXVK، دون أي تعارض في سلسلة المبادلة عند بدء التشغيل.

## لقطات الشاشة

| Launcher | Classic Cube |
|---|---|
| ![مشغّل BCnBench، علامة Direct3D 11](assets/screenshots/launcher-dx11.jpg) | ![قياس Classic Cube بنسيج BC1](assets/screenshots/benchmark-classic-cube.jpg) |

![قياس Temple Courtyard بنسيج BC1](assets/screenshots/benchmark-temple-courtyard.jpg)

مشهد Temple Courtyard‏ (Direct3D 11، نسيج BC1).

## ما يفعله

- **التحقق:** يرفع نسج BCn ويقرأها مرة أخرى من GPU ويقارنها بمرجع CPU باستخدام عتبات خطأ لكل صيغة.
- **التشخيص:** يبلّغ عن أقنعة قدرات لكل صيغة في DX9 وDX11 وDX12، مع زر Copy Caps يضعها في الحافظة.
- **القياس:** منفذ عرض إجهاد ثلاثي الأبعاد تفاعلي مع مسح صيغ تلقائي وتقارير FPS.

## الميزات

- ملف تنفيذي واحد لكل معمارية على Windows‏ (`BCnBench_x64.exe` و`BCnBench_x32.exe`) يغطي DX9 وDX11 وDX12. بدّل مباشرة من القائمة المنسدلة في المشغّل أو باستخدام `--api=dx9|dx11|dx12` في سطر الأوامر. تُحمَّل `d3d9.dll` و`d3d12.dll` عند التشغيل، لذا يعمل الملف الثنائي حتى على الأنظمة التي لا يوجد فيها DX12.
- تُؤجَّل سلاسل المبادلة حتى تنقر على Run 3D Benchmark، وتُفكك بالكامل عند العودة إلى وحدة التحكم.
- فحوص قراءة كمية عبر DX9 وDX11 وDX12. تصل أسطر DIAG إلى ملفات النتائج حتى عندما يفشل إعداد التظليل أو الجهاز مبكرًا.
- يتجاوز Force BC تخطيات القدرة لاختبار دعم برنامج التشغيل المخفي. ما تزال الصفوف المفروضة الفاشلة تُحتسب فشلًا.
- دقة هدف التصيير صريحة: `auto` أو `f32` أو `f16` أو `b8`. يُرفض الاختيار الصريح الذي لا يستطيع الجهاز تلبيته (`rt_format_unsupported`) بدل التراجع الصامت.
- عند الفشل، يمكن تفريغ أزواج PNG بلا فقد للـ GPU والمرجع إلى `BCnBench_Dumps/` للفحص.
- العتبات واعية بـ ASTC: ‏BC4/BC5 UNORM بقيمة 0.02، وBC4/BC5 SNORM بقيمة 0.04، وأحجام حواف BC1 الفردية غير المحاذاة لـ 4px بقيمة 0.03.
- يستخدم إصدار Linux‏ X11 وOpenGL/GLX فقط (`libX11` و`libGL`)، دون تبعيات أدوات.
- يشغّل GitHub Actions حزمة اختبارات مضيف C++ ويبني Windows ‏x64/x32 وLinux ‏x64 عند كل دفع.
- تتضمن المرحلة 9e من DX12 جزءًا اختياريًا لمكتبة الأنابيب (خيار متقدم **مكتبة الأنابيب (المرحلة 9e)**، معطل افتراضيًا؛ ‏`--dx12-pipelib` في CLI). يتسبب تنفيذ vkd3d-proton في تعطل العملية على مكدس Wine + Mali/PanVK، لذا لا يعمل إلا عند التفعيل الصريح — ويطلب تبديل هذا الخيار تأكيدًا دائمًا أولًا. ما تزال الحالة تنجح بدونه عبر بديل الإنشاء المباشر.

## ملفات الإخراج

| الملف | المحتوى |
|---|---|
| `BCnBench_<API>_<arch>_RESULT.txt` | نتائج التحقق (`<API>` هو DX9 أو DX11 أو DX12؛ و`<arch>` هو x64 أو x32) |
| `BCnBench_<API>_<arch>_Report.txt` | تقرير العتاد وFPS من القياس |
| `BCnBench_<API>_<arch>_Caps.txt` | أقنعة القدرة لكل صيغة |
| `BCnBench_Linux_Report.txt` | تقرير قياس Linux |

## البدء السريع

1. نزّل أحدث بناء من [Releases](https://github.com/danzfadlullah/BCnBench/releases) (كل دفع إلى main ينشر فيه ثنائيات البناء)، أو ابنِ من المصدر أدناه.
2. شغّل `BCnBench_x64.exe` أو `BCnBench_x32.exe` أو `./BCnBench_linux_x64`.
3. اختر Graphics API وTexture Resolution وRender Target. ضع علامة على Force BC أو Dump PNG on fail عند الحاجة.
4. شغّل Run Verification لفحوص القراءة، أو Copy Caps لأخذ أقنعة القدرة، أو Run 3D Benchmark لمنفذ العرض التفاعلي.

مفاتيح القياس: ‏`1` حتى `5` تبدّل صيغة النسيج النشطة بعد اكتمال المسح (RGBA8 وBC1 وBC3 وBC5 وBC7)، و`B` يعيد تشغيل المسح التلقائي، و`S` يحفظ تقرير العتاد/FPS، و`Esc` (أو زر `< Console`) يفكك سلسلة المبادلة ويعود إلى المشغّل.

## واجهة أوامر التحقق

```bat
:: تحقق كامل (Direct3D 11 افتراضيًا)
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: فرض دعم BC المخفي، وهدف تصيير f16، وتفريغ PNG عند الفشل
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: فحص بصري سريع دون قراءة
BCnBench_x64.exe --quick --api=dx12

:: صيغ محددة فقط
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: وسم تشغيل تشخيصي قديم
BCnBench_x64.exe --full --legacy --api=dx9
```

رموز الخروج:

- `0`: نجاح كل فحص مُنفَّذ
- `1`: فشل فحص واحد على الأقل (`ok=0`)، بما في ذلك صفوف `--force-bc` الفاشلة
- `2`: تم تخطي فحص مطلوب، أو رُفض `--rt=...` الصريح (`rt_format_unsupported`)، أو كانت الحجج غير صالحة

ملاحظات لكل API:

- يقسّم DX9 تظليلات التحقق إلى مسارات `VS` و`PS2D` و`PS3D` اختياري (`ps_3_0`) حتى تتجنب تشغيلات BC1 حتى BC5 ثنائية الأبعاد قيود أخذ العيّنات ثلاثية الأبعاد. تُبلَّغ BC6H وBC7 وSNORM BCn و`Texture2DArray` والعروض المزدوجة TYPELESS بصيغة `N/A (DX9)` مع `skipped=1` (غير مطلوب).
- يبلّغ DX11 وDX12 عن `BC1_RGB`‏ (`*_maps_bc1_to_rgba`) و`BC3_subrect`‏ (`*_no_subrect_update`) كتخطيات غير مطلوبة.
- تتخطى المرحلة 9e من DX12 (`sim_phase9_pso_cache_burst`) جزء `ID3D12PipelineLibrary` ما لم يُمرَّر ‏`--dx12-pipelib` (أو يُعلَّم الخيار المتقدم **مكتبة الأنابيب**)، لأن ذلك الجزء يسبب تعطل vkd3d-proton على المكدسات المتأثرة. توضح أسطر `# phase9e ...` التوجيهية في ملف RESULT أي خطوة اكتملت.

## البناء من المصدر

Linux: يبني الملف الثنائي Linux ‏x64 إضافة إلى تنفيذه Windows ‏x64 وx32 عبر MinGW-w64.

```bash
sudo apt-get install -y libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev

npm run test:native   # اختبارات مضيف C++ (-Wall -Wextra -Werror)
npm run build:native  # ‏BCnBench_linux_x64 وتنفيذات Windows، في public/
```

Windows باستخدام MinGW-w64 ‏(MSYS2 MINGW64 لـ x64 وMINGW32 لـ x32):

```bash
g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

Windows باستخدام MSVC ‏(Developer Command Prompt):

```bat
cl /O2 /EHsc /std=c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
```

## بُني بمساعدة الذكاء الاصطناعي

بُني BCnBench بمساعدة كبيرة من الذكاء الاصطناعي: كتب وكيل برمجة بالذكاء الاصطناعي (عائلة Muse، يعمل في OpenCode) جزءًا كبيرًا من كود C++ وأدوات التحقق والتشخيص وهذه الوثائق، بتوجيه من مالك المشروع. حدّد المالك النطاق وراجع التغييرات وتحقق من كل مرحلة على أجهزة Mali-G615 MC2 الحقيقية تحت Bannerlator/Wine قبل الإصدار. قد لا يزال الكود المُولّد بالذكاء الاصطناعي يحتوي على أخطاء — يُرجى الإبلاغ عن أي سلوك غير متوقع.
