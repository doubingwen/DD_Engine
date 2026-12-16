#include "dd/vulkan/device.h"
#include "dd/vulkan/check_result.h"

#include "vulkan_query.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace dd_vulkan {
namespace {

// Vulkan 1.3 已包含缓冲设备地址。计算着色器里的 Ray Query 只需额外启用这三个扩展。
constexpr const char* rayQueryExtensions[] = {
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_RAY_QUERY_EXTENSION_NAME,
};

struct DeviceCapabilities {
    bool windowRendering;
    bool rayQuery;
    bool materialTextureIndexing;
    VkBool32 samplerAnisotropy;
};

/// 记录选中的物理设备索引及图形、呈现队列族索引，供创建逻辑设备时使用。
struct QueueSelection {
    std::size_t deviceIndex;
    std::uint32_t graphicsFamily;
    std::uint32_t presentFamily;
    DeviceCapabilities capabilities;
};

DeviceCapabilities queryCapabilities(VkPhysicalDevice physicalDevice) {
    const auto extensions = queryVkList<VkExtensionProperties>(
        [physicalDevice](std::uint32_t* count, VkExtensionProperties* items) {
            return vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, count, items);
        },
        "vkEnumerateDeviceExtensionProperties");
    const auto hasExtension = [&extensions](std::string_view name) {
        return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
            return name == extension.extensionName;
        });
    };
    const bool hasRayExtensions = std::ranges::all_of(rayQueryExtensions, hasExtension);

    // 先查询支持情况。缺少扩展或任意一个功能时仍保留原来的光栅渲染路径。
    // 只有命中后读取材质才需要纹理数组。天空可见度仍只依赖基础射线查询。
    VkPhysicalDeviceDescriptorIndexingFeatures indexing{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
    };
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
        .pNext = &indexing,
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext = &rayQuery,
    };
    VkPhysicalDeviceBufferDeviceAddressFeatures address{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
        .pNext = &acceleration,
    };
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = hasRayExtensions ? &address : nullptr,
    };
    VkPhysicalDeviceFeatures2 features{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &vulkan13,
    };
    vkGetPhysicalDeviceFeatures2(physicalDevice, &features);
    return {
        .windowRendering = vulkan13.dynamicRendering && vulkan13.synchronization2 &&
                           hasExtension(VK_KHR_SWAPCHAIN_EXTENSION_NAME),
        .rayQuery = hasRayExtensions && vulkan13.synchronization2 && address.bufferDeviceAddress &&
                    acceleration.accelerationStructure && rayQuery.rayQuery,
        .materialTextureIndexing = indexing.runtimeDescriptorArray && indexing.shaderSampledImageArrayNonUniformIndexing,
        .samplerAnisotropy = features.features.samplerAnisotropy,
    };
}

QueueSelection selectQueues(const std::vector<PhysicalDeviceInfo>& physicalDevices, VkSurfaceKHR surface) {
    for (std::size_t deviceIndex = 0; deviceIndex < physicalDevices.size(); ++deviceIndex) {
        const auto& physicalDevice = physicalDevices[deviceIndex];
        if (physicalDevice.properties.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        const auto capabilities = queryCapabilities(physicalDevice.handle);
        if (surface != VK_NULL_HANDLE && !capabilities.windowRendering) {
            continue;
        }

        std::optional<std::uint32_t> graphicsFamily;
        std::optional<std::uint32_t> presentFamily;
        for (std::uint32_t familyIndex = 0; familyIndex < physicalDevice.queueFamilies.size(); ++familyIndex) {
            const auto& family = physicalDevice.queueFamilies[familyIndex];
            const bool supportsGraphics = (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            const bool supportsRenderingQueue = supportsGraphics && (family.queueFlags & VK_QUEUE_COMPUTE_BIT);
            if (surface == VK_NULL_HANDLE) {
                if (supportsRenderingQueue) {
                    return {deviceIndex, familyIndex, familyIndex, capabilities};
                }
                if (supportsGraphics && !graphicsFamily) graphicsFamily = familyIndex;
                continue;
            }

            VkBool32 supportsPresent = VK_FALSE;
            checkVkResult(vkGetPhysicalDeviceSurfaceSupportKHR(
                physicalDevice.handle, familyIndex, surface, &supportsPresent),
                "vkGetPhysicalDeviceSurfaceSupportKHR");
            if (supportsRenderingQueue && supportsPresent) {
                return {deviceIndex, familyIndex, familyIndex, capabilities};
            }
            if (supportsRenderingQueue && !graphicsFamily) {
                graphicsFamily = familyIndex;
            }
            if (supportsPresent && !presentFamily) {
                presentFamily = familyIndex;
            }
        }
        if (surface == VK_NULL_HANDLE && graphicsFamily) {
            return {deviceIndex, *graphicsFamily, *graphicsFamily, capabilities};
        }
        if (graphicsFamily && presentFamily) {
            return {deviceIndex, *graphicsFamily, *presentFamily, capabilities};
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

    const auto& selectedDevice = physicalDevices[physicalDeviceIndex_];
    const auto queueFlags = selectedDevice.queueFamilies[graphicsQueueFamilyIndex_].queueFlags;
    rayQueryEnabled_ = selection.capabilities.rayQuery && (queueFlags & VK_QUEUE_COMPUTE_BIT);
    rayMaterialTexturesEnabled_ = rayQueryEnabled_ && selection.capabilities.materialTextureIndexing;
    std::vector<const char*> extensions;
    if (surface != VK_NULL_HANDLE) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (rayQueryEnabled_) {
        extensions.insert(extensions.end(), std::begin(rayQueryExtensions), std::end(rayQueryExtensions));
    }

    // 创建设备时仅请求使用到的功能，避免把查询返回的其他可选功能全部开启。
    VkPhysicalDeviceDescriptorIndexingFeatures indexing{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
        .shaderSampledImageArrayNonUniformIndexing = VK_TRUE,
        .runtimeDescriptorArray = VK_TRUE,
    };
    VkPhysicalDeviceRayQueryFeaturesKHR rayQuery{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
        .pNext = rayMaterialTexturesEnabled_ ? &indexing : nullptr,
        .rayQuery = VK_TRUE,
    };
    VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext = &rayQuery,
        .accelerationStructure = VK_TRUE,
    };
    VkPhysicalDeviceBufferDeviceAddressFeatures address{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
        .pNext = &acceleration,
        .bufferDeviceAddress = VK_TRUE,
    };
    VkPhysicalDeviceVulkan13Features vulkan13{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = rayQueryEnabled_ ? &address : nullptr,
        .synchronization2 = VK_TRUE,
        .dynamicRendering = surface != VK_NULL_HANDLE ? VK_TRUE : VK_FALSE,
    };
    const VkPhysicalDeviceFeatures enabledFeatures{
        .samplerAnisotropy = selection.capabilities.samplerAnisotropy,
    };
    if (enabledFeatures.samplerAnisotropy)
        maxSamplerAnisotropy_ = selectedDevice.properties.limits.maxSamplerAnisotropy;

    VkDeviceCreateInfo deviceInfo{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = surface != VK_NULL_HANDLE || rayQueryEnabled_ ? &vulkan13 : nullptr,
        .queueCreateInfoCount = sharedFamily ? 1u : 2u,
        .pQueueCreateInfos = queueInfos,
        .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
        .ppEnabledExtensionNames = extensions.data(),
        .pEnabledFeatures = &enabledFeatures,
    };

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

bool Device::supportsRayQuery() const noexcept {
    return rayQueryEnabled_;
}

bool Device::supportsRayMaterialTextures() const noexcept {
    return rayMaterialTexturesEnabled_;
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
