#include "utils.hpp"
#include "whisper.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <thread>

namespace fs = std::filesystem;

namespace
{
struct KnownModelInfo
{
    const char* name;
    const char* approx_size;
    const char* description;
};

constexpr KnownModelInfo KNOWN_MODELS[] = {
    {"tiny.en",          "75 MB",   "Fastest English-only model"},
    {"tiny.en-q5_1",     "31 MB",   "Quantized English-only tiny model (smallest footprint)"},
    {"tiny",             "75 MB",   "Fastest multilingual model"},
    {"base.en",          "142 MB",  "Balanced English-only model"},
    {"base.en-q5_1",     "57 MB",   "Quantized English-only base model (fast & compact)"},
    {"base",             "142 MB",  "Default balanced multilingual model"},
    {"base-q5_1",        "57 MB",   "Quantized multilingual base model"},
    {"small.en",         "466 MB",  "Higher-accuracy English-only model"},
    {"small.en-q5_1",    "181 MB",  "Quantized English-only small model"},
    {"small",            "466 MB",  "Higher-accuracy multilingual model"},
    {"medium.en",        "1.5 GB",  "High-accuracy English-only model"},
    {"medium",           "1.5 GB",  "High-accuracy multilingual model"},
    {"large-v3-turbo",   "1.5 GB",  "Fast near-large-v3 multilingual accuracy"},
    {"large-v3-turbo-q5_0", "547 MB", "Quantized large-v3-turbo multilingual model"},
    {"large-v3",         "2.9 GB",  "Maximum-accuracy multilingual Whisper model"},
};

std::string strip_model_affixes(std::string spec)
{
    if (spec.rfind("ggml-", 0) == 0) {
        spec = spec.substr(5);
    }
    if (spec.size() > 4 && spec.substr(spec.size() - 4) == ".bin") {
        spec = spec.substr(0, spec.size() - 4);
    }
    return spec;
}

std::string normalize_model_filename(std::string spec)
{
    spec = strip_model_affixes(spec);
    return "ggml-" + spec + ".bin";
}

bool is_valid_model_file(const fs::path& p)
{
    std::error_code ec;
    return fs::is_regular_file(p, ec) && fs::file_size(p, ec) > 64 * 1024;
}

std::string format_srt_timestamp_ms(int64_t ms)
{
    if (ms < 0) ms = 0;
    int64_t hours = ms / 3600000;
    ms %= 3600000;
    int64_t mins = ms / 60000;
    ms %= 60000;
    int64_t secs = ms / 1000;
    int64_t millis = ms % 1000;
    return format_str("%02lld:%02lld:%02lld,%03lld",
                      static_cast<long long>(hours),
                      static_cast<long long>(mins),
                      static_cast<long long>(secs),
                      static_cast<long long>(millis));
}

std::string format_display_timestamp_ms(int64_t ms)
{
    if (ms < 0) ms = 0;
    int64_t hours = ms / 3600000;
    ms %= 3600000;
    int64_t mins = ms / 60000;
    ms %= 60000;
    int64_t secs = ms / 1000;
    int64_t millis = ms % 1000;
    return format_str("%02lld:%02lld:%02lld.%03lld",
                      static_cast<long long>(hours),
                      static_cast<long long>(mins),
                      static_cast<long long>(secs),
                      static_cast<long long>(millis));
}

bool download_url_to_file(const std::string& url, const fs::path& dest, std::string& err_msg)
{
    std::error_code ec;
    if (dest.has_parent_path()) {
        fs::create_directories(dest.parent_path(), ec);
    }

    fs::path tmp_dest = dest;
    tmp_dest += ".part." + std::to_string(OS::current_pid());
    fs::remove(tmp_dest, ec);

    int rc = -1;
    fs::path curl_bin = OS::find_in_path("curl");
    if (!curl_bin.empty()) {
        rc = OS::run_process_passthrough({
            curl_bin.string(),
            "-fL",
            "--retry", "3",
            "--connect-timeout", "20",
            "--progress-bar",
            "-o", tmp_dest.string(),
            url
        });
    } else {
        fs::path wget_bin = OS::find_in_path("wget");
        if (!wget_bin.empty()) {
            rc = OS::run_process_passthrough({
                wget_bin.string(),
                "--tries=3",
                "-O", tmp_dest.string(),
                url
            });
        } else {
#if defined(OS_WINDOWS)
            fs::path pwsh = OS::find_in_path("powershell");
            if (pwsh.empty()) pwsh = OS::find_in_path("pwsh");
            if (!pwsh.empty()) {
                std::string script =
                    "$ProgressPreference='SilentlyContinue'; "
                    "Invoke-WebRequest -UseBasicParsing -Uri '" + url + "' -OutFile '" + tmp_dest.string() + "'";
                rc = OS::run_process_passthrough({
                    pwsh.string(),
                    "-NoProfile",
                    "-ExecutionPolicy", "Bypass",
                    "-Command", script
                });
            }
#endif
        }
    }

    if (rc != 0 || !fs::is_regular_file(tmp_dest, ec) || fs::file_size(tmp_dest, ec) <= 1024) {
        fs::remove(tmp_dest, ec);
        err_msg = "Failed downloading '" + url + "' (ensure internet connectivity and curl/wget are available).";
        return false;
    }

    fs::remove(dest, ec);
    fs::rename(tmp_dest, dest, ec);
    if (ec) {
        fs::copy_file(tmp_dest, dest, fs::copy_options::overwrite_existing, ec);
        fs::remove(tmp_dest, ec);
        if (ec) {
            err_msg = "Failed moving downloaded file into '" + dest.string() + "': " + ec.message();
            return false;
        }
    }
    return true;
}

uint16_t read_u16_le(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void quiet_whisper_log(enum ggml_log_level level, const char* text, void* /*user_data*/)
{
    if (level >= GGML_LOG_LEVEL_ERROR && text) {
        std::cerr << text;
    }
}
} // namespace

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
    out << "Bland Caption Tool (blcap) - Built-in Whisper (" << whisper_version() << ") caption generator\n\n"
        << "Usage:\n"
        << "  blcap <video_file> [options]      Transcribe audio & embed or burn captions\n"
        << "  blcap setup [options]             Download/verify Whisper model & standalone FFmpeg\n"
        << "  blcap models [list|download|rm]   Manage local Whisper GGML models\n"
        << "  blcap --check                     Inspect embedded Whisper, FFmpeg, and model status\n\n"
        << "Captioning Options:\n"
        << "  -b, --burn                  Burn captions permanently into the video frames\n"
        << "  --srt-only                  Generate only the SRT subtitle file (default: transcript.srt)\n"
        << "  -c, --combine <srt_file>    Use an existing .srt file instead of transcribing audio\n"
        << "  -o, --output <path>         Write output video or SRT to <path>\n"
        << "  -m, --model <model>         Whisper model name (e.g. base, base.en-q5_1, small) or .bin path\n"
        << "  -l, --language <lang>       Spoken language code or 'auto' (default: en)\n"
        << "  --translate                 Translate non-English speech to English captions\n"
        << "  -t, --threads <N>           CPU threads for Whisper inference (default: auto)\n"
        << "  --auto-setup                Automatically download missing FFmpeg/model without prompting\n\n"
        << "Setup & Model Commands:\n"
        << "  blcap setup [--model <name>] [--force] [--no-ffmpeg] [--no-model]\n"
        << "  blcap models list                 Show available & installed Whisper models\n"
        << "  blcap models download <name>      Download a specific Whisper model (e.g. small.en-q5_1)\n"
        << "  blcap models remove <name>        Delete a downloaded local Whisper model\n"
        << "  blcap models path                 Print local blcap data directory\n\n"
        << "Examples:\n"
        << "  blcap setup\n"
        << "  blcap example.mp4\n"
        << "  blcap example.mp4 --burn\n"
        << "  blcap example.mp4 --srt-only\n"
        << "  blcap example.mp4 --combine transcript.srt --burn\n"
        << "  blcap example.mp4 --model small.en-q5_1 -o captioned.mp4\n";
}

