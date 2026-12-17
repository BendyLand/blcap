# Bland Caption Tool (`blcap`)

A fast, standalone CLI tool that transcribes video audio in-process using embedded [whisper.cpp](https://github.com/ggml-org/whisper.cpp) (`ggml` CPU SIMD engine) and embeds or burns captions using FFmpeg.

No external `whisper-cli` executable, `cmake`, or C++ compiler is needed at runtime—`blcap` includes Whisper directly inside its binary and provides built-in `blcap setup` and `blcap models` commands to fetch Whisper GGML models and (when not already on `PATH`) a standalone static `ffmpeg` binary into your user data directory (`~/.local/share/blcap`, `~/Library/Application Support/blcap`, or `%LOCALAPPDATA%\blcap`) without root privileges.

## Quick Start

Build and install `blcap` (or use it directly via `blandtools blcap`), then run the built-in setup command once:

```bash
# Build standalone blcap (compiles vendored whisper.cpp + ggml directly into ./build/blcap)
make
make install

# Provision a Whisper model (default: base) and standalone FFmpeg if not already on PATH
blcap setup

# Verify environment status at any time
blcap --check
```

*(If you run `blcap <video.mp4>` on a fresh machine before running `blcap setup`, `blcap` will prompt to download any missing model/FFmpeg automatically—or do so non-interactively with `--auto-setup`.)*

---

## Managing Whisper Models (`blcap models`)

```bash
# List available and installed Whisper GGML models (including compact quantized q5_1 variants)
blcap models list

# Download additional models (e.g. tiny.en-q5_1 [31 MB], base.en-q5_1 [57 MB], small.en-q5_1 [181 MB], large-v3-turbo)
blcap models download base.en-q5_1

# Remove an installed model or print the model storage directory
blcap models remove tiny.en-q5_1
blcap models path
```

---

## Usage

```bash
blcap <video_file> [options]
blcap setup [--model <name>] [--force] [--no-ffmpeg] [--no-model]
blcap models [list | download <name> | remove <name> | path]
blcap --check
```

### Options

| Option | Description |
| --- | --- |
| *(default)* | Transcribes audio in-process with embedded Whisper and embeds toggleable soft subtitles into `<video>_w_captions.mp4`. |
| `--burn`, `-b` | Burns permanent captions directly into the video frames (uses VideoToolbox hardware acceleration on macOS with automatic software fallback). |
| `--srt-only` | Writes the generated subtitle file to `transcript.srt` (or the path given by `-o`) without encoding a new video. |
| `--combine <srt>`, `-c <srt>` | Skips Whisper transcription and applies an existing `.srt` file (great for manually editing `transcript.srt` first). |
| `-o <path>`, `--output <path>` | Custom output path for the captioned video or `.srt` file. |
| `-m <model>`, `--model <model>` | Select a specific Whisper model name (e.g. `tiny.en-q5_1`, `base.en`, `small`) or path to a `.bin` file. |
| `-l <lang>`, `--language <lang>` | Spoken language code (default: `en`) or `auto` for automatic language detection. |
| `--translate` | Translate non-English speech to English subtitles (with multilingual models). |
| `-t <N>`, `--threads <N>` | Number of CPU threads for Whisper inference (default: auto). |
| `--auto-setup`, `-y` | Automatically download missing FFmpeg or model files without prompting. |
| `--check` | Inspect embedded Whisper version, data directory, FFmpeg path, and installed model status. |
| `-h`, `--help` | Show usage help and examples. |

---

## Examples

```bash
# 0. One-time user-local provisioning (no sudo required):
blcap setup --model base.en-q5_1

# 1. Embed soft (toggleable) captions:
blcap example.mp4
# -> Outputs: example_w_captions.mp4

# 2. Burn permanent captions into the video:
blcap example.mp4 --burn
# -> Outputs: example_w_captions.mp4

# 3. Generate an SRT file, edit typos manually, then burn the edited captions:
blcap example.mp4 --srt-only
$EDITOR transcript.srt
blcap example.mp4 --combine transcript.srt --burn
# -> Outputs: example_w_captions.mp4 (and preserves your transcript.srt!)

# 4. Use a specific model and custom output path:
blcap ~/Videos/lecture.mp4 --model small.en-q5_1 -o ~/Videos/lecture_captioned.mp4
```
