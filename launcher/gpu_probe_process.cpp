#include "gpu_probe_process.h"

#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "game_process.h"
#include "tsr_gpu_probe.h"
#include "tsr_launcher.h"
#include "updater/child_environment.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace tsr {
namespace {

#ifndef _WIN32
constexpr int kAnswerDescriptor = 3;

bool Reap(pid_t pid, std::chrono::milliseconds wait, std::uint32_t& exit_code) {
    const auto deadline = std::chrono::steady_clock::now() + wait;
    for (;;) {
        int status = 0;
        const pid_t ended = waitpid(pid, &status, WNOHANG);
        if (ended == pid) {
            exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128u + WTERMSIG(status);
            return true;
        }
        if (ended < 0 && errno != EINTR) {
            return true; // no such child any more
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
#endif

} // namespace

ChildProbe::ChildProbe(std::filesystem::path program, std::vector<std::string> extra)
    : program_(std::move(program)), extra_(std::move(extra)) {}

// One byte past the limit is kept, which makes the answer unreadable.
void ChildProbe::Keep(const char* bytes, std::size_t size) {
    if (output_.size() <= TsrGpuProbe::kMaxAnswerBytes) {
        output_.append(bytes, size);
    }
}

#ifdef _WIN32

bool ChildProbe::Start(const std::string& token) {
    const std::filesystem::path program = program_.empty() ? CurrentExecutablePath() : program_;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (program.empty() || !CreatePipe(&read, &write, &inherit, static_cast<DWORD>(TsrGpuProbe::kMaxAnswerBytes) * 2)) {
        return false;
    }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<unsigned char> storage(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    bool listed = InitializeProcThreadAttributeList(attributes, 1, 0, &size) != 0;
    listed = listed && UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &write, sizeof(write),
                                                 nullptr, nullptr);

    const auto widen = [](std::string_view text) { return std::wstring(text.begin(), text.end()); }; // ASCII only
    std::wstring command = L"\"" + program.wstring() + L"\" " + widen(kGpuProbeArgument) + L" " + widen(token) + L" " +
                           std::to_wstring(reinterpret_cast<std::uintptr_t>(write));
    for (const std::string& argument : extra_) {
        command += L" \"" + widen(argument) + L"\"";
    }
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_FORCEOFFFEEDBACK;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    const bool created = listed && CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                                                  CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                                  nullptr, nullptr, &startup.StartupInfo, &info);
    if (listed) {
        DeleteProcThreadAttributeList(attributes);
    }
    CloseHandle(write);
    if (!created) {
        CloseHandle(read);
        if (job) {
            CloseHandle(job);
        }
        return false;
    }
    if (job) {
        AssignProcessToJobObject(job, info.hProcess);
    }
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    process_ = info.hProcess;
    job_ = job;
    pipe_ = read;
    process_id_ = info.dwProcessId;
    running_ = true;
    return true;
}

void ChildProbe::Drain() {
    DWORD available = 0, taken = 0;
    char buffer[4096];
    // Bounded per call, so that a process that writes without end still meets the timeout.
    for (int chunk = 0; chunk < 32 && pipe_ && PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr) &&
                        available && ReadFile(pipe_, buffer, available < sizeof(buffer) ? available : sizeof(buffer), &taken, nullptr) && taken;
         ++chunk) {
        Keep(buffer, taken);
    }
}

bool ChildProbe::WaitExit(std::chrono::milliseconds wait) {
    if (!running_) {
        return true;
    }
    Drain();
    if (WaitForSingleObject(process_, static_cast<DWORD>(wait.count())) != WAIT_OBJECT_0) {
        return false;
    }
    Drain();
    DWORD code = 0;
    GetExitCodeProcess(process_, &code);
    exit_code_ = code;
    running_ = false;
    return true;
}

void ChildProbe::Kill() {
    if (running_) {
        TerminateProcess(process_, 1);
    }
}

ChildProbe::~ChildProbe() {
    Kill();
    for (void* handle : {job_, process_, pipe_}) {
        if (handle) {
            CloseHandle(handle);
        }
    }
}

std::uint64_t CurrentProcessNumber() {
    return GetCurrentProcessId();
}

#else

bool ChildProbe::Start(const std::string& token) {
    const std::string program = program_.empty() ? std::string("/proc/self/exe") : program_.string();
    int pipe_ends[2];
    if (pipe2(pipe_ends, O_CLOEXEC) != 0) {
        return false;
    }
    if (pipe_ends[1] <= kAnswerDescriptor) {
        const int moved = fcntl(pipe_ends[1], F_DUPFD_CLOEXEC, kAnswerDescriptor + 1);
        close(pipe_ends[1]);
        pipe_ends[1] = moved;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, pipe_ends[1], kAnswerDescriptor);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t all, none;
    sigfillset(&all);
    sigemptyset(&none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);

    std::vector<std::string> arguments = {program, kGpuProbeArgument, token, std::to_string(kAnswerDescriptor)};
    arguments.insert(arguments.end(), extra_.begin(), extra_.end());
    std::vector<char*> argv;
    for (std::string& argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    std::vector<std::string> variables = trg::update::EnvironmentInsideMount(environ);
    std::vector<char*> envp;
    for (std::string& variable : variables) {
        envp.push_back(variable.data());
    }
    envp.push_back(nullptr);
    pid_t pid = 0;
    const int error = pipe_ends[1] < 0 ? EBADF
                                       : posix_spawn(&pid, program.c_str(), &actions, &attributes, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    if (pipe_ends[1] >= 0) {
        close(pipe_ends[1]);
    }
    if (error != 0) {
        close(pipe_ends[0]);
        return false;
    }
    fcntl(pipe_ends[0], F_SETFL, O_NONBLOCK);
    pipe_ = pipe_ends[0];
    process_id_ = static_cast<std::uint64_t>(pid);
    running_ = true;
    return true;
}

void ChildProbe::Drain() {
    char buffer[4096];
    for (int chunk = 0; chunk < 32 && pipe_ >= 0; ++chunk) {
        const ssize_t taken = read(pipe_, buffer, sizeof(buffer));
        if (taken > 0) {
            Keep(buffer, static_cast<std::size_t>(taken));
        } else if (taken == 0 || errno != EINTR) {
            break;
        }
    }
}

bool ChildProbe::WaitExit(std::chrono::milliseconds wait) {
    if (!running_) {
        return true;
    }
    Drain();
    if (!Reap(static_cast<pid_t>(process_id_), wait, exit_code_)) {
        return false;
    }
    Drain();
    running_ = false;
    return true;
}

void ChildProbe::Kill() {
    if (running_) {
        kill(static_cast<pid_t>(process_id_), SIGKILL);
    }
}

ChildProbe::~ChildProbe() {
    if (running_) {
        const pid_t pid = static_cast<pid_t>(process_id_);
        Kill();
        if (!Reap(pid, std::chrono::seconds(1), exit_code_)) {
            // Stuck in a driver call: reaped whenever the kernel lets it die.
            std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();
        }
    }
    if (pipe_ >= 0) {
        close(pipe_);
    }
}

std::uint64_t CurrentProcessNumber() {
    return static_cast<std::uint64_t>(getpid());
}

#endif

std::string MakeProbeToken() {
    static std::atomic<unsigned> calls{0};
    return std::to_string(CurrentProcessNumber()) + "-" + std::to_string(++calls);
}

int RunGpuProbeChild(int argc, char** argv, const std::function<std::string(std::string_view token)>& answer) {
    if (argc < 2 || std::strcmp(argv[1], kGpuProbeArgument) != 0) {
        return -1;
    }
    if (argc < 4) {
        return 2;
    }
    const std::string_view token = argv[2], channel = argv[3];
    std::uintptr_t handle = 0;
    if (std::from_chars(channel.data(), channel.data() + channel.size(), handle).ec != std::errc{}) {
        return 2;
    }
#ifdef _WIN32
    // A driver's crash ends the process quietly: no error box, no crash report dialog.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    const std::string text = answer(token);
    DWORD written = 0;
    return WriteFile(reinterpret_cast<HANDLE>(handle), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                   written == text.size()
               ? 0
               : 3;
#else
    // Ends with the launcher, leaves no core file and never outlives a hung driver call by long.
    std::uint64_t parent = 0;
    std::from_chars(token.data(), token.data() + token.size(), parent);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (static_cast<std::uint64_t>(getppid()) != parent) {
        return 2;
    }
    prctl(PR_SET_DUMPABLE, 0);
    alarm(60);
    const std::string text = answer(token);
    std::size_t sent = 0;
    while (sent < text.size()) {
        const ssize_t written = write(static_cast<int>(handle), text.data() + sent, text.size() - sent);
        if (written <= 0) {
            if (written < 0 && errno == EINTR) {
                continue;
            }
            return 3;
        }
        sent += static_cast<std::size_t>(written);
    }
    return 0;
#endif
}

void EndProbeProcess(int exit_code) {
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exit_code));
#endif
    std::_Exit(exit_code);
}

} // namespace tsr

extern "C" void tsr_end_probe_process(int exit_code) {
    tsr::EndProbeProcess(exit_code);
}

#ifndef _WIN32
extern "C" void tsr_hide_mount_from_children(void) {
    trg::update::HideMountFromChildren();
}
#endif
