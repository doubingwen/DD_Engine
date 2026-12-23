#pragma once

#include "dd/renderer/model_texture.h"
#include "dd/vulkan/mesh_buffers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <glm/vec3.hpp>
#include <span>
#include <vector>

namespace dd_renderer {

struct ModelData;

/// 共用顶点和索引缓冲的一段三角形，绘制时绑定对应材质。
struct ModelPrimitive {
    std::uint32_t firstIndex;
    std::uint32_t indexCount;
    std::size_t materialIndex;
    glm::vec3 center{}; // Local sort center for alpha blending.
};

/// 模型空间顶点。tangent.w 表示从法线和切线重建副切线时的符号。
struct ModelVertex {
    float position[3];
    float uv[2];
    float normal[3];
    float tangent[4];
};

/// 场景中可直接绘制的模型，持有材质、顶点缓冲、索引缓冲和纹理。
class Model {
public:
    // binding 0 对应绘制时绑定的顶点缓冲，每个顶点占 sizeof(ModelVertex) 字节。
    static constexpr VkVertexInputBindingDescription modelVertexBindings[] = {
        {.binding = 0, .stride = sizeof(ModelVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    };

    // 对应 geometry.vert 的位置、UV、法线和切线输入。
    static constexpr VkVertexInputAttributeDescription modelVertexAttributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(ModelVertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(ModelVertex, uv)},
        {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(ModelVertex, normal)},
        {.location = 3, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = offsetof(ModelVertex, tangent)},
    };

    Model(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const ModelData& data);

    [[nodiscard]] VkBuffer vertexBuffer() const noexcept;
    [[nodiscard]] VkBuffer indexBuffer() const noexcept;
    [[nodiscard]] std::size_t vertexCount() const noexcept;
    [[nodiscard]] std::uint32_t indexCount() const noexcept;
    [[nodiscard]] const std::array<float, 3>& boundsMin() const noexcept { return boundsMin_; }
    [[nodiscard]] const std::array<float, 3>& boundsMax() const noexcept { return boundsMax_; }
    [[nodiscard]] const Material& material(std::size_t index = 0) const { return materials_.at(index); }
    [[nodiscard]] const ModelTexture& texture(std::size_t index = 0) const { return *textures_.at(index); }
    [[nodiscard]] std::span<const ModelPrimitive> primitives() const noexcept { return primitives_; }

    /// 仅发光部件保留少量 CPU 几何。实例变换后按实际世界面积分配采样概率。
    struct EmissiveTriangle {
        glm::vec3 a, b, c;
        glm::vec3 normal;
        float luminance;
    };
    [[nodiscard]] std::span<const EmissiveTriangle> emissiveTriangles(std::size_t primitive) const {
        return emissiveTriangles_.at(primitive);
    }

private:
    std::vector<Material> materials_;
    std::vector<ModelPrimitive> primitives_;
    std::vector<std::vector<EmissiveTriangle>> emissiveTriangles_;
    std::array<float, 3> boundsMin_{};
    std::array<float, 3> boundsMax_{};
    std::size_t vertexCount_;
    std::uint32_t indexCount_;
    dd_vulkan::MeshBuffers meshBuffers_;
    std::vector<std::shared_ptr<ModelTexture>> textures_;
};

} // namespace dd_renderer
