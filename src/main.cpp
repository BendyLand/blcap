#include <filesystem>
#include <iostream>
#include <system_error>

#include "mystl.hpp"
#include "os.hpp"
#include "utils.hpp"
#include "whisper.h"

namespace fs = std::filesystem;

static int run_check(const CliOptions& opts)
{
    std::cout << "Checking blcap environment (" << OS::detect_os() << " " << OS::detect_arch() << ")...\n";

    ResolvedToolchain tools;
    std::string err_msg;
    bool ok = verify_toolchain(opts, /*need_model=*/true, tools, err_msg);

    std::cout << "  whisper     : embedded whisper.cpp v" << whisper_version() << " (in-process CPU engine)\n";
    std::cout << "  data dir    : " << OS::data_dir().string() << "\n";
    std::cout << "  ffmpeg      : " << (tools.ffmpeg_bin.empty() ? "MISSING" : tools.ffmpeg_bin.string()) << "\n";
    std::cout << "  model       : " << (tools.model_path.empty() ? "MISSING" : tools.model_path.string()) << "\n";

    if (!ok) {
        std::cerr << "\nSetup incomplete:\n" << err_msg;
        return 1;
    }

    std::cout << "\nAll dependencies ready! blcap is ready to use.\n";
    return 0;
}

static bool maybe_provision_missing_dependencies(const CliOptions& opts, bool need_model, ResolvedToolchain& tools, std::string& toolchain_err)
{
    if (verify_toolchain(opts, need_model, tools, toolchain_err)) {
        return true;
    }

    bool do_provision = opts.auto_setup;
    if (!do_provision && OS::is_stdin_tty()) {
        std::cerr << "Missing runtime assets:\n" << toolchain_err
                  << "\nDownload missing dependencies into " << OS::data_dir().string() << " now? [Y/n]: ";
        std::string reply;
        if (std::getline(std::cin, reply)) {
            std::string trimmed = my::string(reply).trim().to_lower().str();
            if (trimmed.empty() || trimmed == "y" || trimmed == "yes") {
                do_provision = true;
            }
        }
    }

    if (!do_provision) {
        return false;
    }

    std::string setup_err;
    if (tools.ffmpeg_bin.empty()) {
        if (!ensure_ffmpeg_installed(false, tools.ffmpeg_bin, setup_err)) {
            toolchain_err = "  - " + setup_err + "\n";
            return false;
        }
    }
    if (need_model && tools.model_path.empty()) {
        std::string wanted_model = opts.model_spec.empty() ? "base" : opts.model_spec;
        if (!ensure_model_downloaded(wanted_model, false, tools.model_path, setup_err)) {
            toolchain_err = "  - " + setup_err + "\n";
            return false;
        }
    }

    return verify_toolchain(opts, need_model, tools, toolchain_err);
}

int run(const CliOptions& opts)
{
    switch (opts.mode) {
        case SubcommandMode::Help:
            print_usage(std::cout);
            return 0;
        case SubcommandMode::Check:
            return run_check(opts);
        case SubcommandMode::Setup:
            return run_setup_command(opts);
        case SubcommandMode::Models:
            return run_models_command(opts);
        case SubcommandMode::Caption:
            break;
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
    if (!maybe_provision_missing_dependencies(opts, /*need_model=*/!opts.combine, tools, toolchain_err)) {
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
        std::cout << "Extracting 16 kHz audio from '" << opts.video_path.string() << "'..." << std::endl;
        auto extract_res = OS::run_process(build_extraction_args(tools.ffmpeg_bin, opts.video_path, temp_wav));
        if (extract_res.first != 0) {
            log_err_and_exit("There was a problem extracting audio from the video.", extract_res.second);
        }

        std::cout << "Transcribing audio with embedded Whisper (" << tools.model_path.filename().string() << ")..." << std::endl;
        std::vector<TranscriptSegment> segments;
        std::string whisper_err;
        if (!transcribe_with_embedded_whisper(
                tools.model_path,
                temp_wav,
                opts.language,
                opts.translate,
                opts.threads,
                segments,
                whisper_err))
        {
            log_err_and_exit("There was a problem running embedded Whisper transcription.", whisper_err);
        }

        std::string display = segments_to_display(segments);
        if (!display.empty()) {
            std::cout << "\nTranscription:\n" << display << "\n" << std::endl;
        }

        write_file(staged_srt, segments_to_srt(segments));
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
