# Development Setup

Everything needed to build, run and continue developing Aster Office on Linux, macOS and Windows.

## 1. Get the Source

Either unpack the development archive (`Aster-dev-*.zip`) or clone the repository:

```bash
git clone https://github.com/longhai-lanxin-canary/Aster.git
cd Aster
```

The archive already contains the full Git history, so `git log`, branches and commits work immediately.

## 2. One-Command Setup

### Linux / macOS

```bash
bash scripts/setup-dev.sh            # installs dependencies, builds UI + CLI, runs tests
bash scripts/setup-dev.sh --no-ui    # core libraries + asterc + aster-sync only (no Qt needed)
bash scripts/setup-dev.sh --debug    # Debug build (preset: dev)
```

The script detects Debian/Ubuntu, Fedora, Arch and Homebrew, installs only missing packages,
configures CMake through `CMakePresets.json`, builds and runs `ctest`.

### Windows (PowerShell 7+)

```powershell
.\scripts\setup-dev.ps1
.\scripts\setup-dev.ps1 -NoUi
.\scripts\setup-dev.ps1 -QtDir C:\Qt\6.6.0\msvc2019_64
```

Prerequisites: Visual Studio 2022 C++ workload (or clang-cl), CMake >= 3.20, Ninja, and Qt 6 Widgets
for the Writer UI. With `vcpkg` (`VCPKG_ROOT`) the script also picks up FreeType, HarfBuzz, ICU and
OpenSSL for parity with Linux. Without vcpkg, the core libraries, `asterc`, `aster-sync` and all
tests still build: the font stack falls back to `StubFontStack`, and Windows TLS / RFCOMM adapters
fail closed until their native backends land.

## 3. Manual Build (CMake Presets)

| Preset | Contents | Needs Qt |
|---|---|---|
| `dev` | Debug core, CLI, tests | no |
| `release` | Release core, CLI, tests | no |
| `ui` | Release core + Qt Writer shell + tests | yes |

```bash
cmake --preset ui
cmake --build --preset ui --parallel
ctest --test-dir build/ui --output-on-failure
```

Equivalent explicit commands:

```bash
cmake -S . -B build-ui -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DASTER_BUILD_UI=ON -DASTER_BUILD_TESTS=ON -DASTER_BUILD_TOOLS=ON
cmake --build build-ui --parallel
```

### Dependency matrix

| Dependency | Purpose | Linux (apt) | macOS (brew) | Windows |
|---|---|---|---|---|
| CMake >= 3.20, Ninja, C++20 compiler | build | `cmake ninja-build g++` | `cmake ninja` | VS 2022 + CMake + Ninja |
| Qt 6 Widgets | desktop shell | `qt6-base-dev` | `qt@6` | Qt installer / aqtinstall / vcpkg |
| FreeType, HarfBuzz, ICU | unified font stack + layout | `libfreetype-dev libharfbuzz-dev libicu-dev` | `freetype harfbuzz icu4c` | `vcpkg install freetype harfbuzz icu` |
| OpenSSL 3 | `aster-sync` TLS backend (Linux) | `libssl-dev` | `openssl@3` | `vcpkg install openssl` (backend pending) |

The font libraries and OpenSSL are optional at configure time: CMake falls back to stubs instead of
failing, so a fresh machine can always build the core.

## 4. Run

```bash
# Writer UI (opens a blank English document, or pass a .docx)
./build/ui/src/app/aster_shell
./build/ui/src/app/aster_shell path/to/document.docx

# Headless UI test (CI style)
QT_QPA_PLATFORM=offscreen ./build/ui/src/app/aster_gui_writer_test /tmp/out.docx

# Core CLI and sync CLI
./build/ui/tools/asterc/asterc --help
./build/ui/tools/astersync/aster-sync --help
```

## 5. Verify Like CI

```bash
ctest --test-dir build/ui --output-on-failure
bash tools/offline-check/check_network.sh build/ui
python3 tools/compatcheck/stress_100.py --asterc build/ui/tools/asterc/asterc
QT_QPA_PLATFORM=offscreen ./build/ui/src/app/aster_gui_writer_test /tmp/gui.docx
```

Expected: all unit and GUI tests pass, the offline audit reports `CORE` targets with zero network
symbols and zero illegal TLS symbols, and the stress gate reports 100/100 byte-identical
`document.xml`.

## 6. Where to Develop Next

| Area | Entry points |
|---|---|
| Writer editing / UI | `src/edit/include/aster/edit/writer_session.hpp`, `src/app/src/shell/`, `docs/architecture/writer-ui.md` |
| Layout / font stack | `src/layout/include/aster/layout/writer_layout.hpp`, `src/font/src/font_stack_freetype.cpp` |
| docx import / edit / export | `src/format/include/aster/format/docx_{importer,editor,exporter}.hpp` |
| Calc engine (next) | `src/formula/` (formula kernel), new `src/calc/` grid model + xlsx adapter planned |
| Impress engine (next) | new `src/impress/` slide model + pptx adapter planned |
| Local sync | `src/sync/`, `tools/astersync/`, `docs/architecture/lan-transport-skeleton.md` |
| Roadmap and exit criteria | `docs/roadmap.md` |

Hard constraints are enforced by CI and must stay true for every change: zero network/TLS symbols
in CORE targets, no DirectWrite/CoreText, `Dropped == 0` on every import, and warnings-as-errors.

## 7. Troubleshooting

| Symptom | Fix |
|---|---|
| `Qt6 not found` | Set `CMAKE_PREFIX_PATH` to the Qt kit (`C:\Qt\6.x\msvc2019_64`, `$(brew --prefix qt@6)`) or configure with `-DASTER_BUILD_UI=OFF` |
| `统一字体栈: stub` in CMake output | Install FreeType/HarfBuzz/ICU and re-run CMake; check `pkg-config --modversion freetype2 harfbuzz icu-uc` |
| `aster-sync tls-identity` fails | The TLS backend is Linux-only for now; Windows/macOS fail closed by design |
| UI test cannot create a window | Use `QT_QPA_PLATFORM=offscreen` on headless machines |
| `unshare: Operation not permitted` | The offline audit skips namespace checks when the container forbids `unshare -n` |
