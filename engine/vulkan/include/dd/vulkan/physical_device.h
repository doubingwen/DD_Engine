#pragma once

#include "dd/vulkan/instance.h"

#include <vector>

namespace dd_vulkan {

struct PhysicalDeviceInfo {
    // Borrowed from the Vulkan instance used to enumerate this device.
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::vector<VkQueueFamilyProperties> queueFamilies;
};

[[nodiscard]] std::vector<PhysicalDeviceInfo> enumeratePhysicalDevices(const Instance& instance);

} // namespace dd_vulkan