bool parse_cli(int argc, char** argv, CliOptions& opts, std::string& err_msg)
{
    int idx = 1;
    if (idx < argc) {
        std::string first = argv[idx];
        if (first == "setup" || first == "--setup") {
            opts.mode = SubcommandMode::Setup;
            idx++;
        } else if (first == "models" || first == "--models") {
            opts.mode = SubcommandMode::Models;
            idx++;
            if (idx < argc && argv[idx][0] != '-') {
                std::string act = argv[idx];
                if (act == "list" || act == "ls") {
                    opts.models_action = "list";
                    idx++;
                } else if (act == "download" || act == "pull" || act == "get" || act == "add") {
                    opts.models_action = "download";
                    idx++;
                    if (idx >= argc) {
                        err_msg = "'blcap models download' requires a model name (e.g. base, small.en-q5_1).";
                        return false;
                    }
                    opts.models_target = argv[idx++];
                } else if (act == "remove" || act == "rm" || act == "delete") {
                    opts.models_action = "remove";
                    idx++;
                    if (idx >= argc) {
                        err_msg = "'blcap models remove' requires a model name.";
                        return false;
                    }
                    opts.models_target = argv[idx++];
                } else if (act == "path" || act == "dir") {
                    opts.models_action = "path";
                    idx++;
                } else {
                    // Convenience: `blcap models small.en` downloads `small.en`
                    opts.models_action = "download";
                    opts.models_target = act;
                    idx++;
                }
            }
        } else if (first == "check" || first == "--check") {
            opts.mode = SubcommandMode::Check;
            idx++;
        } else if (first == "help" || first == "-h" || first == "--help") {
            opts.mode = SubcommandMode::Help;
            return true;
        }
    }

    for (int i = idx; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            opts.mode = SubcommandMode::Help;
            return true;
        }
        if (arg == "--check") {
            opts.mode = SubcommandMode::Check;
        } else if (arg == "--setup") {
            opts.mode = SubcommandMode::Setup;
        } else if (arg == "--burn" || arg == "-b") {
            opts.burn = true;
        } else if (arg == "--srt-only") {
            opts.srt_only = true;
        } else if (arg == "--translate") {
            opts.translate = true;
        } else if (arg == "--auto-setup" || arg == "-y" || arg == "--yes") {
            opts.auto_setup = true;
        } else if (arg == "--force" || arg == "-f") {
            opts.force_setup = true;
        } else if (arg == "--no-ffmpeg") {
            opts.skip_ffmpeg_setup = true;
        } else if (arg == "--no-model") {
            opts.skip_model_setup = true;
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
        } else if (arg == "-l" || arg == "--language" || arg == "--lang") {
            if (i + 1 >= argc) {
                err_msg = "Option '" + arg + "' requires a language code (e.g. en, es, auto).";
                return false;
            }
            opts.language = argv[++i];
        } else if (arg == "-t" || arg == "--threads") {
            if (i + 1 >= argc) {
                err_msg = "Option '" + arg + "' requires a positive thread count.";
                return false;
            }
            opts.threads = std::atoi(argv[++i]);
            if (opts.threads < 0) opts.threads = 0;
        } else if (arg.size() > 1 && arg[0] == '-') {
            err_msg = "Unknown option: '" + arg + "'. Run 'blcap --help' for usage.";
            return false;
        } else if (opts.mode == SubcommandMode::Setup && opts.model_spec.empty()) {
            opts.model_spec = arg;
        } else if (opts.video_path.empty()) {
            opts.video_path = arg;
        } else {
            err_msg = "Unexpected extra argument: '" + arg + "'.";
            return false;
        }
    }

    if (opts.mode != SubcommandMode::Caption) {
        return true;
    }

    if (opts.video_path.empty()) {
        err_msg = "Missing <video_file> argument. Run 'blcap --help' for usage (or 'blcap setup' to install models/FFmpeg).";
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

    add_unique_dir(roots, OS::data_dir());

    std::string user_home = OS::get_env("HOME");
    if (!user_home.empty()) {
        add_unique_dir(roots, fs::path(user_home) / ".local" / "share" / "blcap");
    }

    fs::path exe = OS::executable_path();
    if (!exe.empty()) {
        fs::path exe_dir = exe.parent_path();
        add_unique_dir(roots, exe_dir);
        add_unique_dir(roots, exe_dir.parent_path());
    }

    std::error_code ec;
    add_unique_dir(roots, fs::current_path(ec));

    return roots;
}

