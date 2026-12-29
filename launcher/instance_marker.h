// A marker a launcher leaves while doing something that may end it, so that a later start can tell. Each process has a
// file of its own, and only a process that is gone loses its marker to another.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace tsr {

// A process number is reused; together with the time it started it is not.
struct ProcessIdentity {
    std::uint64_t id = 0;
    std::uint64_t started = 0;
    bool operator==(const ProcessIdentity&) const = default;
};

enum class ProcessState { kRunning, kGone, kUnknown };

ProcessIdentity CurrentProcessIdentity();
// `started` is 0 when the process is not there or does not say when it started.
ProcessIdentity IdentityOf(std::uint64_t process_id);
// kGone also when the number now belongs to another process; kUnknown when the system will not tell.
ProcessState StateOf(const ProcessIdentity& process);

class InstanceMarkers {
public:
    using Query = std::function<ProcessState(const ProcessIdentity&)>;

    // An empty folder keeps no markers.
    InstanceMarkers(std::filesystem::path folder, std::string name, ProcessIdentity self = CurrentProcessIdentity(),
                    Query query = StateOf);

    // Removes what processes that are gone left. True when this call removed the marker of one.
    bool TakeInterrupted();
    // False when the marker cannot be written.
    bool Mark();
    // Removes this process's marker only; false when it is there and stays.
    bool Clear();

    std::filesystem::path PathOf(const ProcessIdentity& process) const;
    std::filesystem::path own() const { return folder_.empty() ? std::filesystem::path() : PathOf(self_); }

private:
    std::filesystem::path folder_;
    std::string name_;
    ProcessIdentity self_;
    Query query_;
};

} // namespace tsr
