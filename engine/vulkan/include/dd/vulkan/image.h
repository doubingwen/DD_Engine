#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace dd_vulkan {

/// 管理单 mip 级的二维 VkImage、设备本地内存和图像视图，支持二维数组纹理。
class Image {
public:
    Image(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
          VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, std::uint32_t arrayLayers = 1);
    ~Image();
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    [[nodiscard]] VkImage handle() const noexcept { return image_; }
    [[nodiscard]] VkImageView view() const noexcept { return view_; }
    [[nodiscard]] VkImageView layerView(std::uint32_t layer) const;
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }

private:
    void release() noexcept;
    VkDevice device_;
    VkExtent2D extent_;
    VkImage image_{};
    VkImageView view_{};
    std::vector<VkImageView> layerViews_;
    VkDeviceMemory memory_{};
};

} // namespace dd_vulkan
