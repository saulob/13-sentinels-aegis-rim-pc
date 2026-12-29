// A Vulkan library for the launcher's tests, loaded through the product's own dynamic loading: the made-up driver of
// vulkan_probe_driver.h behaving as TSR_TEST_VULKAN_MODE says. Only test targets build or load it.
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <thread>

#include "vulkan_probe_driver.h"

#ifdef _WIN32
#define TSR_FAKE_EXPORT __declspec(dllexport)
#else
#define TSR_FAKE_EXPORT __attribute__((visibility("default")))
#endif

namespace {

std::string_view Mode() {
    static const std::string mode = [] {
        const char* value = std::getenv("TSR_TEST_VULKAN_MODE");
        return std::string(value ? value : "good");
    }();
    return mode;
}

void Crash() {
    volatile int* nothing = nullptr;
    *nothing = 1;
}

struct FailsWhenUnloaded {
    ~FailsWhenUnloaded() {
        const char* mode = std::getenv("TSR_TEST_VULKAN_MODE");
        if (mode && std::string_view(mode) == "unload-crash") {
            Crash();
        }
    }
} fails_when_unloaded;

VkResult VKAPI_CALL Enumerate(VkInstance instance, std::uint32_t* count, VkPhysicalDevice* devices) {
    if (Mode() == "crash") {
        Crash();
    }
    while (Mode() == "hang") {
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    if (Mode() == "incomplete") {
        if (devices) {
            return VK_INCOMPLETE;
        }
        *count = 1;
        return VK_SUCCESS;
    }
    return sim::EnumeratePhysicalDevices(instance, count, devices);
}

void VKAPI_CALL Destroy(VkInstance instance, const VkAllocationCallbacks* allocator) {
    if (Mode() == "destroy-crash") {
        Crash();
    }
    sim::DestroyInstance(instance, allocator);
}

PFN_vkVoidFunction VKAPI_CALL GetInstanceProc(VkInstance instance, const char* name) {
    const std::string_view wanted = name;
    if (wanted == "vkEnumeratePhysicalDevices" && !sim::driver.absent.contains(name)) {
        return reinterpret_cast<PFN_vkVoidFunction>(&Enumerate);
    }
    if (wanted == "vkDestroyInstance" && !sim::driver.absent.contains(name)) {
        return reinterpret_cast<PFN_vkVoidFunction>(&Destroy);
    }
    if (wanted == "vkGetInstanceProcAddr") {
        return reinterpret_cast<PFN_vkVoidFunction>(&GetInstanceProc);
    }
    return sim::GetInstanceProc(instance, name);
}

void Arrange() {
    sim::driver = {};
    const std::string_view mode = Mode();
    if (mode == "damaged") {
        sim::driver.absent = {"vkCreateInstance"};
    } else if (mode == "old") {
        sim::driver.loader_version = VK_API_VERSION_1_2;
    } else if (mode == "version-fails") {
        sim::driver.version_result = VK_ERROR_OUT_OF_HOST_MEMORY;
    } else if (mode == "no-version-function") {
        sim::driver.absent = {"vkEnumerateInstanceVersion"};
    } else if (mode == "incompatible-driver") {
        sim::driver.create = VK_ERROR_INCOMPATIBLE_DRIVER;
    } else if (mode == "refused") {
        sim::driver.create = VK_ERROR_INITIALIZATION_FAILED;
    } else if (mode == "no-devices") {
        sim::driver.devices.clear();
    } else if (mode == "incompatible-device") {
        sim::driver.devices = {sim::Without(VK_KHR_SWAPCHAIN_EXTENSION_NAME)};
    } else if (mode == "device-lost") {
        sim::driver.enumerate = VK_ERROR_DEVICE_LOST;
    } else if (mode == "invalid-result") {
        sim::driver.enumerate = static_cast<VkResult>(-999999);
    } else if (mode == "basic-render") {
        sim::Device basic{"Microsoft Basic Render Driver"};
        basic.extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        sim::driver.devices = {basic};
    } else if (mode == "virtual-gpu") {
        sim::Device virtual_card{"Virtual GPU"};
        virtual_card.api = VK_API_VERSION_1_1;
        sim::driver.devices = {virtual_card};
    } else if (mode == "hybrid") {
        sim::Device integrated{"Integrated Graphics"};
        integrated.null_descriptor = false;
        sim::driver.devices = {integrated, sim::Device{"Discrete Card"}};
    } else if (mode == "two-cards") {
        sim::driver.devices = {sim::Device{"First Card"}, sim::Device{"Second Card"}};
    } else if (mode == "twins") {
        sim::driver.devices = {sim::Device{"Twin Card"}, sim::Device{"Twin Card"}};
    }
}

} // namespace

extern "C" TSR_FAKE_EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name) {
    static const bool arranged = (Arrange(), true);
    (void)arranged;
    return GetInstanceProc(instance, name);
}