fs::path resolve_ffmpeg_bin()
{
    std::string env_ff = OS::get_env("BLCAP_FFMPEG_BIN");
    if (!env_ff.empty()) {
        fs::path from_path = OS::find_in_path(env_ff);
        if (!from_path.empty()) return from_path;
        if (OS::is_executable(fs::path(env_ff))) return fs::path(env_ff);
    }

    // 1. Prefer system/user PATH ffmpeg when already installed
    fs::path sys_ff = OS::find_in_path("ffmpeg");
    if (!sys_ff.empty()) {
        return sys_ff;
    }

    // 2. Check blcap's managed local bin directory (~/.local/share/blcap/bin/ffmpeg[.exe])
#if defined(OS_WINDOWS)
    const char* exe_name = "ffmpeg.exe";
#else
    const char* exe_name = "ffmpeg";
#endif
    for (const fs::path& root : get_candidate_roots()) {
        fs::path managed = root / "bin" / exe_name;
        if (OS::is_executable(managed)) {
            return managed;
        }
        fs::path direct = root / exe_name;
        if (OS::is_executable(direct)) {
            return direct;
        }
    }

    return {};
}

fs::path resolve_model_path(const std::string& explicit_spec)
{
    std::string spec = explicit_spec.empty() ? OS::get_env("BLCAP_MODEL") : explicit_spec;
    const std::vector<fs::path> model_subdirs = {
        "models",
        ".",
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
                fs::path candidate = (sub == ".") ? (root / filename) : (root / sub / filename);
                if (is_valid_model_file(candidate)) {
                    return candidate;
                }
            }
        }
        return {};
    }

    const std::vector<std::string> preferred_models = {
        "ggml-base.en.bin",
        "ggml-base.en-q5_1.bin",
        "ggml-base.bin",
        "ggml-base-q5_1.bin",
        "ggml-small.en.bin",
        "ggml-small.en-q5_1.bin",
        "ggml-small.bin",
        "ggml-tiny.en.bin",
        "ggml-tiny.en-q5_1.bin",
        "ggml-tiny.bin",
        "ggml-large-v3-turbo-q5_0.bin",
        "ggml-large-v3-turbo.bin",
        "ggml-medium.en.bin",
        "ggml-medium.bin",
        "ggml-large-v3.bin",
    };

    const std::vector<fs::path> roots = get_candidate_roots();
    for (const std::string& model_file : preferred_models) {
        for (const fs::path& root : roots) {
            for (const fs::path& sub : model_subdirs) {
                fs::path candidate = (sub == ".") ? (root / model_file) : (root / sub / model_file);
                if (is_valid_model_file(candidate)) {
                    return candidate;
                }
            }
        }
    }

    std::error_code ec;
    for (const fs::path& root : roots) {
        fs::path dir = root / "models";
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

    return {};
}

