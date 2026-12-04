#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/image.h"

#include <array>
#include <filesystem>
#include <memory>

namespace dd_renderer {

/// 材质引用的 PNG；ORM 的 RGB 依次存储遮蔽、粗糙度和金属度。
struct Material {
    std::filesystem::path diffuseTexturePath;
    std::filesystem::path normalTexturePath;
    std::filesystem::path ormTexturePath;
    bool operator==(const Material&) const = default;
};

/// 将 PNG 像素上传到 GPU 图像，创建采样器，并提供材质的描述符集布局和描述符集。
class ModelTexture {
public:
    ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Material& material);
    ~ModelTexture();
    ModelTexture(const ModelTexture&) = delete;
    ModelTexture& operator=(const ModelTexture&) = delete;

    VkDescriptorSetLayout layout() const noexcept { return layout_; }
    VkDescriptorSet set() const noexcept { return set_; }

private:
    void release() noexcept;
    VkDevice device_;
    std::array<std::unique_ptr<dd_vulkan::Image>, 3> images_;
    VkSampler sampler_{};
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet set_{};
};

} // namespace dd_renderer
