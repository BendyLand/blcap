#pragma once

#include <cstdarg>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "mystl.hpp"
#include "os.hpp"

using str_arg = const std::string&;

enum class SubcommandMode
{
    Caption,
    Check,
    Setup,
    Models,
    Help
};

struct CliOptions
{
    SubcommandMode mode = SubcommandMode::Caption;
    std::filesystem::path video_path;
    std::filesystem::path combine_srt_path;
    std::filesystem::path output_path;
    std::string model_spec;
    std::string language = "en";
    std::string models_action = "list"; // list | download | remove | path
    std::string models_target;
    int threads = 0; // 0 = auto
    bool translate = false;
    bool burn = false;
    bool srt_only = false;
    bool combine = false;
    bool auto_setup = false;
    bool force_setup = false;
    bool skip_ffmpeg_setup = false;
    bool skip_model_setup = false;
};

struct ResolvedToolchain
{
    std::filesystem::path ffmpeg_bin;
    std::filesystem::path model_path;
};

struct TranscriptSegment
{
    int64_t t0_ms = 0;
    int64_t t1_ms = 0;
    std::string text;
};

struct TempWorkspace
{
    std::filesystem::path dir;
    explicit TempWorkspace();
    ~TempWorkspace();
    TempWorkspace(const TempWorkspace&) = delete;
    TempWorkspace& operator=(const TempWorkspace&) = delete;
};

void print_usage(std::ostream& out);
bool parse_cli(int argc, char** argv, CliOptions& opts, std::string& err_msg);

std::vector<std::filesystem::path> get_candidate_roots();
std::filesystem::path resolve_ffmpeg_bin();
std::filesystem::path resolve_model_path(const std::string& explicit_spec);
bool verify_toolchain(const CliOptions& opts, bool need_model, ResolvedToolchain& out, std::string& err_msg);

// Built-in setup & model management (downloads GGML models + standalone static FFmpeg when missing)
bool ensure_model_downloaded(const std::string& model_name, bool force, std::filesystem::path& out_path, std::string& err_msg);
bool ensure_ffmpeg_installed(bool force, std::filesystem::path& out_path, std::string& err_msg);
int run_setup_command(const CliOptions& opts);
int run_models_command(const CliOptions& opts);

// Embedded whisper.cpp audio loading & transcription
bool load_wav_pcm_f32(const std::filesystem::path& wav_path, std::vector<float>& out_pcm, std::string& err_msg);
bool transcribe_with_embedded_whisper(
    const std::filesystem::path& model_path,
    const std::filesystem::path& wav_path,
    const std::string& language,
    bool translate,
    int requested_threads,
    std::vector<TranscriptSegment>& out_segments,
    std::string& err_msg
);
std::string segments_to_srt(const std::vector<TranscriptSegment>& segments);
std::string segments_to_display(const std::vector<TranscriptSegment>& segments);

std::filesystem::path default_video_output_path(const std::filesystem::path& input_video);
std::string escape_ffmpeg_filter_path(const std::filesystem::path& path);

std::vector<std::string> build_extraction_args(
    const std::filesystem::path& ffmpeg_bin,
    const std::filesystem::path& video_path,
    const std::filesystem::path& wav_path
);

std::vector<std::string> build_soft_caption_args(
    const std::filesystem::path& ffmpeg_bin,
    const std::filesystem::path& video_path,
    const std::filesystem::path& srt_path,
    const std::filesystem::path& output_video
);

std::vector<std::string> build_burn_caption_args(
    const std::filesystem::path& ffmpeg_bin,
    const std::filesystem::path& video_path,
    const std::filesystem::path& srt_path,
    const std::filesystem::path& output_video,
    bool use_macos_hwaccel
);

std::string format_str(const char* fmt, ...);
std::string read_file(const std::filesystem::path& filename);
void write_file(const std::filesystem::path& filename, str_arg text);
bool has_non_whitespace(str_arg text);
void log_err_and_exit(str_arg text, str_arg err_message);
