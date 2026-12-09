#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/image.h"
#include "dd/vulkan/upload_buffer.h"

#include <array>
#include <filesystem>
#include <memory>
#include <vector>

namespace dd_renderer {

/// glTF 图像可指向外部文件或 GLB 中的一段编码数据。
struct TextureSource {
    std::filesystem::path path;
    std::shared_ptr<const std::vector<std::uint8_t>> encoded;
    bool operator==(const TextureSource&) const = default;
};

struct MaterialParameters {
    float alphaCutoff = 0.0f;
    float roughness = 1.0f;
    float metallic = 1.0f;
    float padding{};
    std::array<float, 4> baseColor{1, 1, 1, 1};
    std::array<float, 4> emission{};
    bool operator==(const MaterialParameters&) const = default;
};
static_assert(sizeof(MaterialParameters) == 48);

enum class AlphaMode { Opaque, Mask, Blend };

/// 材质引用的纹理；ORM 的 RGB 依次存储遮蔽、粗糙度和金属度。
struct Material {
    AlphaMode alphaMode = AlphaMode::Opaque;
    TextureSource diffuse, normal, orm, emissive;
    MaterialParameters parameters;
    bool doubleSided = false;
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
    dd_vulkan::UploadBuffer materialUniforms_;
    std::array<std::unique_ptr<dd_vulkan::Image>, 4> images_;
    VkSampler sampler_{};
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
    VkDescriptorSet set_{};
};

} // namespace dd_renderer
