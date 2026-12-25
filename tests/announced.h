// Scenarios that say their name before they start, for the output of a crash.
#pragma once

#include "install_fixture.h"

namespace fixture {

template <const auto& scenarios, size_t i> void Announced() {
    std::printf("start   %02d %s\n", scenarios[i].number, scenarios[i].name);
    scenarios[i].run();
}

// With numbers on the command line, only those scenarios.
template <const auto& scenarios> int RunAnnounced(const char* program, int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash loses what is still in a buffer
    std::vector<Scenario> chosen = []<size_t... i>(std::index_sequence<i...>) {
        return std::vector<Scenario>{{scenarios[i].number, scenarios[i].name, Announced<scenarios, i>}...};
    }(std::make_index_sequence<std::size(scenarios)>());
    if (argc > 1) {
        const std::vector<std::string> numbers(argv + 1, argv + argc);
        for (const std::string& number : numbers) {
            if (std::ranges::none_of(chosen, [&](const Scenario& scenario) { return std::to_string(scenario.number) == number; })) {
                std::printf("no scenario %s here\n", number.c_str());
                return 1;
            }
        }
        std::erase_if(chosen, [&](const Scenario& scenario) { return !std::ranges::count(numbers, std::to_string(scenario.number)); });
        std::printf("only %zu of %zu scenarios\n", chosen.size(), std::size(scenarios));
    }
    return RunScenarios(program, chosen);
}

} // namespace fixture