bool verify_toolchain(const CliOptions& opts, bool need_model, ResolvedToolchain& out, std::string& err_msg)
{
    std::ostringstream missing;

    out.ffmpeg_bin = resolve_ffmpeg_bin();
    if (out.ffmpeg_bin.empty()) {
        missing << "  - FFmpeg ('ffmpeg') was not found on PATH or in " << (OS::data_dir() / "bin").string() << ".\n"
                << "    Run 'blcap setup' to automatically download a standalone FFmpeg binary (no sudo needed).\n";
    }

    if (need_model) {
        out.model_path = resolve_model_path(opts.model_spec);
        if (out.model_path.empty()) {
            std::string wanted = opts.model_spec.empty() ? "base" : strip_model_affixes(opts.model_spec);
            missing << "  - Whisper GGML model '" << wanted << "' was not found.\n"
                    << "    Run 'blcap setup --model " << wanted << "' (or 'blcap models download " << wanted << "') to fetch it.\n";
        }
    }

    err_msg = missing.str();
    return err_msg.empty();
}

bool ensure_model_downloaded(const std::string& model_spec, bool force, fs::path& out_path, std::string& err_msg)
{
    std::string clean_name = strip_model_affixes(model_spec.empty() ? "base" : model_spec);
    if (!force) {
        fs::path existing = resolve_model_path(clean_name);
        if (!existing.empty()) {
            out_path = existing;
            return true;
        }
    }

    fs::path models_dir = OS::data_dir() / "models";
    std::string filename = normalize_model_filename(clean_name);
    fs::path dest = models_dir / filename;
    std::string url = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + filename;

    std::cout << "==> Downloading Whisper model '" << clean_name << "' -> " << dest.string() << " ...\n";
    if (!download_url_to_file(url, dest, err_msg)) {
        return false;
    }

    if (!is_valid_model_file(dest)) {
        std::error_code ec;
        fs::remove(dest, ec);
        err_msg = "Downloaded model file '" + filename + "' appears incomplete or invalid.";
        return false;
    }

    out_path = dest;
    std::cout << "==> Model ready: " << dest.string() << "\n";
    return true;
}

