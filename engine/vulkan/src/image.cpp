#include "dd/vulkan/image.h"
#include "dd/vulkan/check_result.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <stdexcept>

namespace dd_vulkan {

Image::Image(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
             VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, std::uint32_t arrayLayers,
             std::uint32_t mipLevels)
    : device_(device), extent_(extent), mipLevels_(mipLevels) {
    if (arrayLayers == 0) throw std::invalid_argument("Image requires at least one array layer");
    if (!extent.width || !extent.height || !mipLevels || mipLevels > std::bit_width(std::max(extent.width, extent.height)))
        throw std::invalid_argument("Invalid image extent or mip level count");
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format,
        .extent = {extent.width, extent.height, 1}, .mipLevels = mipLevels, .arrayLayers = arrayLayers,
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
        VkImageViewCreateInfo viewInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image_,
            .viewType = arrayLayers == 1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY,
            .format = format,
            .subresourceRange = {.aspectMask = aspect, .levelCount = mipLevels, .layerCount = arrayLayers},
        };
        checkVkResult(vkCreateImageView(device_, &viewInfo, nullptr, &view_), "vkCreateImageView");
        if (arrayLayers > 1) {
            layerViews_.resize(arrayLayers);
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.subresourceRange.layerCount = 1;
            for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                viewInfo.subresourceRange.baseArrayLayer = layer;
                checkVkResult(vkCreateImageView(device_, &viewInfo, nullptr, &layerViews_[layer]),
                              "vkCreateImageView (array layer)");
            }
        }
    } catch (...) {
        release();
        throw;
    }
}

Image::~Image() { release(); }

VkImageView Image::layerView(std::uint32_t layer) const {
    if (layerViews_.empty() && layer == 0) return view_;
    return layerViews_.at(layer);
}

void Image::release() noexcept {
    for (const VkImageView layer : layerViews_) vkDestroyImageView(device_, layer, nullptr);
    vkDestroyImageView(device_, view_, nullptr);
    vkDestroyImage(device_, image_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

} // namespace dd_vulkan
