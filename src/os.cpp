#include "os.hpp"

#include <cstdlib>
#include <system_error>

namespace fs = std::filesystem;

std::string OS::detect_os()
{
#if defined(OS_WINDOWS)
    return "Windows";
#elif defined(OS_MACOS)
    return "macOS";
#elif defined(OS_LINUX)
    return "Linux";
#elif defined(OS_FREEBSD)
    return "FreeBSD";
#elif defined(OS_UNIX)
    return "Unix";
#else
    return "Unknown";
#endif
}

std::string OS::get_env(const char* name)
{
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string();
}

unsigned long OS::current_pid()
{
#if defined(OS_WINDOWS)
    return static_cast<unsigned long>(GetCurrentProcessId());
#else
    return static_cast<unsigned long>(getpid());
#endif
}

fs::path OS::executable_path()
{
    std::error_code ec;
#if defined(OS_LINUX)
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        fs::path p = fs::weakly_canonical(fs::path(buf), ec);
        return ec ? fs::path(buf) : p;
    }
#elif defined(OS_MACOS)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::vector<char> buf(size);
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            fs::path p = fs::weakly_canonical(fs::path(buf.data()), ec);
            return ec ? fs::path(buf.data()) : p;
        }
    }
#elif defined(OS_FREEBSD)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    char buf[4096];
    size_t cb = sizeof(buf);
    if (sysctl(mib, 4, buf, &cb, nullptr, 0) == 0 && cb > 0) {
        fs::path p = fs::weakly_canonical(fs::path(buf), ec);
        return ec ? fs::path(buf) : p;
    }
#elif defined(OS_WINDOWS)
    char buf[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        fs::path p = fs::weakly_canonical(fs::path(buf), ec);
        return ec ? fs::path(buf) : p;
    }
#endif
    return {};
}

bool OS::is_executable(const fs::path& path)
{
    std::error_code ec;
    if (!fs::exists(path, ec) || fs::is_directory(path, ec)) {
        return false;
    }
#if defined(OS_UNIX_LIKE)
    return access(path.c_str(), X_OK) == 0;
#else
    return true;
#endif
}

fs::path OS::find_in_path(const std::string& binary_name)
{
    if (binary_name.empty()) return {};

    // If binary_name already contains a path separator, check directly.
    fs::path direct(binary_name);
    if (direct.has_parent_path()) {
        if (is_executable(direct)) return direct;
#if defined(OS_WINDOWS)
        if (direct.extension().empty()) {
            fs::path with_exe = direct;
            with_exe += ".exe";
            if (is_executable(with_exe)) return with_exe;
        }
#endif
        return {};
    }

    std::string path_env = get_env("PATH");
    if (path_env.empty()) return {};

#if defined(OS_WINDOWS)
    const char sep = ';';
#else
    const char sep = ':';
#endif

    for (const std::string& dir : split(path_env, sep)) {
        if (dir.empty()) continue;
        fs::path candidate = fs::path(dir) / binary_name;
        if (is_executable(candidate)) return candidate;
#if defined(OS_WINDOWS)
        if (candidate.extension().empty()) {
            fs::path with_exe = candidate;
            with_exe += ".exe";
            if (is_executable(with_exe)) return with_exe;
        }
#endif
    }
    return {};
}

#if defined(OS_UNIX_LIKE)
std::pair<int, std::string> OS::run_process_unix(const std::vector<std::string>& args)
{
    if (args.empty()) {
        return {-1, "Empty command"};
    }

    int pipefd[2];
    if (pipe(pipefd) == -1) {
        return {-1, "Failed to create pipe"};
    }

    pid_t pid = fork();
    if (pid == -1) {
        close(pipefd[0]);
        close(pipefd[1]);
        return {-1, "Failed to fork child process"};
    }

    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const std::string& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);

        execvp(argv[0], argv.data());
        perror("execvp failed");
        _exit(127);
    }

    close(pipefd[1]);
    std::string output;
    char buffer[4096];
    ssize_t bytes_read;
    while ((bytes_read = read(pipefd[0], buffer, sizeof(buffer))) > 0) {
        output.append(buffer, static_cast<size_t>(bytes_read));
    }
    close(pipefd[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        return {WEXITSTATUS(status), output};
    }
    return {-1, output};
}
#elif defined(OS_WINDOWS)
std::string OS::quote_windows_arg(const std::string& arg)
{
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) {
        return arg;
    }
    std::string quoted = "\"";
    for (size_t i = 0; ; ++i) {
        size_t num_backslashes = 0;
        while (i < arg.size() && arg[i] == '\\') {
            ++i;
            ++num_backslashes;
        }
        if (i == arg.size()) {
            quoted.append(num_backslashes * 2, '\\');
            break;
        } else if (arg[i] == '"') {
            quoted.append(num_backslashes * 2 + 1, '\\');
            quoted.push_back('"');
        } else {
            quoted.append(num_backslashes, '\\');
            quoted.push_back(arg[i]);
        }
    }
    quoted.push_back('"');
    return quoted;
}

