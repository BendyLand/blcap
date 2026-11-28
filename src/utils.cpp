#include "utils.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

TempWorkspace::TempWorkspace()
{
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec || base.empty()) {
        base = fs::current_path(ec);
    }
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    std::string folder = "blcap_" + std::to_string(OS::current_pid()) + "_" + std::to_string(stamp);
    dir = base / folder;
    fs::create_directories(dir, ec);
}

TempWorkspace::~TempWorkspace()
{
    if (!dir.empty()) {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
}

void print_usage(std::ostream& out)
{
    out << "Bland Caption Tool (blcap)\n\n"
        << "Usage:\n"
        << "  blcap <video_file> [options]\n"
        << "  blcap --check\n\n"
        << "Options:\n"
        << "  --burn                  Burn captions permanently into the video frames\n"
        << "  --srt-only              Generate only the SRT subtitle file (default: transcript.srt)\n"
        << "  --combine <srt_file>    Use an existing .srt file instead of transcribing audio\n"
        << "  -o, --output <path>     Write output video or SRT to <path>\n"
        << "  -m, --model <model>     Whisper model name (e.g. base, base.en, small) or path to .bin\n"
        << "  --whisper-bin <path>    Path to whisper-cli binary\n"
        << "  --check                 Verify FFmpeg, whisper-cli, and Whisper model setup\n"
        << "  -h, --help              Show this help message\n\n"
        << "Examples:\n"
        << "  blcap example.mp4\n"
        << "  blcap example.mp4 --burn\n"
        << "  blcap example.mp4 --srt-only\n"
        << "  blcap example.mp4 --combine transcript.srt --burn\n"
        << "  blcap example.mp4 --model small.en -o captioned.mp4\n";
}

bool parse_cli(int argc, char** argv, CliOptions& opts, std::string& err_msg)
{
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            opts.show_help = true;
            return true;
        }
        if (arg == "--check") {
            opts.check_only = true;
        } else if (arg == "--burn" || arg == "-b") {
            opts.burn = true;
        } else if (arg == "--srt-only") {
            opts.srt_only = true;
        } else if (arg == "--combine" || arg == "-c") {
            opts.combine = true;
            if (i + 1 >= argc) {
                err_msg = "Option '" + arg + "' requires a path to an .srt file.";
                return false;
            }
            opts.combine_srt_path = argv[++i];
        } else if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc) {
                err_msg = "Option '" + arg + "' requires an output file path.";
                return false;
            }
            opts.output_path = argv[++i];
        } else if (arg == "-m" || arg == "--model") {
            if (i + 1 >= argc) {
                err_msg = "Option '" + arg + "' requires a model name or path.";
                return false;
            }
            opts.model_spec = argv[++i];
        } else if (arg == "--whisper-bin") {
            if (i + 1 >= argc) {
                err_msg = "Option '--whisper-bin' requires a path to whisper-cli.";
                return false;
            }
            opts.whisper_bin_spec = argv[++i];
        } else if (arg.size() > 1 && arg[0] == '-') {
            err_msg = "Unknown option: '" + arg + "'. Run 'blcap --help' for usage.";
            return false;
        } else if (opts.video_path.empty()) {
            opts.video_path = arg;
        } else {
            err_msg = "Unexpected extra argument: '" + arg + "'.";
            return false;
        }
    }

    if (opts.check_only) {
        return true;
    }

    if (opts.video_path.empty()) {
        err_msg = "Missing <video_file> argument. Run 'blcap --help' for usage.";
        return false;
    }

    if (opts.combine && opts.srt_only) {
        err_msg = "Cannot use '--combine' and '--srt-only' together.";
        return false;
    }

    return true;
}

static void add_unique_dir(std::vector<fs::path>& roots, const fs::path& candidate)
{
    if (candidate.empty()) return;
    std::error_code ec;
    if (!fs::exists(candidate, ec) || !fs::is_directory(candidate, ec)) return;
    fs::path canon = fs::weakly_canonical(candidate, ec);
    const fs::path& norm = ec ? candidate : canon;
    for (const auto& existing : roots) {
        if (existing == norm) return;
    }
    roots.push_back(norm);
}

