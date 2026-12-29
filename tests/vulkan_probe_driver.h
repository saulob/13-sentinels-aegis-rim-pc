// A made-up Vulkan driver behind vkGetInstanceProcAddr, for the launcher's detection. No loader, no graphics card.
#pragma once

#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "video_core/renderer_vulkan/vk_common.h"

namespace sim {

inline const std::vector<const char*> kExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME,
                                                     VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
                                                     VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME,
                                                     VK_EXT_ROBUSTNESS_2_EXTENSION_NAME};

struct Device {
    std::string name = "Sim GPU";
    std::uint32_t api = VK_API_VERSION_1_3;
    std::vector<const char*> extensions = kExtensions;
    bool robust_buffer = true, robust_image = true, null_descriptor = true;
    bool extension_query_fails = false;
};

inline Device Without(const char* extension) {
    Device device;
    std::erase_if(device.extensions, [extension](const char* name) { return !std::strcmp(name, extension); });
    return device;
}

struct Driver {
    std::uint32_t loader_version = VK_API_VERSION_1_3;
    VkResult version_result = VK_SUCCESS;
    VkResult create = VK_SUCCESS;
    VkResult enumerate = VK_SUCCESS;
    std::vector<Device> devices = {Device{}};
    std::set<std::string> absent; // entry points this driver does not have
    int instances_created = 0, instances_destroyed = 0;
};
inline Driver driver;

inline const Device& Of(VkPhysicalDevice physical) {
    return driver.devices[reinterpret_cast<std::uintptr_t>(physical) - 1];
}

inline VkResult VKAPI_CALL EnumerateInstanceVersion(std::uint32_t* version) {
    *version = driver.loader_version;
    return driver.version_result;
}
inline VkResult VKAPI_CALL EnumerateInstanceExtensions(const char*, std::uint32_t* count, VkExtensionProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
inline VkResult VKAPI_CALL EnumerateInstanceLayers(std::uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
inline VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* out) {
    if (driver.create == VK_SUCCESS) {
        ++driver.instances_created;
        *out = reinterpret_cast<VkInstance>(std::uintptr_t{0x1000});
    }
    return driver.create;
}
inline void VKAPI_CALL DestroyInstance(VkInstance, const VkAllocationCallbacks*) {
    ++driver.instances_destroyed;
}
inline VkResult VKAPI_CALL EnumeratePhysicalDevices(VkInstance, std::uint32_t* count, VkPhysicalDevice* out) {
    if (driver.enumerate != VK_SUCCESS) {
        return driver.enumerate;
    }
    if (out) {
        for (std::uint32_t i = 0; i < *count; ++i) {
            out[i] = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{i} + 1);
        }
    } else {
        *count = static_cast<std::uint32_t>(driver.devices.size());
    }
    return VK_SUCCESS;
}
inline void VKAPI_CALL GetProperties(VkPhysicalDevice physical, VkPhysicalDeviceProperties* out) {
    *out = {};
    out->apiVersion = Of(physical).api;
    std::strncpy(out->deviceName, Of(physical).name.c_str(), sizeof(out->deviceName) - 1);
}
inline VkResult VKAPI_CALL EnumerateDeviceExtensions(VkPhysicalDevice physical, const char*, std::uint32_t* count,
                                                     VkExtensionProperties* out) {
    const Device& device = Of(physical);
    if (device.extension_query_fails) {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    if (out) {
        for (std::uint32_t i = 0; i < *count; ++i) {
            out[i] = {};
            std::strncpy(out[i].extensionName, device.extensions[i], sizeof(out[i].extensionName) - 1);
        }
    } else {
        *count = static_cast<std::uint32_t>(device.extensions.size());
    }
    return VK_SUCCESS;
}
inline void VKAPI_CALL GetFeatures2(VkPhysicalDevice physical, VkPhysicalDeviceFeatures2* out) {
    for (auto* next = static_cast<VkBaseOutStructure*>(out->pNext); next; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT) {
            auto* robustness = reinterpret_cast<VkPhysicalDeviceRobustness2FeaturesEXT*>(next);
            robustness->robustBufferAccess2 = Of(physical).robust_buffer;
            robustness->robustImageAccess2 = Of(physical).robust_image;
            robustness->nullDescriptor = Of(physical).null_descriptor;
        }
    }
}

inline PFN_vkVoidFunction VKAPI_CALL GetInstanceProc(VkInstance, const char* name) {
    if (driver.absent.contains(name)) {
        return nullptr;
    }
#define SIM_ENTRY(vulkan_name, function)                                                                       \
    if (!std::strcmp(name, vulkan_name)) {                                                                     \
        return reinterpret_cast<PFN_vkVoidFunction>(&function);                                                \
    }
    SIM_ENTRY("vkGetInstanceProcAddr", GetInstanceProc)
    SIM_ENTRY("vkEnumerateInstanceVersion", EnumerateInstanceVersion)
    SIM_ENTRY("vkEnumerateInstanceExtensionProperties", EnumerateInstanceExtensions)
    SIM_ENTRY("vkEnumerateInstanceLayerProperties", EnumerateInstanceLayers)
    SIM_ENTRY("vkCreateInstance", CreateInstance)
    SIM_ENTRY("vkDestroyInstance", DestroyInstance)
    SIM_ENTRY("vkEnumeratePhysicalDevices", EnumeratePhysicalDevices)
    SIM_ENTRY("vkGetPhysicalDeviceProperties", GetProperties)
    SIM_ENTRY("vkEnumerateDeviceExtensionProperties", EnumerateDeviceExtensions)
    SIM_ENTRY("vkGetPhysicalDeviceFeatures2", GetFeatures2)
#undef SIM_ENTRY
    return nullptr;
}

} // namespace sim