bool ensure_ffmpeg_installed(bool force, fs::path& out_path, std::string& err_msg)
{
    if (!force) {
        fs::path existing = resolve_ffmpeg_bin();
        if (!existing.empty()) {
            out_path = existing;
            return true;
        }
    }

    std::string os_name = OS::detect_os();
    std::string arch_name = OS::detect_arch();

#if defined(OS_WINDOWS)
    fs::path dest = OS::data_dir() / "bin" / "ffmpeg.exe";
#else
    fs::path dest = OS::data_dir() / "bin" / "ffmpeg";
#endif

    std::string direct_url;
    std::string zip_url;

    if (os_name == "Linux" && arch_name == "x86_64") {
        direct_url = "https://github.com/eugeneware/ffmpeg-static/releases/download/b6.1.1/ffmpeg-linux-x64";
    } else if (os_name == "Linux" && arch_name == "arm64") {
        direct_url = "https://github.com/eugeneware/ffmpeg-static/releases/download/b6.1.1/ffmpeg-linux-arm64";
    } else if (os_name == "macOS" && arch_name == "x86_64") {
        direct_url = "https://github.com/eugeneware/ffmpeg-static/releases/download/b6.1.1/ffmpeg-darwin-x64";
    } else if (os_name == "macOS" && arch_name == "arm64") {
        direct_url = "https://github.com/eugeneware/ffmpeg-static/releases/download/b6.1.1/ffmpeg-darwin-arm64";
    } else if (os_name == "Windows" && arch_name == "x86_64") {
        direct_url = "https://github.com/eugeneware/ffmpeg-static/releases/download/b6.1.1/ffmpeg-win32-x64";
    } else if (os_name == "Windows" && arch_name == "arm64") {
        zip_url = "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-winarm64-gpl.zip";
    } else {
        err_msg = "No prebuilt static FFmpeg binary configured for " + os_name + "-" + arch_name +
                  ". Please install 'ffmpeg' via your system package manager.";
        return false;
    }

    if (!direct_url.empty()) {
        std::cout << "==> Downloading standalone static FFmpeg (" << os_name << " " << arch_name
                  << ") -> " << dest.string() << " ...\n";
        if (!download_url_to_file(direct_url, dest, err_msg)) {
            return false;
        }
        OS::make_executable(dest);
    } else if (!zip_url.empty()) {
        TempWorkspace tmp;
        fs::path archive = tmp.dir / "ffmpeg-winarm64.zip";
        std::cout << "==> Downloading standalone FFmpeg archive (" << os_name << " " << arch_name << ") ...\n";
        if (!download_url_to_file(zip_url, archive, err_msg)) {
            return false;
        }
        fs::path extract_dir = tmp.dir / "extracted";
        std::error_code ec;
        fs::create_directories(extract_dir, ec);

        fs::path tar_bin = OS::find_in_path("tar");
        int rc = -1;
        if (!tar_bin.empty()) {
            rc = OS::run_process({tar_bin.string(), "-xf", archive.string(), "-C", extract_dir.string()}).first;
        } else {
            fs::path pwsh = OS::find_in_path("powershell");
            if (!pwsh.empty()) {
                rc = OS::run_process({
                    pwsh.string(), "-NoProfile", "-Command",
                    "Expand-Archive -Force -Path '" + archive.string() + "' -DestinationPath '" + extract_dir.string() + "'"
                }).first;
            }
        }
        if (rc != 0) {
            err_msg = "Failed extracting downloaded FFmpeg zip archive.";
            return false;
        }

        fs::path found_exe;
        for (const auto& entry : fs::recursive_directory_iterator(extract_dir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().filename() == "ffmpeg.exe") {
                found_exe = entry.path();
                break;
            }
        }
        if (found_exe.empty()) {
            err_msg = "Could not find ffmpeg.exe inside downloaded archive.";
            return false;
        }
        fs::create_directories(dest.parent_path(), ec);
        fs::copy_file(found_exe, dest, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            err_msg = "Failed installing ffmpeg.exe to '" + dest.string() + "': " + ec.message();
            return false;
        }
    }

    auto ver_check = OS::run_process({dest.string(), "-version"});
    if (ver_check.first != 0) {
        err_msg = "Downloaded FFmpeg binary at '" + dest.string() + "' failed verification.";
        return false;
    }

    out_path = dest;
    std::cout << "==> FFmpeg ready: " << dest.string() << "\n";
    return true;
}