std::vector<fs::path> get_candidate_roots()
{
    std::vector<fs::path> roots;

    std::string env_home = OS::get_env("BLCAP_HOME");
    if (!env_home.empty()) {
        add_unique_dir(roots, fs::path(env_home));
    }

    fs::path exe = OS::executable_path();
    if (!exe.empty()) {
        fs::path exe_dir = exe.parent_path();
        add_unique_dir(roots, exe_dir);
        add_unique_dir(roots, exe_dir.parent_path());
        add_unique_dir(roots, exe_dir.parent_path().parent_path());
    }

#ifdef BLCAP_SOURCE_DIR
    add_unique_dir(roots, fs::path(BLCAP_SOURCE_DIR));
#endif

    std::string xdg_data = OS::get_env("XDG_DATA_HOME");
    if (!xdg_data.empty()) {
        add_unique_dir(roots, fs::path(xdg_data) / "blcap");
    }
    std::string user_home = OS::get_env("HOME");
    if (!user_home.empty()) {
        add_unique_dir(roots, fs::path(user_home) / ".local" / "share" / "blcap");
    }

    std::error_code ec;
    add_unique_dir(roots, fs::current_path(ec));

    return roots;
}

fs::path resolve_whisper_bin(const std::string& explicit_spec)
{
    std::string spec = explicit_spec.empty() ? OS::get_env("BLCAP_WHISPER_BIN") : explicit_spec;
    if (!spec.empty()) {
        fs::path from_path = OS::find_in_path(spec);
        if (!from_path.empty()) return from_path;
        if (OS::is_executable(fs::path(spec))) return fs::path(spec);
        return {};
    }

#if defined(OS_WINDOWS)
    const std::vector<fs::path> rel_candidates = {
        "whisper.cpp/build/bin/Release/whisper-cli.exe",
        "whisper.cpp/build/bin/whisper-cli.exe",
        "whisper.cpp/whisper-cli.exe",
        "whisper.cpp/main.exe",
        "whisper-cpp/build/bin/Release/whisper-cli.exe",
        "whisper-cpp/build/bin/whisper-cli.exe",
    };
#else
    const std::vector<fs::path> rel_candidates = {
        "whisper.cpp/build/bin/whisper-cli",
        "whisper.cpp/build/bin/Release/whisper-cli",
        "whisper.cpp/whisper-cli",
        "whisper.cpp/main",
        "whisper-cpp/build/bin/whisper-cli",
        "whisper-cpp/main",
    };
#endif

    for (const fs::path& root : get_candidate_roots()) {
        for (const fs::path& rel : rel_candidates) {
            fs::path candidate = root / rel;
            if (OS::is_executable(candidate)) {
                return candidate;
            }
        }
    }

    fs::path sys_cli = OS::find_in_path("whisper-cli");
    if (!sys_cli.empty()) return sys_cli;

    fs::path sys_cpp = OS::find_in_path("whisper-cpp");
    if (!sys_cpp.empty()) return sys_cpp;

    return {};
}

static bool is_valid_model_file(const fs::path& p)
{
    std::error_code ec;
    return fs::is_regular_file(p, ec) && fs::file_size(p, ec) > 1024;
}

static std::string normalize_model_filename(std::string spec)
{
    if (spec.rfind("ggml-", 0) != 0) {
        spec = "ggml-" + spec;
    }
    if (spec.size() < 4 || spec.substr(spec.size() - 4) != ".bin") {
        spec += ".bin";
    }
    return spec;
}

fs::path resolve_model_path(const std::string& explicit_spec)
{
    std::string spec = explicit_spec.empty() ? OS::get_env("BLCAP_MODEL") : explicit_spec;
    const std::vector<fs::path> model_subdirs = {
        "models",
        "whisper.cpp/models",
        "whisper-cpp/models",
    };

    if (!spec.empty()) {
        fs::path direct(spec);
        if (is_valid_model_file(direct)) {
            return direct;
        }
        std::string filename = normalize_model_filename(spec);
        for (const fs::path& root : get_candidate_roots()) {
            for (const fs::path& sub : model_subdirs) {
                fs::path candidate = root / sub / filename;
                if (is_valid_model_file(candidate)) {
                    return candidate;
                }
            }
        }
        return {};
    }

    const std::vector<std::string> preferred_models = {
        "ggml-base.en.bin",
        "ggml-base.bin",
        "ggml-small.en.bin",
        "ggml-small.bin",
        "ggml-tiny.en.bin",
        "ggml-tiny.bin",
        "ggml-medium.en.bin",
        "ggml-medium.bin",
        "ggml-large-v3-turbo.bin",
        "ggml-large-v3.bin",
    };

    const std::vector<fs::path> roots = get_candidate_roots();
    for (const std::string& model_file : preferred_models) {
        for (const fs::path& root : roots) {
            for (const fs::path& sub : model_subdirs) {
                fs::path candidate = root / sub / model_file;
                if (is_valid_model_file(candidate)) {
                    return candidate;
                }
            }
        }
    }

    // Fallback: pick any downloaded ggml-*.bin model file > 1 MB.
    std::error_code ec;
    for (const fs::path& root : roots) {
        for (const fs::path& sub : model_subdirs) {
            fs::path dir = root / sub;
            if (!fs::is_directory(dir, ec)) continue;
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                if (!entry.is_regular_file(ec)) continue;
                std::string name = entry.path().filename().string();
                if (name.rfind("ggml-", 0) == 0 &&
                    entry.path().extension() == ".bin" &&
                    name.find("vocab") == std::string::npos &&
                    entry.file_size(ec) > 1024 * 1024)
                {
                    return entry.path();
                }
            }
        }
    }

    return {};
}

