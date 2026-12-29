#include "instance_marker.h"

#include <charconv>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <iterator>
#include <sstream>
#include <unistd.h>
#endif

#include "utf8.h"

namespace tsr {
namespace {

constexpr std::string_view kExtension = ".pending";

#ifdef _WIN32

std::optional<std::uint64_t> CreationTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        return std::nullopt;
    }
    return (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}

// Two callers can both succeed with DeleteFile; a handle that does not share deletion admits one.
bool RemoveOnce(const std::filesystem::path& file) {
    const HANDLE handle = CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    return handle != INVALID_HANDLE_VALUE && CloseHandle(handle) != 0;
}

#else

struct Stat {
    char state = 0;
    std::uint64_t started = 0;
};

std::optional<Stat> ReadStat(std::uint64_t id) {
    std::ifstream file("/proc/" + std::to_string(id) + "/stat");
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // The name may hold spaces and parentheses: the fields are counted after its last one.
    const std::size_t name_end = text.rfind(')');
    if (name_end == std::string::npos) {
        return std::nullopt;
    }
    std::istringstream fields(text.substr(name_end + 1));
    Stat stat;
    std::string skipped;
    fields >> stat.state;
    for (int field = 4; field < 22; ++field) {
        fields >> skipped;
    }
    if (!(fields >> stat.started)) {
        return std::nullopt;
    }
    return stat;
}

bool RemoveOnce(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::remove(file, error);
}

#endif

std::optional<ProcessIdentity> IdentityIn(std::string_view text) {
    ProcessIdentity process;
    const char* const end = text.data() + text.size();
    const auto first = std::from_chars(text.data(), end, process.id);
    if (first.ec != std::errc{} || first.ptr == end || *first.ptr != '.') {
        return std::nullopt;
    }
    const auto second = std::from_chars(first.ptr + 1, end, process.started);
    if (second.ec != std::errc{} || second.ptr != end || !process.id) {
        return std::nullopt;
    }
    return process;
}

} // namespace

#ifdef _WIN32

ProcessIdentity IdentityOf(std::uint64_t id) {
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
    if (!handle) {
        return {id, 0};
    }
    const std::uint64_t started = CreationTime(handle).value_or(0);
    CloseHandle(handle);
    return {id, started};
}

ProcessIdentity CurrentProcessIdentity() {
    return IdentityOf(GetCurrentProcessId());
}

ProcessState StateOf(const ProcessIdentity& process) {
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(process.id));
    if (!handle) {
        return GetLastError() == ERROR_INVALID_PARAMETER ? ProcessState::kGone : ProcessState::kUnknown;
    }
    DWORD code = 0;
    const bool queried = GetExitCodeProcess(handle, &code) != 0;
    const std::optional<std::uint64_t> started = CreationTime(handle);
    CloseHandle(handle);
    if (!queried || !started) {
        return ProcessState::kUnknown;
    }
    return code == STILL_ACTIVE && *started == process.started ? ProcessState::kRunning : ProcessState::kGone;
}

#else

ProcessIdentity IdentityOf(std::uint64_t id) {
    const std::optional<Stat> stat = ReadStat(id);
    return {id, stat ? stat->started : 0};
}

ProcessIdentity CurrentProcessIdentity() {
    return IdentityOf(static_cast<std::uint64_t>(getpid()));
}

ProcessState StateOf(const ProcessIdentity& process) {
    if (const std::optional<Stat> stat = ReadStat(process.id)) {
        const bool ended = stat->state == 'Z' || stat->state == 'X';
        return !ended && stat->started == process.started ? ProcessState::kRunning : ProcessState::kGone;
    }
    return kill(static_cast<pid_t>(process.id), 0) != 0 && errno == ESRCH ? ProcessState::kGone : ProcessState::kUnknown;
}

#endif

InstanceMarkers::InstanceMarkers(std::filesystem::path folder, std::string name, ProcessIdentity self, Query query)
    : folder_(std::move(folder)), name_(std::move(name)), self_(self), query_(std::move(query)) {}

std::filesystem::path InstanceMarkers::PathOf(const ProcessIdentity& process) const {
    return folder_ / (name_ + "." + std::to_string(process.id) + "." + std::to_string(process.started) +
                      std::string(kExtension));
}

bool InstanceMarkers::TakeInterrupted() {
    if (folder_.empty()) {
        return false;
    }
    const std::string prefix = name_ + ".";
    bool taken = false;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(folder_, error), end; !error && entry != end; entry.increment(error)) {
        const std::string file = Utf8(entry->path().filename());
        if (file.size() < prefix.size() + kExtension.size() || !file.starts_with(prefix) || !file.ends_with(kExtension)) {
            continue;
        }
        const auto process = IdentityIn(
            std::string_view(file).substr(prefix.size(), file.size() - prefix.size() - kExtension.size()));
        if (process && (*process == self_ || query_(*process) != ProcessState::kGone)) {
            continue;
        }
        // Of two launchers that see the same marker only the one that removes it acts on it.
        const bool removed = RemoveOnce(entry->path());
        taken |= removed && process.has_value();
    }
    return taken;
}

bool InstanceMarkers::Mark() {
    if (folder_.empty()) {
        return true;
    }
    std::ofstream file(own(), std::ios::trunc);
    file << "pending\n";
    file.close();
    return !file.fail();
}

bool InstanceMarkers::Clear() {
    if (folder_.empty()) {
        return true;
    }
    std::error_code error;
    std::filesystem::remove(own(), error);
    return !error;
}

} // namespace tsr