int run_setup_command(const CliOptions& opts)
{
    std::string target_model = opts.model_spec.empty() ? "base" : strip_model_affixes(opts.model_spec);
    std::cout << "Setting up blcap in " << OS::data_dir().string() << " (" << OS::detect_os() << " " << OS::detect_arch() << ")...\n"
              << "  Whisper engine : embedded whisper.cpp v" << whisper_version() << " (in-process)\n";

    std::string err_msg;
    if (!opts.skip_ffmpeg_setup) {
        fs::path ff_path;
        if (!ensure_ffmpeg_installed(opts.force_setup, ff_path, err_msg)) {
            std::cerr << "Error setting up FFmpeg: " << err_msg << "\n";
            return 1;
        }
        std::cout << "  FFmpeg         : " << ff_path.string() << "\n";
    }

    if (!opts.skip_model_setup) {
        fs::path model_path;
        if (!ensure_model_downloaded(target_model, opts.force_setup, model_path, err_msg)) {
            std::cerr << "Error setting up Whisper model: " << err_msg << "\n";
            return 1;
        }
        std::cout << "  Whisper model  : " << model_path.string() << "\n";
    }

    std::cout << "\nblcap setup is complete and ready to caption videos!\n";
    return 0;
}

int run_models_command(const CliOptions& opts)
{
    fs::path data_root = OS::data_dir();
    fs::path models_dir = data_root / "models";

    if (opts.models_action == "path") {
        std::cout << models_dir.string() << "\n";
        return 0;
    }

    if (opts.models_action == "download") {
        fs::path out_path;
        std::string err;
        if (!ensure_model_downloaded(opts.models_target, opts.force_setup, out_path, err)) {
            std::cerr << "Error: " << err << "\n";
            return 1;
        }
        return 0;
    }

    if (opts.models_action == "remove") {
        std::string clean = strip_model_affixes(opts.models_target);
        fs::path existing = resolve_model_path(clean);
        if (existing.empty()) {
            std::cerr << "Model '" << clean << "' is not currently installed.\n";
            return 1;
        }
        std::error_code ec;
        fs::remove(existing, ec);
        if (ec) {
            std::cerr << "Error removing '" << existing.string() << "': " << ec.message() << "\n";
            return 1;
        }
        std::cout << "Removed model: " << existing.string() << "\n";
        return 0;
    }

    // Default: list models
    std::cout << "Model storage directory: " << models_dir.string() << "\n\n";
    std::cout << "  " << std::left << std::setw(22) << "MODEL"
              << std::setw(10) << "SIZE"
              << std::setw(13) << "STATUS"
              << "DESCRIPTION\n";
    std::cout << "  " << std::left << std::setw(22) << "-----"
              << std::setw(10) << "----"
              << std::setw(13) << "------"
              << "-----------\n";

    for (const auto& m : KNOWN_MODELS) {
        fs::path found = resolve_model_path(m.name);
        std::cout << "  " << std::left << std::setw(22) << m.name
                  << std::setw(10) << m.approx_size
                  << std::setw(13) << (found.empty() ? "available" : "installed")
                  << m.description << "\n";
    }
    std::cout << "\nDownload any model with: blcap models download <model>\n";
    return 0;
}

