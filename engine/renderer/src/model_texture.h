#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/image.h"

#include <filesystem>
#include <memory>

namespace dd_renderer {

/// 将 PNG 像素上传到 GPU 图像，创建采样器，并提供材质的描述符集布局和描述符集。
class ModelTexture {
public:
    ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                 VkCommandBuffer commands, const std::filesystem::path& file);
    ~ModelTexture();
    ModelTexture(const ModelTexture&) = delete;
    ModelTexture& operator=(const ModelTexture&) = delete;

    VkDescriptorSetLayout layout() const noexcept { return layout_; }
    VkDescriptorSet set() const noexcept { return set_; }

private:
    void release() noexcept;
    VkDevice device_;
    std::unique_ptr<dd_vulkan::Image> image_;
    VkSampler sampler_{};
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet set_{};
};

} // namespace dd_renderer
