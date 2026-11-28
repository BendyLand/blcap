#include <filesystem>
#include <iostream>
#include <system_error>

#include "mystl.hpp"
#include "os.hpp"
#include "utils.hpp"

namespace fs = std::filesystem;

static int run_check(const CliOptions& opts)
{
    std::cout << "Checking blcap environment (" << OS::detect_os() << ")...\n";

    ResolvedToolchain tools;
    std::string err_msg;
    bool ok = verify_toolchain(opts, /*need_whisper=*/true, tools, err_msg);

    std::cout << "  ffmpeg      : " << (tools.ffmpeg_bin.empty() ? "MISSING" : tools.ffmpeg_bin.string()) << "\n";
    std::cout << "  whisper-cli : " << (tools.whisper_bin.empty() ? "MISSING" : tools.whisper_bin.string()) << "\n";
    std::cout << "  model       : " << (tools.model_path.empty() ? "MISSING" : tools.model_path.string()) << "\n";

    if (!ok) {
        std::cerr << "\nSetup incomplete:\n" << err_msg;
        return 1;
    }

    std::cout << "\nAll dependencies found! blcap is ready to use.\n";
    return 0;
}

int run(const CliOptions& opts)
{
    if (opts.show_help) {
        print_usage(std::cout);
        return 0;
    }

    if (opts.check_only) {
        return run_check(opts);
    }

    std::error_code ec;
    if (!fs::exists(opts.video_path, ec) || !fs::is_regular_file(opts.video_path, ec)) {
        std::cerr << "Error: Video file not found: " << opts.video_path.string() << std::endl;
        return 1;
    }

    if (opts.combine && (!fs::exists(opts.combine_srt_path, ec) || !fs::is_regular_file(opts.combine_srt_path, ec))) {
        std::cerr << "Error: Subtitle file not found: " << opts.combine_srt_path.string() << std::endl;
        return 1;
    }

    ResolvedToolchain tools;
    std::string toolchain_err;
    if (!verify_toolchain(opts, /*need_whisper=*/!opts.combine, tools, toolchain_err)) {
        std::cerr << "Error: Missing required dependencies:\n" << toolchain_err;
        return 1;
    }

    TempWorkspace workspace;
    if (workspace.dir.empty()) {
        std::cerr << "Error: Unable to create temporary workspace directory." << std::endl;
        return 1;
    }

    fs::path staged_srt = workspace.dir / "transcript.srt";

    if (opts.combine) {
        fs::copy_file(opts.combine_srt_path, staged_srt, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::cerr << "Error: Unable to read subtitle file '" << opts.combine_srt_path.string()
                      << "': " << ec.message() << std::endl;
            return 1;
        }
    } else {
        fs::path temp_wav = workspace.dir / "audio.wav";
        std::cout << "Extracting audio from '" << opts.video_path.string() << "'..." << std::endl;
        auto extract_res = OS::run_process(build_extraction_args(tools.ffmpeg_bin, opts.video_path, temp_wav));
        if (extract_res.first != 0) {
            log_err_and_exit("There was a problem extracting audio from the video.", extract_res.second);
        }

        fs::path srt_prefix = workspace.dir / "transcript";
        std::cout << "Transcribing audio with Whisper (" << tools.model_path.filename().string() << ")..." << std::endl;
        auto whisper_res = OS::run_process(
            build_whisper_args(tools.whisper_bin, tools.model_path, temp_wav, srt_prefix)
        );
        if (whisper_res.first != 0) {
            log_err_and_exit("There was a problem running Whisper.", whisper_res.second);
        }

        std::string raw_lines = get_transcription(whisper_res.second);
        if (!raw_lines.empty()) {
            std::cout << "\nTranscription:\n" << raw_lines << "\n" << std::endl;
        }

        // Fallback in case a custom whisper binary did not emit <prefix>.srt via -osrt
        if (!fs::exists(staged_srt, ec)) {
            std::string converted = transcription_to_srt(raw_lines);
            write_file(staged_srt, converted);
        }
    }

    if (opts.srt_only) {
        fs::path srt_out = opts.output_path.empty() ? fs::path("transcript.srt") : opts.output_path;
        if (srt_out.has_parent_path()) {
            fs::create_directories(srt_out.parent_path(), ec);
        }
        fs::copy_file(staged_srt, srt_out, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::cerr << "Error: Failed to write SRT output to '" << srt_out.string() << "': " << ec.message() << std::endl;
            return 1;
        }
        std::cout << "Captions written to '" << srt_out.string() << "'!" << std::endl;
        return 0;
    }

    std::string srt_contents = read_file(staged_srt);
    if (!has_non_whitespace(srt_contents)) {
        std::cerr << "Warning: Subtitle transcript is empty (no speech detected). No captions to embed." << std::endl;
        return 1;
    }

    fs::path output_video = opts.output_path.empty()
        ? default_video_output_path(opts.video_path)
        : opts.output_path;

    if (fs::weakly_canonical(output_video, ec) == fs::weakly_canonical(opts.video_path, ec) && !ec) {
        std::cerr << "Error: Output path cannot be identical to input video path (" << output_video.string() << ")." << std::endl;
        return 1;
    }

    if (output_video.has_parent_path()) {
        fs::create_directories(output_video.parent_path(), ec);
    }

    std::pair<int, std::string> caption_res;
    if (opts.burn) {
        std::cout << "Burning captions into video..." << std::endl;
#if defined(OS_MACOS)
        caption_res = OS::run_process(
            build_burn_caption_args(tools.ffmpeg_bin, opts.video_path, staged_srt, output_video, /*use_macos_hwaccel=*/true)
        );
        if (caption_res.first != 0) {
            std::cerr << "Hardware encoder unavailable; retrying with software encoding..." << std::endl;
            caption_res = OS::run_process(
                build_burn_caption_args(tools.ffmpeg_bin, opts.video_path, staged_srt, output_video, /*use_macos_hwaccel=*/false)
            );
        }
#else
        caption_res = OS::run_process(
            build_burn_caption_args(tools.ffmpeg_bin, opts.video_path, staged_srt, output_video, /*use_macos_hwaccel=*/false)
        );
#endif
    } else {
        std::cout << "Embedding soft captions..." << std::endl;
        caption_res = OS::run_process(
            build_soft_caption_args(tools.ffmpeg_bin, opts.video_path, staged_srt, output_video)
        );
    }

    if (caption_res.first != 0) {
        log_err_and_exit("An error occurred when adding captions.", caption_res.second);
    }

    std::cout << "Captions added successfully: " << output_video.string() << std::endl;
    return 0;
}

int main(int argc, char** argv)
{
    if (argc <= 1) {
        print_usage(std::cout);
        return 1;
    }

    CliOptions opts;
    std::string err_msg;
    if (!parse_cli(argc, argv, opts, err_msg)) {
        std::cerr << "Error: " << err_msg << std::endl;
        return 1;
    }

    return run(opts);
}
