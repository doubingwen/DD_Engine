#pragma once

#include "dd/vulkan/device.h"
#include "dd/vulkan/image.h"
#include "dd/vulkan/upload_buffer.h"

#include <array>
#include <filesystem>
#include <memory>
#include <span>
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

/// 持有单份材质的纹理、参数和描述集，同一模型的材质共享采样器、布局和默认图。
class ModelTexture {
public:
    /// 建模时复用已经解码的自发光像素，算完三角形权重即可释放。
    struct EmissiveTexels {
        std::shared_ptr<const std::uint8_t> rgba;
        int width{};
        int height{};
    };
    ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Material& material);
    static std::vector<std::shared_ptr<ModelTexture>> createForModel(
        const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, std::span<const Material> materials,
        std::span<EmissiveTexels> emissiveTexels = {});
    ~ModelTexture();
    ModelTexture(const ModelTexture&) = delete;
    ModelTexture& operator=(const ModelTexture&) = delete;

    VkDescriptorSetLayout layout() const noexcept;
    VkDescriptorSet set() const noexcept { return set_; }
    /// 依次返回基础色、ORM、自发光的采样描述，供光追复用光栅化所用的贴图和默认图。
    [[nodiscard]] std::array<VkDescriptorImageInfo, 3> diffuseDescriptors() const noexcept;

private:
    struct SharedResources;
    struct TextureUploadBatch;
    ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Material& material,
                 std::shared_ptr<SharedResources> shared);
    void initializeDescriptors(TextureUploadBatch& uploads, const Material& material);
    std::shared_ptr<SharedResources> shared_;
    dd_vulkan::UploadBuffer materialUniforms_;
    std::array<std::shared_ptr<dd_vulkan::Image>, 4> images_;
    std::array<VkDescriptorImageInfo, 4> imageInfos_{};
    VkDescriptorSet set_{};
};

} // namespace dd_renderer
