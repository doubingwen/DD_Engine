#include "dd/vulkan/device.h"
#include "dd/vulkan/check_result.h"

#include "vulkan_query.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace dd_vulkan {
namespace {

/// 记录选中的物理设备索引及图形、呈现队列族索引，供创建逻辑设备时使用。
struct QueueSelection {
    std::size_t deviceIndex;
    std::uint32_t graphicsFamily;
    std::uint32_t presentFamily;
};

bool supportsRendering(VkPhysicalDevice physicalDevice) {
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
    };
    VkPhysicalDeviceFeatures2 features{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &vulkan13,
    };
    vkGetPhysicalDeviceFeatures2(physicalDevice, &features);
    if (!vulkan13.dynamicRendering || !vulkan13.synchronization2) {
        return false;
    }

    const auto extensions = queryVkList<VkExtensionProperties>(
        [physicalDevice](std::uint32_t* count, VkExtensionProperties* items) {
            return vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, count, items);
        },
        "vkEnumerateDeviceExtensionProperties");
    return std::ranges::any_of(extensions, [](const VkExtensionProperties& extension) {
        return std::string_view(extension.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    });
}

QueueSelection selectQueues(const std::vector<PhysicalDeviceInfo>& physicalDevices, VkSurfaceKHR surface) {
    for (std::size_t deviceIndex = 0; deviceIndex < physicalDevices.size(); ++deviceIndex) {
        const auto& physicalDevice = physicalDevices[deviceIndex];
        if (physicalDevice.properties.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        if (surface != VK_NULL_HANDLE && !supportsRendering(physicalDevice.handle)) {
            continue;
        }

        std::optional<std::uint32_t> graphicsFamily;
        std::optional<std::uint32_t> presentFamily;
        for (std::uint32_t familyIndex = 0; familyIndex < physicalDevice.queueFamilies.size(); ++familyIndex) {
            const auto& family = physicalDevice.queueFamilies[familyIndex];
            const bool supportsGraphics = (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            if (surface == VK_NULL_HANDLE) {
                if (supportsGraphics) {
                    return {deviceIndex, familyIndex, familyIndex};
                }
                continue;
            }

            VkBool32 supportsPresent = VK_FALSE;
            checkVkResult(vkGetPhysicalDeviceSurfaceSupportKHR(
                physicalDevice.handle, familyIndex, surface, &supportsPresent),
                "vkGetPhysicalDeviceSurfaceSupportKHR");
            const bool supportsRenderingQueue = supportsGraphics && (family.queueFlags & VK_QUEUE_COMPUTE_BIT);
            if (supportsRenderingQueue && supportsPresent) {
                return {deviceIndex, familyIndex, familyIndex};
            }
            if (supportsRenderingQueue && !graphicsFamily) {
                graphicsFamily = familyIndex;
            }
            if (supportsPresent && !presentFamily) {
                presentFamily = familyIndex;
            }
        }
        if (graphicsFamily && presentFamily) {
            return {deviceIndex, *graphicsFamily, *presentFamily};
        }
    }

    if (surface != VK_NULL_HANDLE) {
        throw std::runtime_error("No Vulkan 1.3 device supports a graphics/compute queue and window presentation");
    }
    throw std::runtime_error("No Vulkan 1.3 physical device with a graphics queue family was found");
}

} // namespace

Device::Device(const std::vector<PhysicalDeviceInfo>& physicalDevices, VkSurfaceKHR surface) {
    const auto selection = selectQueues(physicalDevices, surface);
    physicalDeviceIndex_ = selection.deviceIndex;
    graphicsQueueFamilyIndex_ = selection.graphicsFamily;
    presentQueueFamilyIndex_ = selection.presentFamily;

    const float queuePriority = 1.0f;
    const VkDeviceQueueCreateInfo graphicsQueueInfo{
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = graphicsQueueFamilyIndex_,
        .queueCount = 1,
        .pQueuePriorities = &queuePriority,
    };
    VkDeviceQueueCreateInfo queueInfos[] = {graphicsQueueInfo, graphicsQueueInfo};
    queueInfos[1].queueFamilyIndex = presentQueueFamilyIndex_;
    const bool sharedFamily = (graphicsQueueFamilyIndex_ == presentQueueFamilyIndex_);

    const char* swapchainExtension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .synchronization2 = VK_TRUE,
        .dynamicRendering = VK_TRUE,
    };
    const auto& selectedDevice = physicalDevices[physicalDeviceIndex_];
    VkPhysicalDeviceFeatures supportedFeatures{};
    vkGetPhysicalDeviceFeatures(selectedDevice.handle, &supportedFeatures);
    const VkPhysicalDeviceFeatures enabledFeatures{
        .samplerAnisotropy = supportedFeatures.samplerAnisotropy,
    };
    if (enabledFeatures.samplerAnisotropy)
        maxSamplerAnisotropy_ = selectedDevice.properties.limits.maxSamplerAnisotropy;

    VkDeviceCreateInfo deviceInfo{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = sharedFamily ? 1u : 2u,
        .pQueueCreateInfos = queueInfos,
        .pEnabledFeatures = &enabledFeatures,
    };
    if (surface != VK_NULL_HANDLE) {
        deviceInfo.pNext = &vulkan13;
        deviceInfo.enabledExtensionCount = 1;
        deviceInfo.ppEnabledExtensionNames = &swapchainExtension;
    }

    checkVkResult(vkCreateDevice(selectedDevice.handle, &deviceInfo, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, graphicsQueueFamilyIndex_, 0, &graphicsQueue_);
    if (surface != VK_NULL_HANDLE) {
        vkGetDeviceQueue(device_, presentQueueFamilyIndex_, 0, &presentQueue_);
    }
}

Device::~Device() {
    vkDestroyDevice(device_, nullptr);
}

std::size_t Device::physicalDeviceIndex() const noexcept {
    return physicalDeviceIndex_;
}

std::uint32_t Device::graphicsQueueFamilyIndex() const noexcept {
    return graphicsQueueFamilyIndex_;
}

std::uint32_t Device::presentQueueFamilyIndex() const noexcept {
    return presentQueueFamilyIndex_;
}

VkDevice Device::handle() const noexcept {
    return device_;
}

VkQueue Device::graphicsQueue() const noexcept {
    return graphicsQueue_;
}

VkQueue Device::presentQueue() const noexcept {
    return presentQueue_;
}

float Device::maxSamplerAnisotropy() const noexcept {
    return maxSamplerAnisotropy_;
}

void Device::submitUploadAndWait(const std::function<void(VkCommandBuffer)>& recordCommands) const {
    const VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, .queueFamilyIndex = graphicsQueueFamilyIndex_};
    VkCommandPool pool;
    checkVkResult(vkCreateCommandPool(device_, &poolInfo, nullptr, &pool), "vkCreateCommandPool(upload)");
    VkFence finished = VK_NULL_HANDLE;
    try {
        const VkCommandBufferAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        VkCommandBuffer commands;
        checkVkResult(vkAllocateCommandBuffers(device_, &allocate, &commands), "vkAllocateCommandBuffers(upload)");
        const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        checkVkResult(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer(upload)");

        recordCommands(commands);
        checkVkResult(vkEndCommandBuffer(commands), "vkEndCommandBuffer(upload)");

        const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence fence;
        checkVkResult(vkCreateFence(device_, &fenceInfo, nullptr, &fence), "vkCreateFence(upload)");
        finished = fence;
        const VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1, .pCommandBuffers = &commands};
        checkVkResult(vkQueueSubmit(graphicsQueue_, 1, &submit, finished), "vkQueueSubmit(upload)");
        const VkResult result = vkWaitForFences(device_, 1, &finished, VK_TRUE, UINT64_MAX);
        if (result != VK_SUCCESS) {
            vkQueueWaitIdle(graphicsQueue_);
            checkVkResult(result, "vkWaitForFences(upload)");
        }
    } catch (...) {
        vkDestroyFence(device_, finished, nullptr);
        vkDestroyCommandPool(device_, pool, nullptr);
        throw;
    }
    vkDestroyFence(device_, finished, nullptr);
    vkDestroyCommandPool(device_, pool, nullptr);
}

} // namespace dd_vulkan
