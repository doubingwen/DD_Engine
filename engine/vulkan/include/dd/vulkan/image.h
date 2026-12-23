#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace dd_vulkan {

/// 管理二维 VkImage、设备本地内存和图像视图，支持 mip 链和数组图层。
class Image {
public:
    Image(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
          VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, std::uint32_t arrayLayers = 1,
          std::uint32_t mipLevels = 1);
    ~Image();
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    [[nodiscard]] VkImage handle() const noexcept { return image_; }
    [[nodiscard]] VkImageView view() const noexcept { return view_; }
    [[nodiscard]] VkImageView layerView(std::uint32_t layer) const;
    [[nodiscard]] std::uint32_t mipLevels() const noexcept { return mipLevels_; }
    [[nodiscard]] VkExtent2D extent() const noexcept { return extent_; }

    /// 录制单层二维颜色纹理的首次上传，生成 mip 链并转为指定着色器阶段可采样的只读布局。
    void recordPixelCopy(VkCommandBuffer cmd, VkBuffer staging, VkPipelineStageFlags2 samplingStages) const;

private:
    void release() noexcept;
    VkDevice device_;
    VkExtent2D extent_;
    std::uint32_t mipLevels_;
    VkImage image_{};
    VkImageView view_{};
    std::vector<VkImageView> layerViews_;
    VkDeviceMemory memory_{};
};

} // namespace dd_vulkan