bool load_wav_pcm_f32(const fs::path& wav_path, std::vector<float>& out_pcm, std::string& err_msg)
{
    out_pcm.clear();
    std::ifstream file(wav_path, std::ios::binary);
    if (!file) {
        err_msg = "Unable to open extracted WAV file: " + wav_path.string();
        return false;
    }

    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < 44 ||
        std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
    {
        err_msg = "Invalid WAV container produced during audio extraction.";
        return false;
    }

    uint16_t audio_format = 0;
    uint16_t num_channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    const uint8_t* data_ptr = nullptr;
    size_t data_bytes = 0;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* chunk_hdr = bytes.data() + pos;
        uint32_t chunk_sz = read_u32_le(chunk_hdr + 4);
        pos += 8;
        size_t avail = bytes.size() - pos;

        if (std::memcmp(chunk_hdr, "fmt ", 4) == 0) {
            if (avail < 16 || chunk_sz < 16) {
                err_msg = "Truncated WAV fmt chunk.";
                return false;
            }
            audio_format = read_u16_le(bytes.data() + pos);
            num_channels = read_u16_le(bytes.data() + pos + 2);
            sample_rate = read_u32_le(bytes.data() + pos + 4);
            bits_per_sample = read_u16_le(bytes.data() + pos + 14);
            if (audio_format == 0xFFFE && chunk_sz >= 40 && avail >= 40) {
                // WAVE_FORMAT_EXTENSIBLE subformat GUID first 2 bytes
                audio_format = read_u16_le(bytes.data() + pos + 24);
            }
        } else if (std::memcmp(chunk_hdr, "data", 4) == 0) {
            data_ptr = bytes.data() + pos;
            // Handle 0xFFFFFFFF streaming WAV data size emitted by FFmpeg on large files
            data_bytes = (chunk_sz == 0xFFFFFFFFu || chunk_sz > avail) ? avail : static_cast<size_t>(chunk_sz);
            break;
        }

        if (chunk_sz > avail) break;
        pos += chunk_sz + (chunk_sz & 1u);
    }

    if (!data_ptr || num_channels == 0) {
        err_msg = "WAV file missing PCM audio data.";
        return false;
    }
    if (sample_rate != WHISPER_SAMPLE_RATE) {
        err_msg = "Expected 16000 Hz WAV audio for Whisper, got " + std::to_string(sample_rate) + " Hz.";
        return false;
    }

    if (audio_format == 1 && bits_per_sample == 16) {
        size_t frame_bytes = static_cast<size_t>(num_channels) * 2;
        size_t frames = data_bytes / frame_bytes;
        out_pcm.resize(frames);
        for (size_t i = 0; i < frames; ++i) {
            float sum = 0.0f;
            for (uint16_t ch = 0; ch < num_channels; ++ch) {
                const uint8_t* sp = data_ptr + i * frame_bytes + ch * 2;
                int16_t sample = static_cast<int16_t>(read_u16_le(sp));
                sum += static_cast<float>(sample) / 32768.0f;
            }
            out_pcm[i] = sum / static_cast<float>(num_channels);
        }
        return true;
    }

    if (audio_format == 3 && bits_per_sample == 32) {
        size_t frame_bytes = static_cast<size_t>(num_channels) * 4;
        size_t frames = data_bytes / frame_bytes;
        out_pcm.resize(frames);
        for (size_t i = 0; i < frames; ++i) {
            float sum = 0.0f;
            for (uint16_t ch = 0; ch < num_channels; ++ch) {
                float sample = 0.0f;
                std::memcpy(&sample, data_ptr + i * frame_bytes + ch * 4, sizeof(float));
                sum += sample;
            }
            out_pcm[i] = sum / static_cast<float>(num_channels);
        }
        return true;
    }

    err_msg = "Unsupported WAV sample encoding (format=" + std::to_string(audio_format) +
              ", bits=" + std::to_string(bits_per_sample) + ").";
    return false;
}

