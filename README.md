# Bland Caption Tool (`blcap`)

A fast CLI tool that automatically transcribes video audio with [whisper.cpp](https://github.com/ggml-org/whisper.cpp) and embeds or burns captions using FFmpeg.

## Quick Setup (One-Time)

Clone the repository and run the setup script. Passing `--install-deps` will automatically install system packages (`ffmpeg`, `cmake`, compiler toolchain) via `apt`, `dnf`, `pacman`, or Homebrew before building `whisper.cpp`, downloading the default `base` Whisper model, compiling `blcap`, and linking it into `~/.local/bin`:

```bash
git clone https://github.com/BendyLand/blcap.git
cd blcap
./setup.sh --install-deps
```

Ensure `~/.local/bin` is on your `PATH` (if it isn't already):

```bash
export PATH="$HOME/.local/bin:$PATH"
```

Verify everything is ready at any time with:

```bash
blcap --check
```

---

## Manual Setup Commands (Step-by-Step)

If you prefer running each setup step explicitly instead of `./setup.sh --install-deps`:

### 1. Install System Dependencies (`ffmpeg`, `cmake`, C++20 compiler)

```bash
# Ubuntu / Debian / Pop!_OS
sudo apt-get update && sudo apt-get install -y build-essential cmake git curl ffmpeg

# Arch Linux
sudo pacman -S --needed base-devel cmake git curl ffmpeg

# Fedora
sudo dnf install -y gcc-c++ make cmake git curl ffmpeg

# macOS (Homebrew)
brew install cmake git curl ffmpeg
```

### 2. Build `whisper.cpp`, Download a Model, and Build `blcap`

```bash
# Clone & build whisper.cpp, download the 'base' model, and compile blcap:
make setup

# (Optional) Symlink blcap into ~/.local/bin (or pass PREFIX=/usr/local with sudo):
make install

# (Optional) Download additional models (tiny, base.en, small, medium, large-v3-turbo):
./download-ggml-model.sh small.en
```

---

## Usage

`blcap` automatically locates `ffmpeg`, `whisper-cli`, and your downloaded models regardless of your current working directory—no manual path configuration or helper text files needed.

```bash
blcap <video_file> [options]
```

### Options

| Option | Description |
| --- | --- |
| *(default)* | Transcribes audio and embeds toggleable soft subtitles into `<video>_w_captions.mp4`. |
| `--burn`, `-b` | Burns permanent captions directly into the video frames (uses VideoToolbox hardware acceleration on macOS with automatic software fallback). |
| `--srt-only` | Writes the generated subtitle file to `transcript.srt` (or the path given by `-o`) without encoding a new video. |
| `--combine <srt>`, `-c <srt>` | Skips Whisper transcription and applies an existing `.srt` file (great for manually editing `transcript.srt` first). |
| `-o <path>`, `--output <path>` | Custom output path for the captioned video or `.srt` file. |
| `-m <model>`, `--model <model>` | Select a specific Whisper model name (e.g. `tiny`, `base.en`, `small`) or path to a `.bin` file. |
| `--whisper-bin <path>` | Override the path to the `whisper-cli` binary. |
| `--check` | Verify that `ffmpeg`, `whisper-cli`, and a Whisper model are all installed and detected. |
| `-h`, `--help` | Show usage help and examples. |

---

## Examples

```bash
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
blcap ~/Videos/lecture.mp4 --model small.en -o ~/Videos/lecture_captioned.mp4
```
