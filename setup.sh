#!/usr/bin/env bash
# setup.sh - Build blcap (with embedded whisper.cpp) and run built-in model/FFmpeg provisioning.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

MODEL="base"
INSTALL_BIN=1
PREFIX="${HOME}/.local"
EXTRA_SETUP_ARGS=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --model|-m)
            MODEL="${2:?missing model name}"
            shift 2
            ;;
        --prefix)
            PREFIX="${2:?missing prefix directory}"
            shift 2
            ;;
        --no-install)
            INSTALL_BIN=0
            shift
            ;;
        --force|--no-ffmpeg|--no-model)
            EXTRA_SETUP_ARGS+=("$1")
            shift
            ;;
        -h|--help)
            cat <<EOF
Usage: ./setup.sh [options]

Builds blcap (with embedded whisper.cpp), optionally installs to ~/.local/bin,
and runs 'blcap setup' to download a Whisper GGML model and standalone FFmpeg.

Options:
  --model <name>      Whisper model to download (default: base; e.g. base.en-q5_1, small.en)
  --prefix <dir>      Install prefix for blcap binary (default: ~/.local)
  --no-install        Build locally into ./build/blcap without installing into <prefix>/bin
  --force             Re-download model and standalone FFmpeg
  --no-ffmpeg         Skip FFmpeg check/download
  --no-model          Skip Whisper model download
  -h, --help          Show this help message
EOF
            exit 0
            ;;
        *)
            echo "Error: Unknown option '$1'. Run './setup.sh --help' for usage." >&2
            exit 1
            ;;
    esac
done

echo "==> Building blcap (with embedded whisper.cpp)..."
make -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)" build

if [[ "$INSTALL_BIN" -eq 1 ]]; then
    make install PREFIX="$PREFIX"
fi

echo "==> Provisioning runtime assets via 'blcap setup'..."
./build/blcap setup --model "$MODEL" "${EXTRA_SETUP_ARGS[@]}"
