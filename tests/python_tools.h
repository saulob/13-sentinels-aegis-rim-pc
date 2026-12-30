// The repository's Python tools run from a test, without a window.
#pragma once

#include "mod_lab.h"

#include <cstdio>
#include <optional>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace lab {

// A real interpreter: the store's stand-in for one opens a window instead of running anything.
inline std::optional<fs::path> Python() {
    if (const char* given = std::getenv("TSR_TEST_PYTHON"); given && *given) {
        return PathFromUtf8(given);
    }
#ifdef _WIN32
    constexpr char kSeparator = ';';
    const std::vector<std::string> names = {"python.exe", "python3.exe"};
    const fs::path venv = PathFromUtf8(TSR_SOURCE_DIR) / ".venv" / "Scripts" / "python.exe";
#else
    constexpr char kSeparator = ':';
    const std::vector<std::string> names = {"python3"};
    const fs::path venv = PathFromUtf8(TSR_SOURCE_DIR) / ".venv" / "bin" / "python3";
#endif
    if (Exists(venv)) {
        return venv;
    }
    const char* path = std::getenv("PATH");
    std::string rest = path ? path : "";
    while (!rest.empty()) {
        const size_t end = std::min(rest.find(kSeparator), rest.size());
        const std::string folder = rest.substr(0, end);
        rest.erase(0, end + 1);
        if (folder.empty() || Has(folder, "WindowsApps")) {
            continue;
        }
        for (const std::string& name : names) {
            std::error_code ec;
            if (fs::is_regular_file(fs::path(folder) / name, ec)) {
                return fs::path(folder) / name;
            }
        }
    }
    return std::nullopt;
}

// The program's exit code and what it printed.
inline std::pair<int, std::vector<std::string>> Run(const std::vector<fs::path>& arguments) {
#ifdef _WIN32
    std::wstring command;
    for (const fs::path& argument : arguments) {
        command += L"\"" + argument.wstring() + L"\" ";
    }
    FILE* pipe = _wpopen((L"\"" + command + L"2>&1\"").c_str(), L"r"); // cmd.exe takes the outer quotes off
#else
    std::string command;
    for (const fs::path& argument : arguments) {
        command += "'" + argument.string() + "' ";
    }
    FILE* pipe = popen((command + "2>&1").c_str(), "r");
#endif
    if (!pipe) {
        throw std::runtime_error("cannot run Python");
    }
    std::vector<std::string> lines(1);
    for (int c; (c = std::fgetc(pipe)) != EOF;) {
        if (c == '\n') {
            lines.emplace_back();
        } else if (c != '\r') {
            lines.back() += char(c);
        }
    }
    if (lines.back().empty()) {
        lines.pop_back();
    }
#ifdef _WIN32
    return {_pclose(pipe), lines};
#else
    const int status = pclose(pipe);
    return {WIFEXITED(status) ? WEXITSTATUS(status) : -1, lines};
#endif
}

// Outside of the repository, where the tools write the game's files, or in its cache when the system's folder is in it.
inline fs::path TemporaryFolders() {
    const fs::path temp = fs::weakly_canonical(fs::temp_directory_path()), repository = fs::weakly_canonical(PathFromUtf8(TSR_SOURCE_DIR));
    const fs::path relative = temp.lexically_relative(repository);
    return relative.empty() || *relative.begin() == ".." ? temp : repository / "cache" / "tests";
}

} // namespace lab
