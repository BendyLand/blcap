#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

MODEL="base"
INSTALL_DEPS=0
INSTALL_BIN=1
PREFIX="${HOME}/.local"

print_help() {
    cat <<EOF
Usage: ./setup.sh [options]

One-time setup script for blcap:
  1. Checks (or installs) system dependencies (git, C++ compiler, cmake, make, curl/wget, ffmpeg)
  2. Clones and builds whisper.cpp (Release)
  3. Downloads a Whisper GGML model (default: base)
  4. Builds blcap and links it into ~/.local/bin/blcap

Options:
  --install-deps      Install missing system packages via apt/dnf/pacman/brew
  --model <name>      Whisper model to download (default: base; e.g. tiny, base.en, small, medium)
  --prefix <dir>      Install prefix for the blcap symlink (default: ~/.local)
  --no-install        Build locally into ./build/blcap without linking into <prefix>/bin
  -h, --help          Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --install-deps)
            INSTALL_DEPS=1
            shift
            ;;
        --model|-m)
            if [[ $# -lt 2 ]]; then
                echo "Error: '$1' requires a model name." >&2
                exit 1
            fi
            MODEL="$2"
            shift 2
            ;;
        --prefix)
            if [[ $# -lt 2 ]]; then
                echo "Error: '--prefix' requires a directory path." >&2
                exit 1
            fi
            PREFIX="$2"
            shift 2
            ;;
        --no-install)
            INSTALL_BIN=0
            shift
            ;;
        -h|--help)
            print_help
            exit 0
            ;;
        *)
            echo "Error: Unknown option '$1'. Run './setup.sh --help' for usage." >&2
            exit 1
            ;;
    esac
done

install_system_deps() {
    echo "==> Installing system dependencies..."
    if command -v brew >/dev/null 2>&1; then
        brew install cmake git curl ffmpeg
    elif command -v apt-get >/dev/null 2>&1; then
        sudo apt-get update
        sudo apt-get install -y build-essential cmake git curl ffmpeg
    elif command -v dnf >/dev/null 2>&1; then
        sudo dnf install -y gcc-c++ make cmake git curl ffmpeg
    elif command -v pacman >/dev/null 2>&1; then
        sudo pacman -Sy --needed --noconfirm base-devel cmake git curl ffmpeg
    elif command -v zypper >/dev/null 2>&1; then
        sudo zypper install -y gcc-c++ make cmake git curl ffmpeg
    else
        echo "Error: Could not detect a supported package manager (brew, apt, dnf, pacman, zypper)." >&2
        echo "Please manually install: git, g++ (or clang++), make, cmake, curl, and ffmpeg." >&2
        exit 1
    fi
}

suggest_dep_command() {
    if command -v brew >/dev/null 2>&1; then
        echo "  brew install cmake git curl ffmpeg"
    elif command -v apt-get >/dev/null 2>&1; then
        echo "  sudo apt-get update && sudo apt-get install -y build-essential cmake git curl ffmpeg"
    elif command -v dnf >/dev/null 2>&1; then
        echo "  sudo dnf install -y gcc-c++ make cmake git curl ffmpeg"
    elif command -v pacman >/dev/null 2>&1; then
        echo "  sudo pacman -S --needed base-devel cmake git curl ffmpeg"
    else
        echo "  Install: git, g++ (or clang++), make, cmake, curl (or wget), and ffmpeg"
    fi
}

if [[ "$INSTALL_DEPS" -eq 1 ]]; then
    install_system_deps
fi

echo "==> Checking required tools..."
MISSING=()
command -v git >/dev/null 2>&1 || MISSING+=("git")
command -v make >/dev/null 2>&1 || MISSING+=("make")
command -v cmake >/dev/null 2>&1 || MISSING+=("cmake")
if ! command -v g++ >/dev/null 2>&1 && ! command -v clang++ >/dev/null 2>&1; then
    MISSING+=("g++ or clang++")
fi
if ! command -v curl >/dev/null 2>&1 && ! command -v wget >/dev/null 2>&1; then
    MISSING+=("curl or wget")
fi
command -v ffmpeg >/dev/null 2>&1 || MISSING+=("ffmpeg")

if [[ ${#MISSING[@]} -gt 0 ]]; then
    echo "Error: Missing required system tools: ${MISSING[*]}" >&2
    echo "" >&2
    echo "Re-run with automatic dependency installation:" >&2
    echo "  ./setup.sh --install-deps" >&2
    echo "" >&2
    echo "Or install them manually first:" >&2
    suggest_dep_command >&2
    exit 1
fi

echo "==> Setting up whisper.cpp..."
make whisper

echo "==> Ensuring Whisper model '${MODEL}' is downloaded..."
bash ./download-ggml-model.sh "$MODEL"

echo "==> Building blcap..."
make build

if [[ "$INSTALL_BIN" -eq 1 ]]; then
    echo "==> Installing blcap symlink to ${PREFIX}/bin/blcap..."
    make install PREFIX="$PREFIX"
    case ":${PATH}:" in
        *":${PREFIX}/bin:"*) ;;
        *)
            echo ""
            echo "NOTE: '${PREFIX}/bin' is not currently on your PATH."
            echo "Add this line to your shell profile (~/.bashrc or ~/.zshrc):"
            echo "  export PATH=\"${PREFIX}/bin:\$PATH\""
            ;;
    esac
fi

echo ""
echo "==> Running environment verification..."
./build/blcap --check
