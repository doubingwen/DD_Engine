#include "dd/vulkan/image.h"
#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <stdexcept>

namespace dd_vulkan {

Image::Image(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
             VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect)
    : device_(device), extent_(extent) {
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format,
        .extent = {extent.width, extent.height, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    checkVkResult(vkCreateImage(device_, &info, nullptr, &image_), "vkCreateImage");
    try {
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, image_, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);
        std::uint32_t type = 0;
        for (; type < properties.memoryTypeCount; ++type) {
            if ((requirements.memoryTypeBits & (1u << type)) &&
                (properties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
        }
        if (type == properties.memoryTypeCount) throw std::runtime_error("No device-local image memory");
        const VkMemoryAllocateInfo allocation{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = requirements.size, .memoryTypeIndex = type,
        };
        checkVkResult(vkAllocateMemory(device_, &allocation, nullptr, &memory_), "vkAllocateMemory(image)");
        checkVkResult(vkBindImageMemory(device_, image_, memory_, 0), "vkBindImageMemory");
        const VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image_,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
            .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = 1},
        };
        checkVkResult(vkCreateImageView(device_, &viewInfo, nullptr, &view_), "vkCreateImageView");
    } catch (...) {
        release();
        throw;
    }
}

Image::~Image() { release(); }

void Image::release() noexcept {
    vkDestroyImageView(device_, view_, nullptr);
    vkDestroyImage(device_, image_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

} // namespace dd_vulkan