bool verify_toolchain(const CliOptions& opts, bool need_whisper, ResolvedToolchain& out, std::string& err_msg)
{
    std::ostringstream missing;

    out.ffmpeg_bin = OS::find_in_path("ffmpeg");
    if (out.ffmpeg_bin.empty()) {
        missing << "  - FFmpeg ('ffmpeg') was not found on your PATH.\n"
                << "    Install it via your package manager (e.g. 'sudo apt install ffmpeg' or 'brew install ffmpeg').\n";
    }

    if (need_whisper) {
        out.whisper_bin = resolve_whisper_bin(opts.whisper_bin_spec);
        if (out.whisper_bin.empty()) {
            if (!opts.whisper_bin_spec.empty()) {
                missing << "  - Whisper binary not found or not executable at: " << opts.whisper_bin_spec << "\n";
            } else {
                missing << "  - whisper-cli binary not found.\n"
                        << "    Run './setup.sh' (or 'make setup') in the blcap repository to clone and build whisper.cpp.\n";
            }
        }

        out.model_path = resolve_model_path(opts.model_spec);
        if (out.model_path.empty()) {
            if (!opts.model_spec.empty()) {
                missing << "  - Whisper model '" << opts.model_spec << "' was not found.\n"
                        << "    Download it with: ./download-ggml-model.sh " << opts.model_spec << "\n";
            } else {
                missing << "  - No Whisper GGML model (.bin) found in models/.\n"
                        << "    Run './setup.sh' or './download-ggml-model.sh base' to download a model.\n";
            }
        }
    }

    err_msg = missing.str();
    return err_msg.empty();
}

fs::path default_video_output_path(const fs::path& input_video)
{
    fs::path parent = input_video.parent_path();
    std::string stem = input_video.stem().string();
    if (stem.empty()) {
        stem = input_video.filename().string();
    }
    fs::path filename = stem + "_w_captions.mp4";
    return parent.empty() ? filename : (parent / filename);
}

std::string escape_ffmpeg_filter_path(const fs::path& path)
{
    // Normalize slashes and escape libavfilter special characters (\, ', :, [, ], ,, ;).
    std::string raw = path.generic_string();
    std::string escaped;
    escaped.reserve(raw.size() + 8);
    for (char c : raw) {
        if (c == '\\' || c == '\'' || c == ':' || c == '[' || c == ']' || c == ',' || c == ';') {
            escaped.push_back('\\');
        }
        escaped.push_back(c);
    }
    return escaped;
}

std::vector<std::string> build_extraction_args(
    const fs::path& ffmpeg_bin,
    const fs::path& video_path,
    const fs::path& wav_path)
{
    return {
        ffmpeg_bin.string(),
        "-y",
        "-i", video_path.string(),
        "-vn",
        "-acodec", "pcm_s16le",
        "-ar", "16000",
        "-ac", "1",
        wav_path.string()
    };
}

std::vector<std::string> build_whisper_args(
    const fs::path& whisper_bin,
    const fs::path& model_path,
    const fs::path& wav_path,
    const fs::path& output_prefix)
{
    return {
        whisper_bin.string(),
        "-m", model_path.string(),
        "-f", wav_path.string(),
        "-osrt",
        "-of", output_prefix.string()
    };
}

