// SPDX-License-Identifier: GPL-2.0-or-later
// What a Vulkan detection found, and its text form between the detection process and the launcher.
#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "tsr_renderer.h"

namespace TsrGpuProbe {

inline constexpr std::size_t kMaxDevices = 16;
inline constexpr std::size_t kMaxAnswerBytes = 32 * 1024;
inline constexpr std::string_view kHeader = "tsr-gpu-probe 1";
inline constexpr char kRequiredVersion[] = "1.3";
// Set by the launcher for the game it starts: why Auto must not ask Vulkan.
inline constexpr char kAutoSkipVulkanVariable[] = "TSR_AUTO_SKIP_VULKAN";

enum class Status : int {
    Usable,
    NoLoader,
    NoEntryPoint,
    OldRuntime,
    NoDriver,
    InstanceFailed,
    EnumerationFailed,
    NoDevice,
    Incompatible,
    Count
};

struct Device {
    std::string name;
    std::uint32_t api = 0;
    std::string missing; // empty: the renderer can use it
    bool operator==(const Device&) const = default;
};

inline std::string VersionText(std::uint32_t version) {
    return std::to_string((version >> 22) & 0x7f) + "." + std::to_string((version >> 12) & 0x3ff);
}

struct Report {
    Status status = Status::NoLoader;
    std::uint32_t runtime = 0; // the loader's Vulkan version
    std::string instance;      // result of the instance creation; empty when it was not tried
    std::vector<Device> devices;
    int loader_ms = 0, instance_ms = 0, devices_ms = 0;
    std::string cause, advice;

    bool usable() const { return status == Status::Usable; }

    // Distinct names of the usable devices, in enumeration order; the setting stores a name.
    std::vector<std::string> UsableNames() const {
        std::vector<std::string> names;
        for (const Device& device : devices) {
            if (device.missing.empty() && !device.name.empty() &&
                std::find(names.begin(), names.end(), device.name) == names.end()) {
                names.push_back(device.name);
            }
        }
        return names;
    }
};

inline std::string Field(std::string_view value) {
    std::string text(value.substr(0, 512));
    for (char& c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            c = ' ';
        }
    }
    return text;
}

inline std::string Format(const Report& report, std::string_view token) {
    std::string text = std::string(kHeader) + "\ntoken=" + Field(token) +
                       "\nstatus=" + std::to_string(static_cast<int>(report.status)) +
                       "\nruntime=" + std::to_string(report.runtime) + "\ninstance=" + Field(report.instance) +
                       "\nloader_ms=" + std::to_string(report.loader_ms) +
                       "\ninstance_ms=" + std::to_string(report.instance_ms) +
                       "\ndevices_ms=" + std::to_string(report.devices_ms) + "\ncause=" + Field(report.cause) +
                       "\nadvice=" + Field(report.advice) + "\n";
    for (std::size_t i = 0; i < std::min(report.devices.size(), kMaxDevices); ++i) {
        const Device& device = report.devices[i];
        text += "device=" + std::to_string(device.api) + "\t" + Field(device.name) + "\t" + Field(device.missing) + "\n";
    }
    return text + "end\n";
}

template <typename Number>
bool ParseNumber(std::string_view text, Number& number) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc{} && !text.empty() && end == text.data() + text.size();
}

// Nothing for a cut, foreign, stale or contradictory answer.
inline std::optional<Report> Parse(std::string_view text, std::string_view token) {
    constexpr std::string_view kEnd = "\nend\n";
    if (text.size() > kMaxAnswerBytes || !text.ends_with(kEnd)) {
        return std::nullopt;
    }
    text.remove_suffix(kEnd.size() - 1);
    Report report;
    unsigned seen = 0;
    std::size_t line_number = 0;
    while (!text.empty()) {
        const std::size_t length = text.find('\n');
        const std::string_view line = text.substr(0, length);
        text.remove_prefix(length + 1);
        if (line_number++ == 0) {
            if (line != kHeader) {
                return std::nullopt;
            }
            continue;
        }
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view key = line.substr(0, equals), value = line.substr(equals + 1);
        if (line_number == 2) {
            if (key != "token" || value != token) {
                return std::nullopt;
            }
            continue;
        }
        constexpr std::string_view kKeys[] = {"status",      "runtime",    "instance", "loader_ms",
                                              "instance_ms", "devices_ms", "cause",    "advice"};
        const auto found = std::find(std::begin(kKeys), std::end(kKeys), key);
        if (found != std::end(kKeys)) {
            const auto index = static_cast<unsigned>(found - std::begin(kKeys));
            if (seen & (1u << index)) {
                return std::nullopt;
            }
            seen |= 1u << index;
            int status = 0;
            bool valid = true;
            switch (index) {
            case 0:
                valid = ParseNumber(value, status) && status >= 0 && status < static_cast<int>(Status::Count);
                report.status = static_cast<Status>(status);
                break;
            case 1: valid = ParseNumber(value, report.runtime); break;
            case 2: report.instance = value; break;
            case 3: valid = ParseNumber(value, report.loader_ms); break;
            case 4: valid = ParseNumber(value, report.instance_ms); break;
            case 5: valid = ParseNumber(value, report.devices_ms); break;
            case 6: report.cause = value; break;
            default: report.advice = value; break;
            }
            if (!valid) {
                return std::nullopt;
            }
            continue;
        }
        const std::size_t first = value.find('\t');
        const std::size_t second = first == std::string_view::npos ? first : value.find('\t', first + 1);
        Device device;
        if (key != "device" || second == std::string_view::npos || report.devices.size() == kMaxDevices ||
            !ParseNumber(value.substr(0, first), device.api)) {
            return std::nullopt;
        }
        device.name = value.substr(first + 1, second - first - 1);
        device.missing = value.substr(second + 1);
        report.devices.push_back(std::move(device));
    }
    const bool usable_device = std::any_of(report.devices.begin(), report.devices.end(),
                                           [](const Device& device) { return device.missing.empty(); });
    if (seen != 0xffu || report.usable() != usable_device) {
        return std::nullopt;
    }
    return report;
}

// The game's renderer: the launcher's reason for leaving Vulkan alone stands, so Auto does not ask a second time.
inline TsrRenderer::Resolution ResolveForGame(TsrRenderer::Choice choice,
                                              const std::function<bool(std::string& problem)>& vulkan_usable) {
    return TsrRenderer::ResolveAtStart(choice, std::getenv(kAutoSkipVulkanVariable), vulkan_usable);
}

// The game's renderer for the loaded settings, made the active one (gpu/shim/tsrgpu.cpp).
TsrRenderer::Backend SelectRenderer(const std::function<bool(std::string& problem)>& vulkan_usable);

// The system's Vulkan, asked in this process (gpu/shim/tsr_gpu_list.cpp). A library is named by tests only.
Report ProbeSystem(const char* library = nullptr);

} // namespace TsrGpuProbe
