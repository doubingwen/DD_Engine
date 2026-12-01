#pragma once

#include "dd/vulkan/instance.h"

#include <vector>

namespace dd_vulkan {

/// 保存枚举到的物理设备句柄、设备属性和队列族信息，供逻辑设备创建时选择。
struct PhysicalDeviceInfo {
    // Borrowed from the Vulkan instance used to enumerate this device.
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::vector<VkQueueFamilyProperties> queueFamilies;
};

[[nodiscard]] std::vector<PhysicalDeviceInfo> enumeratePhysicalDevices(const Instance& instance);

} // namespace dd_vulkan
