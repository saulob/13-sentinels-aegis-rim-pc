#include "game_process.h"

#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <iterator>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#endif

#include "tsr_launcher.h"

namespace tsr {
namespace {

bool ChoosesLauncher(const std::string& argument) {
    return argument == "--launcher" || argument.rfind("--tsr-skip-launcher", 0) == 0 || argument == kGameProcessArgument;
}

#ifdef _WIN32
std::wstring Wide(const std::string& text) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(length > 0 ? length : 0), L'\0');
    if (length > 0) {
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), length);
    }
    return wide;
}

// CommandLineToArgvW's rules: backslashes are literal unless they precede a quote.
std::wstring Quote(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return argument;
    }
    std::wstring quoted = L"\"";
    size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        quoted.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        quoted += c;
    }
    quoted.append(backslashes * 2, L'\\');
    quoted += L'"';
    return quoted;
}

PROCESS_INFORMATION g_game{};

// This process ends before the game does, so the script that waits for the game's exit code gets a handle of its own.
void HandOverToRunScript(HANDLE game) {
    const wchar_t* const report = _wgetenv(L"TSR_RUN_GAME_REPORT");
    const wchar_t* const owner = _wgetenv(L"TSR_RUN_GAME_OWNER");
    if (!report || !*report) {
        return;
    }
    HANDLE shared = nullptr;
    if (const HANDLE script = owner ? OpenProcess(PROCESS_DUP_HANDLE, FALSE, wcstoul(owner, nullptr, 10)) : nullptr) {
        if (!DuplicateHandle(GetCurrentProcess(), game, script, &shared,
                             SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, 0)) {
            shared = nullptr;
        }
        CloseHandle(script);
    }
    if (FILE* const file = _wfopen(report, L"wb")) {
        std::fprintf(file, "%llu", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(shared)));
        std::fclose(file);
    }
}
#endif

} // namespace

#ifdef _WIN32
std::filesystem::path CurrentExecutablePath() {
    std::vector<wchar_t> buffer(1024);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            return std::filesystem::path(std::wstring(buffer.data(), length));
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::vector<std::string> CurrentProcessArguments() {
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) {
        return {};
    }
    std::vector<std::string> result;
    for (int i = 1; i < count; ++i) {
        const int length = WideCharToMultiByte(CP_UTF8, 0, arguments[i], -1, nullptr, 0, nullptr, nullptr);
        std::string text(length > 1 ? size_t(length) : 1, '\0');
        if (length > 1) {
            WideCharToMultiByte(CP_UTF8, 0, arguments[i], -1, text.data(), length, nullptr, nullptr);
        }
        text.resize(text.size() - 1);
        result.push_back(std::move(text));
    }
    LocalFree(arguments);
    return result;
}
#else
std::filesystem::path CurrentExecutablePath() {
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec);
}

std::vector<std::string> CurrentProcessArguments() {
    return {};
}
#endif

bool SeparateGameProcessWanted(bool overlays_allowed, bool available) {
    return available && overlays_allowed;
}

std::vector<std::string> GameProcessArguments(const std::vector<std::string>& launcher_arguments,
                                              const std::string& log_file) {
    std::vector<std::string> arguments;
    for (size_t i = 0; i < launcher_arguments.size(); ++i) {
        if (launcher_arguments[i] == "--log") {
            ++i;
        } else if (!ChoosesLauncher(launcher_arguments[i])) {
            arguments.push_back(launcher_arguments[i]);
        }
    }
    arguments.emplace_back(kGameProcessArgument);
    if (!log_file.empty()) {
        arguments.emplace_back("--log");
        arguments.push_back(log_file);
    }
    return arguments;
}

#ifdef _WIN32
std::wstring WindowsCommandLine(const std::filesystem::path& executable, const std::vector<std::string>& arguments) {
    std::wstring command_line = Quote(executable.wstring());
    for (const std::string& argument : arguments) {
        command_line += L' ';
        command_line += Quote(Wide(argument));
    }
    return command_line;
}

bool CreateGameProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                       std::string& error) {
    if (g_game.hProcess) {
        error = "The game process was already created.";
        return false;
    }
    std::wstring command_line = WindowsCommandLine(executable, arguments);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command_line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr,
                        nullptr, &startup, &process)) {
        error = "Windows could not start it (error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    g_game = process;
    // Before this window closes: only the program in front can let the game's window come to the front.
    const bool allowed = AllowSetForegroundWindow(process.dwProcessId) != FALSE;
    std::printf("Launcher: game process %lu created, %s come to the front\n", process.dwProcessId, allowed ? "may" : "may not");
    return true;
}
#else
bool CreateGameProcess(const std::filesystem::path&, const std::vector<std::string>&, std::string& error) {
    error = "The game runs in the launcher's process on this system.";
    return false;
}
#endif

#ifdef _WIN32
bool OtherProcessRunning(const std::filesystem::path& executable) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    const std::wstring name = executable.filename().wstring();
    const DWORD self = GetCurrentProcessId();
    bool found = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == self || _wcsicmp(entry.szExeFile, name.c_str()) != 0) {
            continue;
        }
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) {
            continue;
        }
        wchar_t image[32768];
        DWORD length = static_cast<DWORD>(std::size(image));
        if (QueryFullProcessImageNameW(process, 0, image, &length)) {
            std::error_code ec;
            found = std::filesystem::equivalent(std::filesystem::path(std::wstring(image, length)), executable, ec);
        }
        CloseHandle(process);
    }
    CloseHandle(snapshot);
    return found;
}
#else
bool OtherProcessRunning(const std::filesystem::path&) {
    return false;
}
#endif

} // namespace tsr

extern "C" int tsr_resume_game_process(void) {
#ifdef _WIN32
    using tsr::g_game;
    if (!g_game.hProcess) {
        return 0;
    }
    tsr::HandOverToRunScript(g_game.hProcess);
    const bool resumed = ResumeThread(g_game.hThread) != static_cast<DWORD>(-1);
    if (!resumed) {
        TerminateProcess(g_game.hProcess, 1);
    }
    CloseHandle(g_game.hThread);
    CloseHandle(g_game.hProcess);
    g_game = {};
    return resumed ? 1 : 0;
#else
    return 0;
#endif
}
