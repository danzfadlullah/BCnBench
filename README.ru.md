<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-light.svg?v=2">
    <img src="assets/logo.svg?v=2" width="120" height="120" alt="Логотип BCnBench">
  </picture>
</p>

# BCnBench

[![Build](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml/badge.svg)](https://github.com/danzfadlullah/BCnBench/actions/workflows/build-native.yml)

[English](README.md) · [Bahasa Indonesia](README.id.md) · [中文](README.zh.md) · [العربية](README.ar.md) · **Русский**

Нативный набор бенчмарка и верификации для сжатия текстур BCn (BC1, BC2, BC3, BC4, BC5, BC6H, BC7) в Windows (Direct3D 9, 11 и 12, x64 и x32) и Linux (OpenGL/GLX, x64).

Обе настольные сборки открываются в лаунчере-консоли, которая простаивает при 0% нагрузки 3D. Лаунчер в Windows использует классические светлые элементы управления Win32 и отложенный дочерний вьюпорт 3D, поэтому чисто запускается на старых версиях Windows и под Wine, включая контейнеры Winlator и DXVK, без конфликтов свапчейна при старте.

## Скриншоты

| Launcher | Classic Cube |
|---|---|
| ![Лаунчер BCnBench, вкладка Direct3D 11](assets/screenshots/launcher-dx11.jpg) | ![Бенчмарк Classic Cube с текстурой BC1](assets/screenshots/benchmark-classic-cube.jpg) |

![Бенчмарк Temple Courtyard с текстурой BC1](assets/screenshots/benchmark-temple-courtyard.jpg)

Сцена Temple Courtyard (Direct3D 11, текстура BC1).

## Что умеет

- **Верификация:** загружает текстуры BCn, читает их обратно с ГП и сравнивает с эталоном на CPU по порогам ошибок для каждого формата.
- **Диагностика:** сообщает битовые маски возможностей по форматам для DX9, DX11 и DX12, с кнопкой Copy Caps, которая кладёт их в буфер обмена.
- **Бенчмарк:** интерактивный 3D стресс-вьюпорт с автоматическим проходом по форматам и отчётом FPS.

## Возможности

- Один исполняемый файл Windows на архитектуру (`BCnBench_x64.exe`, `BCnBench_x32.exe`) покрывает DX9, DX11 и DX12. Переключайтесь в выпадающем списке лаунчера или флагом `--api=dx9|dx11|dx12`. `d3d9.dll` и `d3d12.dll` загружаются в рантайме, поэтому бинарь запускается и там, где DX12 не установлен.
- Свапчейны создаются отложенно, только по нажатию Run 3D Benchmark, и полностью уничтожаются при возврате в консоль.
- Количественные проверки readback в DX9, DX11 и DX12. Строки DIAG попадают в файлы результатов, даже если инициализация шейдеров или устройства падает рано.
- Force BC обходит пропуски по возможностям, чтобы проверять скрытую поддержку BC в драйвере. Проваленные форсированные строки всё равно считаются неудачами.
- Точность рендер-таргета задаётся явно: `auto`, `f32`, `f16` или `b8`. Явный выбор, который устройство не может выполнить, отклоняется (`rt_format_unsupported`), а не откатывается молча.
- При неудаче пары PNG ГП и эталона без потерь можно дампить в `BCnBench_Dumps/` для проверки.
- Пороги учитывают ASTC: BC4/BC5 UNORM 0.02, BC4/BC5 SNORM 0.04 и нечётные края BC1 без выравнивания по 4px: 0.03.
- Linux-сборка использует только X11 и OpenGL/GLX (`libX11`, `libGL`), без зависимостей от тулкитов.
- GitHub Actions прогоняет хост-тесты C++ и собирает Windows x64/x32 и Linux x64 при каждом пуше.
- Фаза 9e DX12 содержит необязательный сегмент библиотеки pipeline (расширенный параметр **Библиотека pipeline (фаза 9e)**, по умолчанию отключён; `--dx12-pipelib` в командной строке). Реализация vkd3d-proton приводит к аварийному завершению процесса на стеке Wine + Mali/PanVK, поэтому сегмент запускается только при явном включении — переключение этого параметра всегда сначала запрашивает подтверждение. Тест при этом по-прежнему проходит через прямой запасной путь создания.

## Выходные файлы

| Файл | Содержимое |
|---|---|
| `BCnBench_<API>_<arch>_RESULT.txt` | результаты верификации (`<API>` это DX9, DX11 или DX12; `<arch>` это x64 или x32) |
| `BCnBench_<API>_<arch>_Report.txt` | отчёт о железе и FPS из бенчмарка |
| `BCnBench_<API>_<arch>_Caps.txt` | битовые маски возможностей по форматам |
| `BCnBench_Linux_Report.txt` | отчёт бенчмарка для Linux |

## Быстрый старт

1. Скачайте последнюю сборку из [Releases](https://github.com/danzfadlullah/BCnBench/releases) (каждый пуш в main публикует там бинари сборки) или соберите из исходников ниже.
2. Запустите `BCnBench_x64.exe`, `BCnBench_x32.exe` или `./BCnBench_linux_x64`.
3. Выберите Graphics API, Texture Resolution и Render Target. Отметьте Force BC или Dump PNG on fail, если нужны.
4. Нажмите Run Verification для проверок readback, Copy Caps чтобы забрать маски возможностей, или Run 3D Benchmark для интерактивного вьюпорта.

Клавиши бенчмарка: `1` до `5` переключают активный формат текстуры после прохода (RGBA8, BC1, BC3, BC5, BC7), `B` запускает проход заново, `S` сохраняет отчёт о железе и FPS, а `Esc` (или кнопка `< Console`) уничтожает свапчейн и возвращает в лаунчер.

## Командная строка проверки

```bat
:: Полная верификация (по умолчанию Direct3D 11)
BCnBench_x64.exe --full --api=dx11
BCnBench_x64.exe --full --api=dx9
BCnBench_x64.exe --full --api=dx12

:: Форсированная скрытая поддержка BC, рендер-таргет f16, дамп PNG при неудаче
BCnBench_x64.exe --full --api=dx11 --force-bc --rt=f16 --dump-png

:: Быстрая визуальная проверка без readback
BCnBench_x64.exe --quick --api=dx12

:: Только выбранные форматы
BCnBench_x64.exe --formats=BC1_UNORM,BC7_SRGB --api=dx11

:: Пометить запуск устаревшей диагностики
BCnBench_x64.exe --full --legacy --api=dx9
```

Коды выхода:

- `0`: все выполненные проверки пройдены
- `1`: провалена хотя бы одна проверка (`ok=0`), включая проваленные строки `--force-bc`
- `2`: обязательная проверка пропущена, явный `--rt=...` отклонён (`rt_format_unsupported`), или аргументы недействительны

Заметки по API:

- DX9 разделяет верификационные шейдеры на пути `VS`, `PS2D` и необязательный `PS3D` (`ps_3_0`), чтобы двумерные прогоны BC1 до BC5 не упирались в ограничения 3D-сэмплинга. BC6H, BC7, SNORM BCn, `Texture2DArray` и двойные вьюхи TYPELESS помечаются как `N/A (DX9)` с `skipped=1` (не обязательно).
- DX11 и DX12 помечают `BC1_RGB` (`*_maps_bc1_to_rgba`) и `BC3_subrect` (`*_no_subrect_update`) как необязательные пропуски.
- Фаза 9e DX12 (`sim_phase9_pso_cache_burst`) пропускает сегмент `ID3D12PipelineLibrary`, если не передан `--dx12-pipelib` (или не отмечен расширенный параметр **Библиотека pipeline**), поскольку этот сегмент приводит к краху vkd3d-proton на затронутых стеках. Строки-навигаторы `# phase9e ...` в файле RESULT показывают, какой шаг был завершён.

## Сборка из исходников

Linux: собирает бинарь Linux x64 и исполняемые файлы Windows x64 и x32 через MinGW-w64.

```bash
sudo apt-get install -y libx11-dev libgl1-mesa-dev \
  g++-mingw-w64-x86-64 mingw-w64-x86-64-dev \
  g++-mingw-w64-i686 mingw-w64-i686-dev

npm run test:native   # хост-тесты C++ (-Wall -Wextra -Werror)
npm run build:native  # BCnBench_linux_x64 и Windows exe в public/
```

Windows с MinGW-w64 (оболочка MSYS2 MINGW64 для x64, MINGW32 для x32):

```bash
g++ -O2 -std=c++17 native/*.cpp -o BCnBench_x64.exe -static -static-libgcc -static-libstdc++ -mwindows -ld3d11 -ldxgi -lgdi32 -luser32
```

Windows с MSVC (Developer Command Prompt):

```bat
cl /O2 /EHsc /std=c++17 native\*.cpp /Fe:BCnBench.exe user32.lib gdi32.lib d3d11.lib dxgi.lib /link /SUBSYSTEM:WINDOWS
```

## Создано с помощью ИИ

BCnBench был создан при существенной помощи ИИ: агент программирования на базе ИИ (семейство Muse, работающий в OpenCode) написал значительную часть кода C++, инструменты проверки и диагностики и эту документацию под руководством владельца проекта. Владелец определял объём работ, рассматривал изменения и проверял каждый рубеж на реальном оборудовании Mali-G615 MC2 под Bannerlator/Wine перед выпуском. Код, созданный ИИ, всё ещё может содержать ошибки — сообщайте о любых неправильных действиях привычным способом.