std::pair<int, std::string> OS::run_process_windows(const std::vector<std::string>& args)
{
    if (args.empty()) {
        return {-1, "Empty command"};
    }

    PROCESS_INFORMATION processInfo = {};
    STARTUPINFOA startupInfo = {};
    startupInfo.cb = sizeof(STARTUPINFOA);
    SECURITY_ATTRIBUTES securityAttrs = {sizeof(SECURITY_ATTRIBUTES), NULL, TRUE};
    HANDLE hRead = NULL, hWrite = NULL;

    if (!CreatePipe(&hRead, &hWrite, &securityAttrs, 0)) {
        return {-1, "Failed to create pipe"};
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    startupInfo.hStdOutput = hWrite;
    startupInfo.hStdError = hWrite;
    startupInfo.dwFlags |= STARTF_USESTDHANDLES;

    std::string commandLine;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) commandLine += ' ';
        commandLine += quote_windows_arg(args[i]);
    }
    std::vector<char> cmdBuf(commandLine.begin(), commandLine.end());
    cmdBuf.push_back('\0');

    if (!CreateProcessA(
            NULL,
            cmdBuf.data(),
            NULL,
            NULL,
            TRUE,
            0,
            NULL,
            NULL,
            &startupInfo,
            &processInfo))
    {
        CloseHandle(hRead);
        CloseHandle(hWrite);
        DWORD error = GetLastError();
        return {-1, "Failed to create process. Error code: " + std::to_string(error)};
    }

    CloseHandle(hWrite);

    // Drain output pipe before waiting so child cannot block on a full pipe buffer.
    char buffer[4096];
    std::string output;
    DWORD bytesRead = 0;
    while (ReadFile(hRead, buffer, sizeof(buffer), &bytesRead, NULL) && bytesRead > 0) {
        output.append(buffer, static_cast<size_t>(bytesRead));
    }
    CloseHandle(hRead);

    WaitForSingleObject(processInfo.hProcess, INFINITE);

    DWORD exitCode = 0;
    if (!GetExitCodeProcess(processInfo.hProcess, &exitCode)) {
        exitCode = static_cast<DWORD>(-1);
    }

    CloseHandle(processInfo.hProcess);
    CloseHandle(processInfo.hThread);

    return {static_cast<int>(exitCode), output};
}
#endif

std::pair<int, std::string> OS::run_process(const std::vector<std::string>& args)
{
#if defined(OS_UNIX_LIKE)
    return run_process_unix(args);
#elif defined(OS_WINDOWS)
    return run_process_windows(args);
#else
    (void)args;
    return {-1, "Unsupported operating system"};
#endif
}

std::pair<int, std::string> OS::run_command(const std::string& cmd)
{
    std::vector<std::string> args = split_preserve_quotes(cmd, ' ');
    return run_process(args);
}

std::vector<std::string> split(const std::string& str, char delim)
{
    std::vector<std::string> result;
    std::string temp;
    for (char c : str) {
        if (c == delim) {
            result.emplace_back(temp);
            temp.clear();
            continue;
        }
        temp += c;
    }
    if (!temp.empty()) result.emplace_back(temp);
    return result;
}

std::vector<std::string> split_preserve_quotes(const std::string& str, char delim)
{
    std::vector<std::string> result;
    std::string temp;
    char active_quote = '\0';

    for (char c : str) {
        if ((c == '"' || c == '\'') && active_quote == '\0') {
            active_quote = c;
            continue;
        }
        if (c == active_quote) {
            active_quote = '\0';
            continue;
        }
        if (c == delim && active_quote == '\0') {
            if (!temp.empty()) {
                result.emplace_back(temp);
                temp.clear();
            }
            continue;
        }
        temp += c;
    }
    if (!temp.empty()) result.emplace_back(temp);
    return result;
}
