// Scenarios in a process of their own: one that ends the process is a failure of that scenario alone, told with the last thing
// the process said, and the scenarios after it still run.
#pragma once

#include "announced.h"

#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fixture {

struct ChildRun {
    int code = -1;        // as the system tells it
    bool finished = false; // it printed its last line
    int running = 0;      // the scenario it was in
    std::string last;     // the last other line it printed
};

// Runs `program` with these scenarios' numbers and hands over its lines as they come.
inline ChildRun RunChild(const fs::path& program, const std::vector<int>& numbers, const std::function<void(const std::string&)>& line_seen) {
#ifdef _WIN32
    std::wstring command = L"\"\"" + program.wstring() + L"\"";
    for (const int number : numbers) command += L" " + std::to_wstring(number);
    FILE* pipe = _wpopen((command + L" 2>&1\"").c_str(), L"r");
#else
    std::string command = "'" + program.string() + "'";
    for (const int number : numbers) command += " " + std::to_string(number);
    FILE* pipe = popen((command + " 2>&1").c_str(), "r");
#endif
    if (!pipe) throw std::runtime_error("the scenarios' process cannot be started");
    ChildRun run;
    const auto take = [&](const std::string& line) {
        int number = 0;
        const bool ended = line.starts_with("ok ") || line.starts_with("failed ") || line.starts_with("not run ");
        if (std::sscanf(line.c_str(), "start %d", &number) == 1) run.running = number;
        else if (ended && std::sscanf(line.c_str(), "%*[a-z ] %d", &number) == 1 && number == run.running) run.running = 0;
        else if (!line.empty() && !run.last.starts_with("CRASH ")) run.last = line;
        run.finished = run.finished || line.find(" checks, ") != std::string::npos;
        line_seen(line);
    };
    std::string line;
    for (int c; (c = std::fgetc(pipe)) != EOF;) {
        if (c == '\n') take(line), line.clear();
        else if (c != '\r') line += char(c);
    }
    if (!line.empty()) take(line);
#ifdef _WIN32
    run.code = _pclose(pipe);
#else
    const int status = pclose(pipe);
    run.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
#endif
    return run;
}

// How many scenarios ended their process. Each is printed as a failed one, so an accident never passes for a proof.
inline int RunSupervised(const fs::path& program, std::vector<int> numbers, const std::function<void(const std::string&)>& line_seen) {
    int crashes = 0;
    while (!numbers.empty()) {
        const ChildRun run = RunChild(program, numbers, line_seen);
        if (run.finished && (run.code == 0 || run.code == 1)) break;
        ++crashes;
        const auto at = std::ranges::find(numbers, run.running);
        std::printf("FAIL scenario %d ended its process with code %d (0x%08X); the last line before it: %s\n", run.running, run.code, unsigned(run.code), run.last.empty() ? "none" : run.last.c_str());
        if (at == numbers.end()) break; // outside of a scenario: the rest would end the same way
        std::printf("failed  %02d ended its process (0)\n", run.running);
        numbers.erase(numbers.begin(), at + 1);
    }
    return crashes;
}

// Every scenario in a process that starts again after a crash, or each in its own; with numbers on the command line, those in
// this process.
template <const auto& scenarios> int RunIsolated(const char* program, int argc, char** argv, bool each_alone = false) {
    if (argc > 1) return RunAnnounced<scenarios>(program, argc, argv);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    crash::Watch();
    std::vector<std::vector<int>> processes(each_alone ? 0 : 1);
    for (const Scenario& scenario : scenarios) {
        if (each_alone) processes.emplace_back();
        processes.back().push_back(scenario.number);
    }
    const std::string total = std::string(program) + ": %d checks, %d failed";
    int all_checks = 0, failed = 0;
    const auto seen = [&](const std::string& line) {
        int checked = 0, wrong = 0;
        if (line.rfind(program, 0) == 0 && std::sscanf(line.c_str(), total.c_str(), &checked, &wrong) == 2) {
            all_checks += checked, failed += wrong;
            return;
        }
        if (!line.starts_with("only ") && !(each_alone && line.starts_with("filtered: "))) std::printf("%s\n", line.c_str());
    };
    for (const std::vector<int>& numbers : processes) failed += RunSupervised(tsr::PathFromUtf8(argv[0]), numbers, seen);
    std::printf("%s: %d checks, %d failed\n", program, all_checks, failed);
    return failed ? 1 : 0;
}

} // namespace fixture
