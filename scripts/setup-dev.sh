#!/usr/bin/env bash
# Aster Office — one-command development environment setup (Linux / macOS)
#
#   bash scripts/setup-dev.sh            # full build with Qt Writer UI
#   bash scripts/setup-dev.sh --no-ui    # core libraries + asterc + aster-sync only
#   bash scripts/setup-dev.sh --debug    # Debug build (preset: dev)
#   bash scripts/setup-dev.sh --yes      # non-interactive dependency install
#
# The script installs the toolchain and font/TLS dependencies through the system
# package manager, configures CMake with the presets in CMakePresets.json, builds,
# and runs the test suite. Nothing here touches the network at runtime of Aster;
# package installation is build-time only.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

WITH_UI=1
PRESET="ui"
ASSUME_YES=0
SKIP_TESTS=0

for arg in "$@"; do
  case "$arg" in
    --no-ui) WITH_UI=0; PRESET="release" ;;
    --debug) PRESET="dev" ;;
    --yes|-y) ASSUME_YES=1 ;;
    --skip-tests) SKIP_TESTS=1 ;;
    --help|-h)
      sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'
      exit 0
      ;;
    *) echo "Unknown option: $arg (use --help)" >&2; exit 2 ;;
  esac
done

say() { printf '\n\033[1;34m[aster]\033[0m %s\n' "$*"; }
die() { printf '\n\033[1;31m[aster]\033[0m %s\n' "$*" >&2; exit 1; }

confirm() {
  if [[ "$ASSUME_YES" == "1" ]]; then return 0; fi
  read -r -p "$1 [y/N] " answer
  [[ "$answer" =~ ^[Yy]$ ]]
}

OS="unknown"
if [[ "$(uname -s)" == "Darwin" ]]; then
  OS="macos"
elif [[ -f /etc/os-release ]]; then
  # shellcheck disable=SC1091
  . /etc/os-release
  case "${ID:-} ${ID_LIKE:-}" in
    *debian*|*ubuntu*) OS="debian" ;;
    *fedora*|*rhel*) OS="fedora" ;;
    *arch*) OS="arch" ;;
  esac
fi

say "Aster development setup (host: $OS, preset: $PRESET)"

# ---------------------------------------------------------------------------
# 1. Toolchain and dependencies
# ---------------------------------------------------------------------------
if [[ "$OS" == "debian" ]]; then
  PACKAGES=(cmake ninja-build g++ pkg-config libfreetype-dev libharfbuzz-dev libicu-dev libssl-dev)
  if [[ "$WITH_UI" == "1" ]]; then PACKAGES+=(qt6-base-dev); fi
  MISSING=()
  for p in "${PACKAGES[@]}"; do
    dpkg -s "$p" >/dev/null 2>&1 || MISSING+=("$p")
  done
  if [[ ${#MISSING[@]} -gt 0 ]]; then
    say "Installing packages: ${MISSING[*]}"
    if confirm "Install missing system packages with apt-get?"; then
      sudo apt-get update
      sudo apt-get install -y "${MISSING[@]}"
    else
      die "Required packages are missing: ${MISSING[*]}"
    fi
  fi
elif [[ "$OS" == "fedora" ]]; then
  PACKAGES=(cmake ninja-build gcc-c++ pkgconf-pkg-config freetype-devel harfbuzz-devel libicu-devel openssl-devel)
  if [[ "$WITH_UI" == "1" ]]; then PACKAGES+=(qt6-qtbase-devel); fi
  if confirm "Install build dependencies with dnf?"; then
    sudo dnf install -y "${PACKAGES[@]}"
  fi
elif [[ "$OS" == "arch" ]]; then
  PACKAGES=(cmake ninja gcc pkgconf freetype2 harfbuzz icu openssl)
  if [[ "$WITH_UI" == "1" ]]; then PACKAGES+=(qt6-base); fi
  if confirm "Install build dependencies with pacman?"; then
    sudo pacman -S --needed --noconfirm "${PACKAGES[@]}"
  fi
elif [[ "$OS" == "macos" ]]; then
  if ! command -v brew >/dev/null 2>&1; then
    die "Homebrew is required on macOS: https://brew.sh"
  fi
  BREW_PACKAGES=(cmake ninja pkg-config freetype harfbuzz icu4c openssl@3)
  if [[ "$WITH_UI" == "1" ]]; then BREW_PACKAGES+=(qt@6); fi
  if confirm "Install build dependencies with Homebrew (${BREW_PACKAGES[*]})?"; then
    brew install "${BREW_PACKAGES[@]}" || true
  fi
  # Homebrew keg-only packages need explicit paths for CMake/pkg-config.
  export PKG_CONFIG_PATH="$(brew --prefix)/opt/icu4c/lib/pkgconfig:$(brew --prefix)/opt/harfbuzz/lib/pkgconfig:$(brew --prefix)/opt/freetype/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
  if [[ "$WITH_UI" == "1" ]]; then
    export CMAKE_PREFIX_PATH="$(brew --prefix qt@6):${CMAKE_PREFIX_PATH:-}"
  fi
else
  say "Unrecognised OS; please install CMake >= 3.20, Ninja, a C++20 compiler, FreeType, HarfBuzz, ICU and (for the UI) Qt6 Widgets manually."
fi

command -v cmake >/dev/null 2>&1 || die "cmake not found in PATH (need >= 3.20)"
command -v ninja >/dev/null 2>&1 || die "ninja not found in PATH"

# ---------------------------------------------------------------------------
# 2. Configure, build, test
# ---------------------------------------------------------------------------
say "Configuring with preset '$PRESET'"
cmake --preset "$PRESET"

say "Building"
cmake --build --preset "$PRESET" --parallel

if [[ "$SKIP_TESTS" != "1" ]]; then
  say "Running tests"
  ctest --test-dir "build/$PRESET" --output-on-failure
fi

# ---------------------------------------------------------------------------
# 3. Next steps
# ---------------------------------------------------------------------------
say "Done."
cat <<EOF

Next steps:
  UI (if built):   ./build/$PRESET/src/app/aster_shell [file.docx]
                   (headless check: QT_QPA_PLATFORM=offscreen)
  Core CLI:        ./build/$PRESET/tools/asterc/asterc --help
  Sync CLI:        ./build/$PRESET/tools/astersync/aster-sync --help
  Offline audit:   bash tools/offline-check/check_network.sh build/$PRESET
  Docs:            docs/development-setup.md, docs/roadmap.md, docs/architecture/writer-ui.md

EOF

if [[ "$WITH_UI" == "0" ]]; then
  echo "The Qt Writer UI was skipped (--no-ui). Re-run without --no-ui after installing Qt6 Widgets."
fi
