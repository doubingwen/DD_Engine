#pragma once

#include "dd/renderer/scene.h"
#include <cstddef>

namespace dd_renderer {

// 字节 0～63 留给前向绘制的模型矩阵，两条光照管线共用后面的方向光参数。
struct alignas(16) DirectionalLightConstants {
    std::array<float, 3> direction;
    float intensity;
    std::array<float, 3> color;
    float environmentIntensity;
};
static_assert(offsetof(DirectionalLightConstants, intensity) == 12 && offsetof(DirectionalLightConstants, color) == 16);
static_assert(offsetof(DirectionalLightConstants, environmentIntensity) == 28 && sizeof(DirectionalLightConstants) == 32);

inline constexpr VkPushConstantRange lightRange{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(Matrix4), sizeof(DirectionalLightConstants)};
inline void pushDirectionalLight(VkCommandBuffer commands, VkPipelineLayout layout, const Scene& scene,
                                 float environmentIntensity = 0.0f) {
    const auto& light = scene.directionalLight();
    const DirectionalLightConstants constants{light.direction(), light.intensity(), light.color(), environmentIntensity};
    vkCmdPushConstants(commands, layout, lightRange.stageFlags, lightRange.offset, lightRange.size, &constants);
}

} // namespace dd_renderer
