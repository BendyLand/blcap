#pragma once

#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "mystl.hpp"
#include "os.hpp"

using str_arg = const std::string&;

struct CliOptions
{
    std::filesystem::path video_path;
    std::filesystem::path combine_srt_path;
    std::filesystem::path output_path;
    std::string model_spec;
    std::string whisper_bin_spec;
    bool burn = false;
    bool srt_only = false;
    bool combine = false;
    bool check_only = false;
    bool show_help = false;
};

struct ResolvedToolchain
{
    std::filesystem::path ffmpeg_bin;
    std::filesystem::path whisper_bin;
    std::filesystem::path model_path;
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
std::filesystem::path resolve_whisper_bin(const std::string& explicit_spec);
std::filesystem::path resolve_model_path(const std::string& explicit_spec);
bool verify_toolchain(const CliOptions& opts, bool need_whisper, ResolvedToolchain& out, std::string& err_msg);

std::filesystem::path default_video_output_path(const std::filesystem::path& input_video);
std::string escape_ffmpeg_filter_path(const std::filesystem::path& path);

std::vector<std::string> build_extraction_args(
    const std::filesystem::path& ffmpeg_bin,
    const std::filesystem::path& video_path,
    const std::filesystem::path& wav_path
);

std::vector<std::string> build_whisper_args(
    const std::filesystem::path& whisper_bin,
    const std::filesystem::path& model_path,
    const std::filesystem::path& wav_path,
    const std::filesystem::path& output_prefix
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
std::string get_transcription(str_arg output);
std::string transcription_to_srt(str_arg transcript);
bool has_non_whitespace(str_arg text);
void log_err_and_exit(str_arg text, str_arg err_message);
