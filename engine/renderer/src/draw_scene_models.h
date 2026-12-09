#pragma once

#include "dd/renderer/scene.h"

namespace dd_renderer {

// GeometryPass 在顶点阶段的推送常量偏移 0 存本帧 M，偏移 64 存上一帧的 P * V * M。
inline constexpr VkPushConstantRange geometryTransformRange{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(Matrix4)};

/// ShadowPass 和 GeometryPass 先绑定各自的管线，再调用此函数向当前命令缓冲录制场景物体的绘制命令。
/// 每个物体使用自己的模型矩阵和网格缓冲，每个部件绑定对应的材质 set 0，并用 vkCmdDrawIndexed 绘制。
/// modelMatrixOffset 是 M 在推送常量中的字节偏移。ShadowPass 将 M 放在光源 VP 矩阵之后。
void drawSceneModels(VkCommandBuffer commands, VkPipelineLayout layout, std::span<const SceneObject> objects,
                     std::uint32_t modelMatrixOffset, std::span<const Matrix4> previousMVP = {});

} // namespace dd_renderer