std::vector<std::string> build_soft_caption_args(
    const fs::path& ffmpeg_bin,
    const fs::path& video_path,
    const fs::path& srt_path,
    const fs::path& output_video)
{
    return {
        ffmpeg_bin.string(),
        "-y",
        "-i", video_path.string(),
        "-i", srt_path.string(),
        "-map", "0:v",
        "-map", "0:a?",
        "-map", "1:0",
        "-c:v", "copy",
        "-c:a", "copy",
        "-c:s", "mov_text",
        output_video.string()
    };
}

std::vector<std::string> build_burn_caption_args(
    const fs::path& ffmpeg_bin,
    const fs::path& video_path,
    const fs::path& srt_path,
    const fs::path& output_video,
    bool use_macos_hwaccel)
{
    std::string filter = "subtitles=" + escape_ffmpeg_filter_path(srt_path);
    std::vector<std::string> args = {ffmpeg_bin.string(), "-y"};
    if (use_macos_hwaccel) {
        args.push_back("-hwaccel");
        args.push_back("auto");
    }
    args.push_back("-i");
    args.push_back(video_path.string());
    args.push_back("-vf");
    args.push_back(filter);
    if (use_macos_hwaccel) {
        args.push_back("-c:v");
        args.push_back("h264_videotoolbox");
    }
    args.push_back("-c:a");
    args.push_back("copy");
    args.push_back(output_video.string());
    return args;
}

std::string format_str(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int size = vsnprintf(nullptr, 0, fmt, args);
    va_end(args);
    if (size < 0) return "";
    std::string buffer(static_cast<size_t>(size), '\0');
    va_list args2;
    va_start(args2, fmt);
    vsnprintf(&buffer[0], static_cast<size_t>(size) + 1, fmt, args2);
    va_end(args2);
    return buffer;
}

std::string read_file(const fs::path& filename)
{
    std::ifstream file(filename, std::ios::in | std::ios::binary);
    if (!file) {
        std::cerr << "Error opening file for reading: " << filename.string() << std::endl;
        std::exit(1);
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

void write_file(const fs::path& filename, str_arg text)
{
    if (filename.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(filename.parent_path(), ec);
    }
    std::ofstream file(filename, std::ios::out | std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "Error opening file for writing: " << filename.string() << std::endl;
        std::exit(1);
    }
    file << text;
}

std::string get_transcription(str_arg output)
{
    my::string temp = output;
    my::vector<my::string> lines = temp.split("\n");
    my::vector<my::string> matched;
    for (const my::string& line : lines) {
        const std::string& raw = line.str();
        // Match timestamp lines like: [00:00:00.000 --> 00:00:03.500]  text
        if (raw.starts_with("[") && raw.find("-->") != std::string::npos && raw.find("]") != std::string::npos) {
            matched.emplace(line);
        }
    }
    return matched.join("\n");
}

static my::string convert_line(const my::string& line, size_t current)
{
    size_t close_pos = line.str().find("]");
    if (close_pos == std::string::npos) return "";
    size_t end_bracket = close_pos + 1;
    my::string timestamp = line.str().substr(0, end_bracket);
    while (timestamp.contains(".")) {
        size_t pos = timestamp.str().find(".");
        timestamp[static_cast<int>(pos)] = ',';
    }
    timestamp = timestamp.str().substr(1, timestamp.size() - 2);
    my::string text = (end_bracket < line.size()) ? line.str().substr(end_bracket) : "";
    text = text.trim();
    return format_str("%zu\n%s\n%s", current, timestamp.str().c_str(), text.str().c_str());
}

std::string transcription_to_srt(str_arg transcript)
{
    if (!has_non_whitespace(transcript)) return "";
    my::string temp = transcript;
    my::vector<my::string> lines = temp.split("\n");
    size_t current = 1;
    my::vector<my::string> blocks;
    for (const my::string& line : lines) {
        if (!has_non_whitespace(line.str())) continue;
        my::string converted = convert_line(line, current++);
        if (!converted.empty()) {
            blocks.emplace(converted);
        }
    }
    return blocks.join("\n\n").trim().str() + "\n";
}

bool has_non_whitespace(str_arg text)
{
    return text.find_first_not_of(" \t\r\n") != std::string::npos;
}

void log_err_and_exit(str_arg text, str_arg err_message)
{
    std::cerr << "Error: " << text << std::endl;
    if (!err_message.empty()) {
        std::cerr << err_message << std::endl;
    }
    std::exit(1);
}
