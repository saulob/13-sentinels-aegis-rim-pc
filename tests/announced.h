// Scenarios that say their name before they start, for the output of a crash.
#pragma once

#include "crash_report.h"

namespace fixture {

template <const auto& scenarios, size_t i> void Announced() {
    std::printf("start   %02d %s\n", scenarios[i].number, scenarios[i].name);
    scenarios[i].run();
}

// The scenarios that TSR_TEST_ONLY, "program=1,2;other=3", names for this program; none means all of them.
inline std::vector<std::string> OnlyFor(const char* program) {
    const char* const given = std::getenv("TSR_TEST_ONLY");
    const std::string name = fs::path(program).stem().string() + "=";
    std::vector<std::string> numbers;
    for (std::string_view rest = given ? given : ""; !rest.empty();) {
        const std::string_view part = rest.substr(0, rest.find(';'));
        rest.remove_prefix(std::min(part.size() + 1, rest.size()));
        if (!part.starts_with(name)) continue;
        for (std::string_view list = part.substr(name.size()); !list.empty();) {
            const std::string_view number = list.substr(0, list.find(','));
            list.remove_prefix(std::min(number.size() + 1, list.size()));
            numbers.emplace_back(number);
        }
    }
    return numbers;
}

// With numbers on the command line or in TSR_TEST_ONLY, only those scenarios.
template <const auto& scenarios> int RunAnnounced(const char* program, int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash loses what is still in a buffer
    crash::Watch();
    std::vector<Scenario> chosen = []<size_t... i>(std::index_sequence<i...>) {
        return std::vector<Scenario>{{scenarios[i].number, scenarios[i].name, Announced<scenarios, i>}...};
    }(std::make_index_sequence<std::size(scenarios)>());
    const std::vector<std::string> numbers = argc > 1 ? std::vector<std::string>(argv + 1, argv + argc) : OnlyFor(argv[0]);
    if (!numbers.empty()) {
        for (const std::string& number : numbers) {
            if (std::ranges::none_of(chosen, [&](const Scenario& scenario) { return std::to_string(scenario.number) == number; })) {
                std::printf("no scenario %s here\n", number.c_str());
                return 1;
            }
        }
        std::erase_if(chosen, [&](const Scenario& scenario) { return !std::ranges::count(numbers, std::to_string(scenario.number)); });
        std::printf("%s%zu of %zu scenarios, as asked\n", chosen.size() < std::size(scenarios) ? "filtered: " : "", chosen.size(), std::size(scenarios));
    }
    return RunScenarios(program, chosen);
}

} // namespace fixture
