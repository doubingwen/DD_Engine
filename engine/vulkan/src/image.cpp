#include "dd/vulkan/image.h"
#include "dd/vulkan/check_result.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <stdexcept>

namespace dd_vulkan {
namespace {

void transitionMipLevels(VkCommandBuffer cmd, VkImage image, std::uint32_t first, std::uint32_t count,
                         VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                         VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage, .srcAccessMask = srcAccess,
        .dstStageMask = dstStage, .dstAccessMask = dstAccess,
        .oldLayout = oldLayout, .newLayout = newLayout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = first,
                                            .levelCount = count, .layerCount = 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                               .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace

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

void Image::recordPixelCopy(VkCommandBuffer cmd, VkBuffer staging, VkPipelineStageFlags2 samplingStages) const {
    constexpr auto transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    transitionMipLevels(cmd, image_, 0, mipLevels_,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_PIPELINE_STAGE_2_NONE, 0, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy copy{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {extent_.width, extent_.height, 1},
    };
    vkCmdCopyBufferToImage(cmd, staging, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    VkOffset3D srcSize{static_cast<int32_t>(extent_.width), static_cast<int32_t>(extent_.height), 1};
    for (std::uint32_t level = 1; level < mipLevels_; ++level) {
        // 上一层已经写好，现在作为 blit 源生成下一层。
        transitionMipLevels(cmd, image_, level - 1, 1,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
        const VkOffset3D dstSize{std::max(1, srcSize.x / 2), std::max(1, srcSize.y / 2), 1};
        const VkImageBlit blit{
            .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level - 1, .layerCount = 1},
            .srcOffsets = {{}, srcSize},
            .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level, .layerCount = 1},
            .dstOffsets = {{}, dstSize},
        };
        vkCmdBlitImage(cmd, image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        srcSize = dstSize;
    }
    // 前面的层已转为 SRC，最后一层仍在 DST；分别过渡到着色器采样布局。
    const auto last = mipLevels_ - 1;
    if (last > 0) {
        transitionMipLevels(cmd, image_, 0, last,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            transfer, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            samplingStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    transitionMipLevels(cmd, image_, last, 1,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, samplingStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void Image::release() noexcept {
    for (const VkImageView layer : layerViews_) vkDestroyImageView(device_, layer, nullptr);
    vkDestroyImageView(device_, view_, nullptr);
    vkDestroyImage(device_, image_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

} // namespace dd_vulkan
