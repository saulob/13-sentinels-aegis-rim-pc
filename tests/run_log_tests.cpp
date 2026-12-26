// The "Full log" line of tools\build.ps1 -Run and tools/build.sh --run. This program stands in for the loader, with the
// runtime's own log code; run without --fake-loader it drives tests/run_log_tests.ps1 (.sh on Linux) over itself.
// Headless: the game is never started.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "game_process.h"
#include "runtime_log.h"
#include "tsr_launcher.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

std::string Self() {
    char path[4200] = "";
#ifdef _WIN32
    GetModuleFileNameA(nullptr, path, sizeof(path));
#else
    const ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length > 0) path[length] = 0;
#endif
    return path;
}

#ifdef _WIN32
// The launcher's own way to start the game with Allow overlay programs on.
bool StartGameChild(const std::string& mode, const char* log, const char* settings) {
    std::vector<std::string> arguments{"--fake-loader", mode, "--log", log, "--mark", "game-child"};
    if (*settings) arguments.insert(arguments.end(), {"--settings", settings});
    std::string error;
    return tsr::CreateGameProcess(tsr::CurrentExecutablePath(), arguments, error) && tsr_resume_game_process();
}
#endif

// The loader's log lifecycle (src/loader.c), ended in the way the mode names.
int FakeLoader(int argc, char** argv) {
    const std::string mode = argc > 2 ? argv[2] : "";
    const char *logs = "logs", *file = nullptr, *settings = "", *mark = "launcher";
    for (int i = 3; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--logs")) logs = argv[i + 1];
        if (!std::strcmp(argv[i], "--log")) file = argv[i + 1];
        if (!std::strcmp(argv[i], "--settings")) settings = argv[i + 1];
        if (!std::strcmp(argv[i], "--mark")) mark = argv[i + 1];
    }
    if (mode == "no-log") return 9;
    char log[4200];
    int started = 0;
#ifdef _WIN32
    if (mode.rfind("game", 0) == 0) {
        Sleep(500); // the launcher process is gone by now
        started = runtime_log_continue(file, log, sizeof(log));
    }
#endif
    if (!started) started = runtime_log_start(logs, file, log, sizeof(log));
    if (!started) return 8;
    std::printf("[run] log %s\nmark %s\n", log, mark);
    std::atexit(runtime_log_flush);
    runtime_log_set_detailed(tsr_detailed_logging(settings));
    runtime_log_install_cleanup();
    runtime_log_report(log);

    if (mode == "fail" || mode == "game-fail") return 7;
    if (mode == "loadexec") {
        runtime_log_mark_clean_exit();
        runtime_log_finalize();
        std::fflush(nullptr);
        runtime_log_flush();
        _exit(30);
    }
    if (mode == "crash" || mode == "game-crash") {
        std::printf("fatal: simulated crash\n");
        runtime_log_mark_crash();
        runtime_log_flush();
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 3);
#else
        _exit(128 + SIGSEGV);
#endif
    }
    if (mode == "hang" || mode == "game-hang") {
        std::signal(SIGINT, SIG_DFL);
        runtime_log_flush();
#ifdef _WIN32
        Sleep(60000);
#else
        sleep(60);
#endif
        return 6;
    }
    runtime_log_mark_clean_exit();
    if (mode == "vanish") {
        runtime_log_flush();
        runtime_log_release();
        std::remove(log);
    }
    if (mode == "concurrent") {
        runtime_log_flush();
#ifdef _WIN32
        Sleep(50); // the other log must be the newer one
#else
        usleep(50000);
#endif
        char other[4200];
        void* handle = nullptr;
        if (!runtime_log_create(logs, nullptr, other, sizeof(other), &handle)) return 5;
#ifdef _WIN32
        CloseHandle(static_cast<HANDLE>(handle));
#else
        close(static_cast<int>(reinterpret_cast<intptr_t>(handle)));
#endif
        if (FILE* stream = std::fopen(other, "w")) {
            std::fputs("another session\n", stream);
            std::fclose(stream);
        }
    }
#ifdef _WIN32
    if (mode.rfind("child", 0) == 0) {
        if (mode == "child-unfollowed") _putenv_s("TSR_RUN_GAME_OWNER", "0");
        runtime_log_flush();
        runtime_log_release();
        const std::string game = mode == "child-unfollowed" ? "game" : "game" + mode.substr(5);
        return StartGameChild(game, log, settings) ? 0 : 4;
    }
#endif
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--fake-loader")) return FakeLoader(argc, argv);
    const std::string tests = std::string(TSR_SOURCE_DIR) + "/tests/run_log_tests";
#ifdef _WIN32
    const std::string command = "powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + tests +
                                ".ps1\" -Loader \"" + Self() + "\"";
    return std::system(command.c_str());
#else
    const std::string command = "bash '" + tests + ".sh' '" + Self() + "'";
    const int status = std::system(command.c_str());
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}
