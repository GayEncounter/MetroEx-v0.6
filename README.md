# MetroEx-v0.6
MetroEX Studio — 4A Engine (Metro 2033/LL Redux, Exodus) asset explorer &amp; batch exporter: 3D DX11 viewer, FBX/OBJ, PBR textures, animations/FaceFX &amp; audio. | Проводник и экспортер ресурсов игр серии Metro: 3D-просмотрщик DX11, многопоточный экспорт FBX/OBJ, PBR-текстур, анимаций, FaceFX и звука.

## Русский

**MetroEX Studio** — программа для просмотра, распаковки и массового экспорта ресурсов из игр на движке **4A Engine** (*Metro 2033 Redux*, *Metro: Last Light Redux*).

Является глубоко переработанным форком оригинального MetroEX. Основной упор сделан на стабильный пакетный экспорт в **Blender (4.x / 5.x)**, **Unreal Engine** и другие 3D-редакторы без ручной доработки материалов, масштаба и анимаций.

### Что умеет программа

- **Проводник и архивы (`.vfx`)**
  - Открытие всей папки игры (`content.vfx`) или отдельного `.vfx`-архива.
  - Быстрый поиск по файлам, просмотр `config.bin`, базы текстур и файлов локализации (`.lng`).
  - Создание и редактирование VFX-архивов, конвертация текстур и локализаций.

- **3D-просмотрщик (DirectX 11)**
  - Просмотр статических и скелетных моделей, уровней детализации (LOD), коллизий и скелета.
  - Сборка модульных аттачей персонажей и оружия прямо во вьюпорте (включая HUD-руки).
  - Плеер скелетных и лицевых анимаций (FaceFX + базовые лицевые слои), пометка `[DELTA]` для аддитивных клипов.
  - Настраиваемое сглаживание (MSAA) и корректное отображение прозрачности, стекла и свечения.

- **Экспорт 3D-моделей (`FBX 7.4` / `OBJ`)**
  - Реальный масштаб `1:1` в метрах (или в сантиметрах по выбору), поддержка UV0/UV1, Vertex AO и локаторов.
  - Полная совместимость с новым встроенным C++ импортером FBX (`wm.fbx_import`) в Blender 4.5+ / 5.x.
  - Автоматический пропуск пустых моделей, содержащих только коллизию (при включённой опции «Исключать коллизию»).
  - Поддержка редких моделей версии 21 из архивов Redux.