bool transcribe_with_embedded_whisper(
    const fs::path& model_path,
    const fs::path& wav_path,
    const std::string& language,
    bool translate,
    int requested_threads,
    std::vector<TranscriptSegment>& out_segments,
    std::string& err_msg)
{
    out_segments.clear();

    std::vector<float> pcmf32;
    if (!load_wav_pcm_f32(wav_path, pcmf32, err_msg)) {
        return false;
    }
    if (pcmf32.empty()) {
        return true;
    }

    whisper_log_set(quiet_whisper_log, nullptr);

    whisper_context_params cparams = whisper_context_default_params();
    cparams.use_gpu = false;
    cparams.flash_attn = false;

    std::string model_str = model_path.string();
    whisper_context* ctx = whisper_init_from_file_with_params(model_str.c_str(), cparams);
    if (!ctx) {
        err_msg = "Failed loading Whisper GGML model from '" + model_str + "'.";
        return false;
    }

    int n_threads = requested_threads;
    if (n_threads <= 0) {
        unsigned int hw = std::thread::hardware_concurrency();
        n_threads = hw > 1 ? static_cast<int>(std::min(hw, 8u)) : 4;
    }

    whisper_full_params wparams = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    wparams.n_threads = n_threads;
    wparams.translate = translate;
    wparams.print_realtime = false;
    wparams.print_progress = false;
    wparams.print_timestamps = false;
    wparams.print_special = false;

    std::string lang = language;
    if (!whisper_is_multilingual(ctx)) {
        lang = "en";
        wparams.translate = false;
    }
    if (lang.empty() || lang == "auto") {
        wparams.language = "auto";
        wparams.detect_language = false;
    } else {
        wparams.language = lang.c_str();
    }

    int rc = whisper_full(ctx, wparams, pcmf32.data(), static_cast<int>(pcmf32.size()));
    if (rc != 0) {
        whisper_free(ctx);
        err_msg = "Whisper inference failed with error code " + std::to_string(rc) + ".";
        return false;
    }

    const int n_segments = whisper_full_n_segments(ctx);
    out_segments.reserve(static_cast<size_t>(std::max(0, n_segments)));
    for (int i = 0; i < n_segments; ++i) {
        const char* raw_text = whisper_full_get_segment_text(ctx, i);
        if (!raw_text) continue;
        std::string trimmed = my::string(raw_text).trim().str();
        if (trimmed.empty()) continue;

        TranscriptSegment seg;
        // whisper_full_get_segment_t0/t1 return timestamps in centiseconds (10 ms units)
        seg.t0_ms = whisper_full_get_segment_t0(ctx, i) * 10;
        seg.t1_ms = whisper_full_get_segment_t1(ctx, i) * 10;
        if (seg.t1_ms <= seg.t0_ms) {
            seg.t1_ms = seg.t0_ms + 500;
        }
        seg.text = std::move(trimmed);
        out_segments.push_back(std::move(seg));
    }

    whisper_free(ctx);
    return true;
}

std::string segments_to_srt(const std::vector<TranscriptSegment>& segments)
{
    if (segments.empty()) return "";
    std::ostringstream oss;
    for (size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) oss << "\n";
        oss << (i + 1) << "\n"
            << format_srt_timestamp_ms(segments[i].t0_ms) << " --> "
            << format_srt_timestamp_ms(segments[i].t1_ms) << "\n"
            << segments[i].text << "\n";
    }
    return oss.str();
}

std::string segments_to_display(const std::vector<TranscriptSegment>& segments)
{
    std::ostringstream oss;
    for (size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) oss << "\n";
        oss << "[" << format_display_timestamp_ms(segments[i].t0_ms)
            << " --> " << format_display_timestamp_ms(segments[i].t1_ms)
            << "]  " << segments[i].text;
    }
    return oss.str();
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
        "-hide_banner",
        "-loglevel", "error",
        "-i", video_path.string(),
        "-vn",
        "-acodec", "pcm_s16le",
        "-ar", "16000",
        "-ac", "1",
        wav_path.string()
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
        "-hide_banner",
        "-loglevel", "error",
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
    std::vector<std::string> args = {ffmpeg_bin.string(), "-y", "-hide_banner", "-loglevel", "error"};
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
