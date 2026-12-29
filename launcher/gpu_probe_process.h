// The Vulkan detection's process: a driver that crashes or hangs while asked takes only that process with it.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tsr {

inline constexpr char kGpuProbeArgument[] = "--tsr-gpu-probe";

class ProbeProcess {
public:
    virtual ~ProbeProcess() = default;
    virtual bool Start(const std::string& token) = 0;
    // True once the process has ended.
    virtual bool WaitExit(std::chrono::milliseconds wait) = 0;
    virtual void Kill() = 0;
    virtual std::uint32_t ExitCode() const = 0;
    virtual const std::string& Output() const = 0;
};

// This program, or `program`, run again with kGpuProbeArgument; it answers through a pipe only it inherits.
class ChildProbe final : public ProbeProcess {
public:
    explicit ChildProbe(std::filesystem::path program = {}, std::vector<std::string> extra = {});
    // A process still running is ended.
    ~ChildProbe() override;
    ChildProbe(const ChildProbe&) = delete;
    ChildProbe& operator=(const ChildProbe&) = delete;

    bool Start(const std::string& token) override;
    bool WaitExit(std::chrono::milliseconds wait) override;
    void Kill() override;
    std::uint32_t ExitCode() const override { return exit_code_; }
    const std::string& Output() const override { return output_; }
    std::uint64_t process_id() const { return process_id_; }

private:
    void Drain();
    void Keep(const char* bytes, std::size_t size);

    std::filesystem::path program_;
    std::vector<std::string> extra_;
    std::string output_;
    std::uint32_t exit_code_ = 0;
    std::uint64_t process_id_ = 0;
    bool running_ = false;
#ifdef _WIN32
    void* process_ = nullptr;
    void* job_ = nullptr;
    void* pipe_ = nullptr;
#else
    int pipe_ = -1;
#endif
};

// Unique to this process and call; the answer must repeat it.
std::string MakeProbeToken();

std::uint64_t CurrentProcessNumber();

// The started process's side: sends answer(token) and returns the exit code; -1 when argv asks for no detection.
int RunGpuProbeChild(int argc, char** argv, const std::function<std::string(std::string_view token)>& answer);

// Ends the detection process without unloading anything: a driver that fails while leaving cannot spoil a sent answer.
[[noreturn]] void EndProbeProcess(int exit_code);

} // namespace tsr