- **Анимации и FaceFX**
  - Выгрузка анимаций в файл модели или отдельными FBX-клипами (`<модель>_anims\` или общая папка `_anims_<скелет>\` + `_face\` без дублирования клипов между персонажами).
  - Экспорт лицевой анимации FaceFX вместе с соответствующей озвучкой (`.ogg` / `.wav`).
  - Корректное запекание вспомогательных twist-костей (предплечий и запястий) в кадры FBX.
  - Встроенный патч-оверлей (`patches\m33_legacy_motions\`) для исправления дёрганых legacy-анимаций из Metro 2033.

- **Текстуры и PBR**
  - Автоматическая склейка mip-уровней текстур в максимальное доступное разрешение.
  - Конвертация фирменных 4A bump-карт в стандартный PBR-набор: `Diffuse`, `Normal` (OpenGL или DirectX), `Roughness`, `Specular`, `Height` (`PNG` / `TGA` / `DDS`).
  - Автоматическое разделение RGB и RGBA для текстур, которые одновременно используются на непрозрачных и прозрачных материалах.
  - Многопоточная обработка текстур по всем ядрам CPU и кэширование между подпапками при экспорте целых директорий (уже готовые текстуры копируются вместо повторного перекодирования).

- **Звук**
  - Экспорт аудио (`.vba`) в `.ogg` или `.wav` с настройкой частоты дискретизации, каналов, разрядности, нормализации и обрезки тишины.

- **Многоязычный редактор локализации (`.lng`) — новинка v0.7 Beta**
  - Единая виртуальная таблица сразу на все языки игры (`Key | RU | US | DE | FR | ...`, 27 000+ строк × 10 языков) из VFS, локальной папки или в режиме **Mod Overlay (Diff)** поверх базы игры.
  - Массовый копипаст в формате TSV (500+ строк напрямую из/в Excel, Google Sheets, LibreOffice), дублирование/удаление строк, копирование колонки (`RU → US`), поиск и замена (`Ctrl+H` + Regex), `Undo / Redo` (до 100 шагов) и многострочный инспектор ячейки.
  - Импорт и экспорт открытых исходников (`.tsv`, `.csv` UTF-8 BOM, `.json`, Excel 2003 `.xml`, включая выгрузку только правок мода `Modified + Added`).
  - Предсборочная валидация (дубли/пустые ключи, пропущенные переводы, плейсхолдеры `%s`/`%d`/`$action_*$`, посторонние алфавиты и символы вне базового charmap шрифта) и пакетная сборка выбранных `stable_<lang>.lng` с автоматической частотной пересборкой `mCharsTable`, поддержкой 2-байтовых языков (например, японского `stable_jp.lng`) и бэкапами.

- **Скорость, контроль и диагностика**
  - Многопоточный экспорт текстур и OBJ + изолированные FBX-воркеры для массовой выгрузки моделей и сотен анимаций с быстрой отменой операции.
  - Терминал прогресса с раздельными этапами (`Подготовка` → `Геометрия` → `Текстуры / PBR` → `Готово`) и честным счётчиком процентов.
  - В конце экспорта выводится сводка **`[AUDIT]`** со списком всех ошибок, пропущенных моделей и отсутствующих в архиве игры текстур с объяснением причины.
  - Автоматический журнал `logs\session_*.log` — при запуске фиксирует версию ОС, CPU, ОЗУ, видеокарты, версии драйверов, DPI и статус DirectX 11, что упрощает разбор баг-репортов.

### Запуск (Standalone-версия)

Для запуска готовой автономной сборки из `build_standalone\` ничего дополнительно устанавливать не нужно:
- **ОС:** Windows 10 / 11 (x64)
- **Графика:** видеокарта с поддержкой DirectX 11
- **Зависимости:** .NET Framework 4.7.2 (уже встроен в Windows 10/11); библиотеки Visual C++ CRT и `libfbxsdk.dll` включены в папку с программой.

1. Распакуйте папку `build_standalone` в любое удобное место.
2. Запустите `MetroEX.exe`.
3. Нажмите **«Открыть»** и выберите папку с игрой (или отдельный `.vfx`-файл).

> Конфигурация `settings.mex` и папка `logs\` создаются автоматически рядом с `MetroEX.exe`.
> 
### Сборка из исходников

Требуется **Visual Studio 2022** (или Build Tools 2022) с компонентами *Desktop development with C++*, *C++/CLI support* и *.NET Framework 4.7.2 targeting pack*.

```powershell
# Сборка Release|x64
$msbuild = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
$refPath = "$PWD\packages\microsoft.netframework.referenceassemblies.net472\1.0.3\build\.NETFramework\v4.7.2"
& $msbuild .\MetroEX.sln /p:Configuration=Release /p:Platform=x64 "/p:FrameworkPathOverride=$refPath" /m /t:MetroEXControls,MetroEX

# Упаковка автономной версии в .\build_standalone
.\scripts\package_standalone.ps1
```

### Дополнительные режимы и автотесты

- `--open-game "<путь>"` / `--open-vfx "<путь>"` — открыть архив сразу при запуске.
- `--no-mcp` / `--mcp-port <порт>` — управление встроенным локальным MCP-сервером (для автоматизации).
- `--mcp-stdio` — headless-режим MCP поверх stdin/stdout.
- `tests\core\MetroEX.CoreTests.vcxproj` — нативные автотесты ядра (парсинг, анимации, PBR, FBX/OBJ, многопоточность).
- `tests\mcp\audit_exported_statics.py` — скрипт полного аудита выгруженных статических моделей (проверка диска, сверка с VFS и массовый импорт в Blender).

### Благодарности

- Основано на оригинальном проекте **MetroEX** (автор — iOrange).

## English

**MetroEX Studio** is a resource explorer, 3D viewer, and batch exporter for **4A Engine** games (*Metro 2033 Redux*, *Metro: Last Light Redux*, *Metro Exodus*, *Arktika.1*).

It is a heavily reworked fork of the original MetroEX, focused on clean, predictable exports into **Blender (4.x / 5.x)**, **Unreal Engine**, and other 3D tools without manual scale, material, or rig fixes.

### Key Features

- **Archive Explorer (`.vfx`)**
  - Open an entire game directory (`content.vfx`) or a single `.vfx` archive.
  - Fast tree search, built-in inspectors for `config.bin`, texture database, and localization files (`.lng`).
  - Tools to create/modify VFX archives and convert textures or localization tables.

- **DirectX 11 3D Viewport**
  - Inspect static and skeletal models, LODs, collision meshes, and skeletons.
  - Assemble modular character and weapon attachments directly in the viewport (including HUD arms).
  - Animation and facial layer player (FaceFX + base face layers), with clear `[DELTA]` indicators on additive clips.
  - Configurable MSAA and accurate preview of alpha-tested, glass, and emissive shaders.

- **3D Model Export (`FBX 7.4` / `OBJ`)**
  - True `1:1` meter scale (or centimeters), UV0/UV1, Vertex AO, and locators.
  - Tested against Blender 4.5+ / 5.x native C++ FBX importer (`wm.fbx_import`).
  - Automatically skips collision-only models (0 visual meshes) when *Exclude collision* is enabled instead of writing empty files.
  - Supports legacy version-21 static models present in Redux archives.

- **Animations & FaceFX**
  - Export clips embedded in the model FBX or as separate clip files (`<model>_anims\` or deduplicated shared `_anims_<skeleton>\` + `_face\` libraries).
  - Export FaceFX facial animations alongside their matching voice audio (`.ogg` / `.wav`).
  - Bakes driven twist bones cleanly into FBX animation frames.
  - Built-in patch overlay (`patches\m33_legacy_motions\`) that repairs jittery legacy Metro 2033 animations.

- **Textures & PBR Conversion**
  - Automatically stitches split mip tiers into the highest available resolution.
  - Unpacks 4A packed bump maps into standard PBR textures: `Diffuse`, `Normal` (OpenGL or DirectX), `Roughness`, `Specular`, and `Height` (`PNG` / `TGA` / `DDS`).
  - Automatically splits RGB and RGBA diffuse outputs when a texture is shared between opaque and transparent materials.
  - Multi-threaded texture pipeline across all CPU cores with cross-folder cache reuse during folder exports (already-encoded textures are copied instead of re-encoded).

- **Audio**
  - Export `.vba` audio to `.ogg` or `.wav` with sample rate, channel, bit depth, normalization, and silence-trim options.

- **Multi-Language Localization Editor (`.lng`) — new in v0.7 Beta**
  - Unified virtual grid editing all game languages side-by-side (`Key | RU | US | DE | FR | ...`, 27,000+ rows × 10 languages) from VFS, a local folder, or **Mod Overlay (Diff)** on top of the base game.
  - Excel / Google Sheets-compatible multi-row TSV copy/paste (500+ rows at once), row insert/duplicate/delete, copy column (`RU → US`), Find & Replace (`Ctrl+H` + Regex), 100-step `Undo / Redo`, and a multiline cell inspector.
  - Source-first import/export (`.tsv`, UTF-8 BOM `.csv`, `.json`, Excel 2003 `.xml`, plus diff-only export of `Modified + Added` rows).
  - Pre-build validator (duplicate/empty keys, missing translations, broken `%s`/`%d`/`$action_*$` placeholders, foreign scripts, and glyph charmap risks) and 1-click batch compilation of `stable_<lang>.lng` with automatic frequency-sorted `mCharsTable` rebuild, fixed 2-byte encoding (e.g., Japanese `stable_jp.lng`), and overwrite backups.

- **Performance & Diagnostics**
  - Multi-threaded texture/OBJ processing plus isolated FBX worker processes for fast batch model and animation export with responsive cancellation.
  - Progress terminal with separate stages (`Preparing` → `Geometry` → `Textures / PBR` → `Done`) and accurate per-stage progress.
  - End-of-export **`[AUDIT]`** summary listing any errors, skipped models, and textures missing from the game archive with exact reasons.
  - Automatic `logs\session_*.log` capturing OS build, CPU, RAM, GPUs, driver versions, DPI, and DirectX 11 initialization details for troubleshooting.

### Quick Start (Standalone)

No extra runtime installers are needed for the `build_standalone\` package:
- **OS:** Windows 10 / 11 (x64)
- **Graphics:** DirectX 11 capable GPU
- **Runtime:** .NET Framework 4.7.2 (built into Windows 10/11); Visual C++ CRT DLLs and `libfbxsdk.dll` are bundled directly in the folder.

1. Extract `build_standalone` anywhere on your drive.
2. Run `MetroEX.exe`.
3. Click **Open** and pick your game folder (or a single `.vfx` archive).

> `settings.mex` and `logs\` are created automatically next to `MetroEX.exe`.

### Building from Source

Requires **Visual Studio 2022** (or Build Tools 2022) with *Desktop development with C++*, *C++/CLI support*, and *.NET Framework 4.7.2 targeting pack*.

```powershell
# Build Release|x64
$msbuild = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
$refPath = "$PWD\packages\microsoft.netframework.referenceassemblies.net472\1.0.3\build\.NETFramework\v4.7.2"
& $msbuild .\MetroEX.sln /p:Configuration=Release /p:Platform=x64 "/p:FrameworkPathOverride=$refPath" /m /t:MetroEXControls,MetroEX

# Package standalone release into .\build_standalone
.\scripts\package_standalone.ps1
```

### CLI Options & Automated Tests

- `--open-game "<path>"` / `--open-vfx "<path>"` — open a game folder or archive on startup.
- `--no-mcp` / `--mcp-port <port>` — control the built-in local MCP automation server.
- `--mcp-stdio` — run headless MCP server over stdin/stdout.
- `tests\core\MetroEX.CoreTests.vcxproj` — native C++ test suite (formats, animations, PBR, FBX/OBJ, multi-threading).
- `tests\mcp\audit_exported_statics.py` — automated auditor for exported static folders (disk validation, VFS completeness check, and parallel Blender import verification).

### Credits

- Based on the original **MetroEX** project by iOrange.
