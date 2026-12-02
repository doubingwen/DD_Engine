#pragma once

#include "dd/renderer/model_texture.h"
#include "dd/vulkan/vertex_buffer.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace dd_renderer {

struct ModelData;

/// 描述模型表面的材质，颜色贴图路径来自 OBJ 材质文件中的 map_Kd。
struct Material {
    std::filesystem::path diffuseTexturePath;
};

/// 保存一个渲染顶点的三维位置和纹理坐标 UV。
struct ModelVertex {
    float position[3];
    float uv[2];
};

/// 场景中可直接绘制的模型，持有材质、顶点缓冲、索引缓冲和纹理。
class Model {
public:
    // binding 0 对应绘制时绑定的顶点缓冲，每个顶点占 sizeof(ModelVertex) 字节。
    static constexpr VkVertexInputBindingDescription modelVertexBindings[] = {
        {.binding = 0, .stride = sizeof(ModelVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    };

    // 两个字段取自同一个缓冲，分别对应 model.vert 的 inPosition 和 inUV。
    static constexpr VkVertexInputAttributeDescription modelVertexAttributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(ModelVertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(ModelVertex, uv)},
    };

    Model(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const ModelData& data);

    [[nodiscard]] VkBuffer vertexBuffer() const noexcept;
    [[nodiscard]] VkBuffer indexBuffer() const noexcept;
    [[nodiscard]] std::size_t vertexCount() const noexcept;
    [[nodiscard]] std::uint32_t indexCount() const noexcept;
    [[nodiscard]] const Material& material() const noexcept;
    [[nodiscard]] const ModelTexture& texture() const noexcept;

private:
    Material material_;
    std::size_t vertexCount_;
    std::uint32_t indexCount_;
    dd_vulkan::VertexBuffer vertexBuffer_;
    dd_vulkan::UploadBuffer indexBuffer_;
    ModelTexture texture_;
};

} // namespace dd_renderer
