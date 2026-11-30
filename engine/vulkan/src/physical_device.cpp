#include "dd/vulkan/physical_device.h"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace dd_vulkan {

std::vector<PhysicalDeviceInfo> enumeratePhysicalDevices(const Instance& instance) {
    std::vector<VkPhysicalDevice> handles;
    VkResult result;
    do {
        std::uint32_t deviceCount = 0;
        result = vkEnumeratePhysicalDevices(instance.handle(), &deviceCount, nullptr);
        if (result != VK_SUCCESS) {
            throw std::runtime_error(
                "vkEnumeratePhysicalDevices could not query the device count: " + std::to_string(result));
        }
        if (deviceCount == 0) {
            return {};
        }

        handles.resize(deviceCount);
        result = vkEnumeratePhysicalDevices(instance.handle(), &deviceCount, handles.data());
        if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
            throw std::runtime_error(
                "vkEnumeratePhysicalDevices could not query the devices: " + std::to_string(result));
        }
        handles.resize(deviceCount);
        // The list can grow between queries. Count again if the buffer was too small.
    } while (result == VK_INCOMPLETE);

    std::vector<PhysicalDeviceInfo> devices;
    devices.reserve(handles.size());
    for (const VkPhysicalDevice handle : handles) {
        auto& device = devices.emplace_back();
        device.handle = handle;

        VkPhysicalDeviceProperties2 properties{
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        };
        vkGetPhysicalDeviceProperties2(device.handle, &properties);
        device.properties = properties.properties;

        std::uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device.handle, &queueFamilyCount, nullptr);
        device.queueFamilies.resize(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(
            device.handle, &queueFamilyCount, device.queueFamilies.data());
        device.queueFamilies.resize(queueFamilyCount);
    }

    return devices;
}

} // namespace dd_vulkan
