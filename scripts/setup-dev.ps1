# Aster Office - development environment setup for Windows (PowerShell 7+)
#
#   .\scripts\setup-dev.ps1                # full build with Qt Writer UI
#   .\scripts\setup-dev.ps1 -NoUi          # core libraries + asterc + aster-sync only
#   .\scripts\setup-dev.ps1 -QtDir C:\Qt\6.6.0\msvc2019_64
#
# Prerequisites (one-time):
#   - Visual Studio 2022 with "Desktop development with C++" (or LLVM/clang-cl)
#   - CMake >= 3.20 and Ninja in PATH
#   - For the Writer UI: Qt 6 (Widgets) - official installer, aqtinstall, or vcpkg
#   - For the real font stack + Linux-parity TLS: vcpkg install freetype harfbuzz icu openssl
#
# Without vcpkg the core libraries, asterc, aster-sync and tests still build:
# the font stack falls back to StubFontStack and Windows TLS/RFCOMM fail closed.

[CmdletBinding()]
param(
    [switch]$NoUi,
    [switch]$DebugBuild,
    [switch]$SkipTests,
    [string]$QtDir = $env:Qt6_DIR,
    [string]$VcpkgRoot = $env:VCPKG_ROOT
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $Root

function Say([string]$Message) { Write-Host "`n[aster] $Message" -ForegroundColor Cyan }
function Fail([string]$Message) { Write-Host "`n[aster] $Message" -ForegroundColor Red; exit 1 }

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Fail "cmake not found in PATH. Install CMake >= 3.20 (https://cmake.org/download/)."
}
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    Fail "ninja not found in PATH. Install Ninja (winget install Ninja-build.Ninja or via VS Installer)."
}

$preset = if ($NoUi) { "release" } elseif ($DebugBuild) { "dev" } else { "ui" }
if ($DebugBuild -and -not $NoUi) { $preset = "ui" }

Say "Aster development setup on Windows (preset: $preset)"

# --- Qt6 detection ---------------------------------------------------------
if (-not $NoUi) {
    $qtFound = $false
    if ($QtDir -and (Test-Path $QtDir)) { $qtFound = $true }
    if (-not $qtFound) {
        $candidates = @("C:\Qt\6.*\msvc*_64", "C:\Qt\6.*\mingw*_64", "$env:USERPROFILE\Qt\6.*\msvc*_64")
        foreach ($pattern in $candidates) {
            $hit = Get-ChildItem $pattern -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($hit) { $QtDir = $hit.FullName; $qtFound = $true; break }
        }
    }
    if (-not $qtFound) {
        Say "Qt 6 (Widgets) was not found."
        Write-Host "Options:"
        Write-Host "  1) Official installer: https://www.qt.io/download-qt-installer (select Qt 6.x MSVC 64-bit)"
        Write-Host "  2) aqtinstall:         pip install aqtinstall; aqt install-qt windows desktop 6.6.0 win64_msvc2019_64 -O C:\Qt"
        Write-Host "  3) vcpkg:              vcpkg install qtbase:x64-windows"
        Write-Host "Then re-run:  .\scripts\setup-dev.ps1 -QtDir <path-to-qt-kit>"
        Fail "Qt 6 is required for the Writer UI. Use -NoUi to build only the core libraries and CLIs."
    }
    Say "Using Qt at $QtDir"
    $env:CMAKE_PREFIX_PATH = "$QtDir;$env:CMAKE_PREFIX_PATH"
}

# --- Optional vcpkg dependencies (real font stack + TLS) -------------------
if ($VcpkgRoot -and (Test-Path (Join-Path $VcpkgRoot "vcpkg.exe"))) {
    $toolchain = Join-Path $VcpkgRoot "scripts\buildsystems\vcpkg.cmake"
    if (Test-Path $toolchain) {
        Say "vcpkg detected at $VcpkgRoot (freetype/harfbuzz/icu/openssl will be picked up if installed)"
        $env:CMAKE_TOOLCHAIN_FILE = $toolchain
    }
} else {
    Say "vcpkg not detected. The build will use StubFontStack and fail-closed TLS/RFCOMM stubs."
    Write-Host "For full parity with Linux CI:"
    Write-Host "  git clone https://github.com/microsoft/vcpkg C:\vcpkg"
    Write-Host "  C:\vcpkg\bootstrap-vcpkg.bat"
    Write-Host "  C:\vcpkg\vcpkg install freetype harfbuzz icu openssl:x64-windows"
    Write-Host "  `$env:VCPKG_ROOT = 'C:\vcpkg'"
}

# --- Configure, build, test ------------------------------------------------
Say "Configuring with preset '$preset'"
cmake --preset $preset
if ($LASTEXITCODE -ne 0) { Fail "CMake configure failed." }

Say "Building"
cmake --build --preset $preset --parallel
if ($LASTEXITCODE -ne 0) { Fail "Build failed." }

if (-not $SkipTests) {
    Say "Running tests"
    ctest --test-dir "build\$preset" --output-on-failure
    if ($LASTEXITCODE -ne 0) { Fail "Tests failed." }
}

Say "Done."
Write-Host @"

Next steps:
  UI (if built):   .\build\$preset\src\app\aster_shell.exe [file.docx]
  Headless UI test: `$env:QT_QPA_PLATFORM='offscreen'; .\build\$preset\src\app\aster_gui_writer_test.exe out.docx
  Core CLI:        .\build\$preset\tools\asterc\asterc.exe --help
  Sync CLI:        .\build\$preset\tools\astersync\aster-sync.exe --help
  Docs:            docs\development-setup.md, docs\roadmap.md, docs\architecture\writer-ui.md
"@
