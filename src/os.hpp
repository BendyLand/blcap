#pragma once

#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32) || defined(_WIN64) || defined(__MINGW32__) || defined(__CYGWIN__)
    #define OS_WINDOWS
#elif defined(__APPLE__) || defined(__MACH__)
    #define OS_MACOS
#elif defined(__linux__)
    #define OS_LINUX
#elif defined(__FreeBSD__)
    #define OS_FREEBSD
#elif defined(__unix__)
    #define OS_UNIX
#else
    #define OS_UNKNOWN
#endif

#if defined(OS_MACOS) || defined(OS_LINUX) || defined(OS_UNIX) || defined(OS_FREEBSD)
    #include <sys/wait.h>
    #include <unistd.h>
    #define OS_UNIX_LIKE
#endif

#if defined(OS_MACOS)
    #include <mach-o/dyld.h>
#endif

#if defined(OS_FREEBSD)
    #include <sys/sysctl.h>
#endif

#if defined(OS_WINDOWS)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#endif

class OS
{
public:
    static std::string detect_os();
    static std::string detect_arch();
    static std::filesystem::path data_dir();
    static std::filesystem::path executable_path();
    static std::filesystem::path find_in_path(const std::string& binary_name);
    static bool is_executable(const std::filesystem::path& path);
    static bool make_executable(const std::filesystem::path& path);
    static bool is_stdin_tty();
    static std::string get_env(const char* name);
    static unsigned long current_pid();

    // Executes an argument vector and captures combined stdout + stderr.
    static std::pair<int, std::string> run_process(const std::vector<std::string>& args);

    // Executes an argument vector inheriting the parent terminal's stdout/stderr (for progress bars).
    static int run_process_passthrough(const std::vector<std::string>& args);

    // Legacy string overload preserved for compatibility.
    static std::pair<int, std::string> run_command(const std::string& cmd);

private:
#if defined(OS_UNIX_LIKE)
    static std::pair<int, std::string> run_process_unix(const std::vector<std::string>& args);
    static int run_process_passthrough_unix(const std::vector<std::string>& args);
#elif defined(OS_WINDOWS)
    static std::pair<int, std::string> run_process_windows(const std::vector<std::string>& args);
    static int run_process_passthrough_windows(const std::vector<std::string>& args);
    static std::string quote_windows_arg(const std::string& arg);
#endif
};

std::vector<std::string> split(const std::string& str, char delim);
std::vector<std::string> split_preserve_quotes(const std::string& str, char delim);
