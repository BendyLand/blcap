#!/bin/bash

# Configuration
MODEL_DIR="models"
MODEL=$1

# 1. Validation
if [ -z "$MODEL" ]; then
    echo "Usage: $0 <model_name>"
    echo "Available: tiny, tiny.en, base, base.en, small, small.en, medium, medium.en, large-v1, large-v2, large-v3, large-v3-turbo"
    exit 1
fi

# 2. Create the directory if it doesn't exist
if [ ! -d "$MODEL_DIR" ]; then
    printf "Creating directory: ./%s\n" "$MODEL_DIR"
    mkdir -p "$MODEL_DIR"
fi

# 3. Setup paths
SRC="https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-$MODEL.bin"
DEST="$MODEL_DIR/ggml-$MODEL.bin"

# 4. Check if model already exists
if [ -f "$DEST" ]; then
    printf "Model '%s' already exists in ./%s. Skipping download.\n" "$MODEL" "$MODEL_DIR"
    exit 0
fi

printf "Downloading GGML model '%s' to ./%s...\n" "$MODEL" "$MODEL_DIR"

# 5. Download using wget or curl
if command -v wget >/dev/null 2>&1; then
    wget --quiet --show-progress -O "$DEST" "$SRC"
elif command -v curl >/dev/null 2>&1; then
    curl -L -o "$DEST" "$SRC"
else
    echo "Error: curl or wget not found."
    exit 1
fi

if [ $? -eq 0 ]; then
    printf "\nSuccess! Model saved to: %s\n" "$DEST"
else
    printf "\nError: Download failed.\n"
    rm -f "$DEST" # Clean up partial download
    exit 1
fi
