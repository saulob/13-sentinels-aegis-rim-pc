// SPDX-License-Identifier: GPL-2.0-or-later
// Whether Vulkan can run the renderer, and on which devices. No logical device is created.

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include <fmt/format.h>

#include "common/types.h"
#include "tsr_gpu_list.h"
#include "sdl_window.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_platform.h"

static_assert(Vulkan::TargetVulkanApiVersion == VK_API_VERSION_1_3, "kRequiredVersion names it");

namespace TsrGpuProbe {
namespace {

int Since(std::chrono::steady_clock::time_point start) {
    return static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

Report& Refuse(Report& report, Status status, std::string cause, std::string advice) {
    report.status = status;
    report.cause = std::move(cause);
    report.advice = std::move(advice);
    return report;
}

Report& Damaged(Report& report) {
    return Refuse(report, Status::NoEntryPoint, "This system's Vulkan library is damaged or incomplete.",
                  "Reinstall your graphics driver and try again.");
}

Report& NoDriver(Report& report, Status status) {
    return Refuse(report, status, "No Vulkan graphics driver was found.",
                  "Install or update your graphics driver and try again.");
}

} // namespace

Report Probe(Entry entry) {
    using namespace Vulkan;
    Report report;
    if (!entry.loader) {
        return Refuse(report, Status::NoLoader, "Vulkan is not installed on this system.",
                      "Install your graphics driver's Vulkan support and try again.");
    }
    if (!entry.address) {
        return Damaged(report);
    }
    const auto instance_start = std::chrono::steady_clock::now();
    VULKAN_HPP_DEFAULT_DISPATCHER.init(entry.address);
    if (!VULKAN_HPP_DEFAULT_DISPATCHER.vkCreateInstance) {
        return Damaged(report);
    }
    report.runtime = VK_API_VERSION_1_0;
    if (VULKAN_HPP_DEFAULT_DISPATCHER.vkEnumerateInstanceVersion) {
        const auto [result, value] = vk::enumerateInstanceVersion();
        if (result == vk::Result::eSuccess) {
            report.runtime = value;
        }
    }
    if (report.runtime < TargetVulkanApiVersion) {
        return Refuse(report, Status::OldRuntime,
                      fmt::format("This system's Vulkan runtime supports only {}, but Vulkan {} or newer is required.",
                                  VersionText(report.runtime), kRequiredVersion),
                      "Update your graphics driver and Vulkan runtime, and try again.");
    }
    auto created = CreateProbeInstance();
    report.instance_ms = Since(instance_start);
    report.instance = vk::to_string(created.result);
    if (created.result == vk::Result::eErrorIncompatibleDriver) {
        return NoDriver(report, Status::NoDriver);
    }
    if (created.result != vk::Result::eSuccess) {
        return Refuse(report, Status::InstanceFailed,
                      fmt::format("Vulkan could not be started ({}).", report.instance),
                      "Update your graphics driver and try again.");
    }
    if (!VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyInstance) {
        (void)created.value.release(); // nothing can destroy it
        return Damaged(report);
    }
    const auto& dispatcher = VULKAN_HPP_DEFAULT_DISPATCHER;
    if (!dispatcher.vkEnumeratePhysicalDevices || !dispatcher.vkGetPhysicalDeviceProperties ||
        !dispatcher.vkEnumerateDeviceExtensionProperties || !dispatcher.vkGetPhysicalDeviceFeatures2) {
        return Damaged(report);
    }
    const auto devices_start = std::chrono::steady_clock::now();
    const auto [devices_result, devices] = created.value->enumeratePhysicalDevices();
    if (devices_result != vk::Result::eSuccess) {
        report.devices_ms = Since(devices_start);
        return Refuse(report, Status::EnumerationFailed,
                      fmt::format("Vulkan could not list the graphics cards ({}).", vk::to_string(devices_result)),
                      "Update your graphics driver and try again.");
    }
    bool usable = false;
    for (const auto& physical : devices) {
        if (report.devices.size() == kMaxDevices) {
            break;
        }
        const auto properties = physical.getProperties();
        Device device{std::string(properties.deviceName.data()), properties.apiVersion, MissingRequirements(physical)};
        usable |= device.missing.empty();
        report.devices.push_back(std::move(device));
    }
    report.devices_ms = Since(devices_start);
    if (report.devices.empty()) {
        return NoDriver(report, Status::NoDevice);
    }
    if (!usable) {
        return Refuse(report, Status::Incompatible,
                      fmt::format("No graphics card here supports Vulkan {} with the features the game needs.", kRequiredVersion),
                      "Update your graphics driver and try again.");
    }
    report.status = Status::Usable;
    return report;
}

Report ProbeSystem(const char* library) {
    const auto start = std::chrono::steady_clock::now();
    const std::string name = library ? library : "";
    static std::unique_ptr<vk::detail::DynamicLoader> loader;
    static std::string loaded;
    if (!loader || !loader->success() || loaded != name) {
        loader = std::make_unique<vk::detail::DynamicLoader>(name);
        loaded = name;
    }
    Entry entry;
    entry.loader = loader->success();
    if (entry.loader) {
        entry.address = loader->getProcAddress<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
    }
    const int loader_ms = Since(start);
    Report report = Probe(entry);
    report.loader_ms = loader_ms;
    return report;
}

} // namespace TsrGpuProbe

// A success is remembered; a failure is asked again, as the player may have installed a driver meanwhile.
extern "C" int tsr_check_vulkan(char* cause, size_t cause_size, char* advice, size_t advice_size) {
    static bool usable = false;
    if (usable) {
        return 1;
    }
    const auto report = TsrGpuProbe::ProbeSystem();
    usable = report.usable();
    if (usable) {
        return 1;
    }
    std::printf("Graphics: %s %s\n", report.cause.c_str(), report.advice.c_str());
    std::snprintf(cause, cause_size, "%s", report.cause.c_str());
    std::snprintf(advice, advice_size, "%s", report.advice.c_str());
    return 0;
}
