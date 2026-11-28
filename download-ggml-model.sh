#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODEL_DIR="${SCRIPT_DIR}/models"
MODEL="${1:-}"

if [[ -z "$MODEL" || "$MODEL" == "-h" || "$MODEL" == "--help" ]]; then
    echo "Usage: $0 <model_name>"
    echo "Available: tiny, tiny.en, base, base.en, small, small.en, medium, medium.en, large-v1, large-v2, large-v3, large-v3-turbo"
    [[ -z "$MODEL" ]] && exit 1 || exit 0
fi

# Strip accidental ggml- prefix or .bin suffix so 'ggml-base.bin' and 'base' both work.
MODEL="${MODEL#ggml-}"
MODEL="${MODEL%.bin}"

mkdir -p "$MODEL_DIR"

SRC="https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-${MODEL}.bin"
DEST="${MODEL_DIR}/ggml-${MODEL}.bin"
TMP_DEST="${DEST}.part"

cleanup() {
    rm -f "$TMP_DEST"
}
trap cleanup EXIT INT TERM

if [[ -f "$DEST" ]] && [[ $(wc -c < "$DEST") -gt 1024 ]]; then
    printf "Model '%s' already exists in %s. Skipping download.\n" "$MODEL" "$MODEL_DIR"
    exit 0
fi

printf "Downloading GGML model '%s' to %s...\n" "$MODEL" "$DEST"

if command -v curl >/dev/null 2>&1; then
    curl -fL --progress-bar -o "$TMP_DEST" "$SRC"
elif command -v wget >/dev/null 2>&1; then
    wget --quiet --show-progress -O "$TMP_DEST" "$SRC"
else
    echo "Error: Neither curl nor wget was found." >&2
    exit 1
fi

if [[ ! -f "$TMP_DEST" ]] || [[ $(wc -c < "$TMP_DEST") -le 1024 ]]; then
    echo "Error: Downloaded file is invalid or empty." >&2
    rm -f "$TMP_DEST"
    exit 1
fi

mv "$TMP_DEST" "$DEST"
printf "Success! Model saved to: %s\n" "$DEST"
