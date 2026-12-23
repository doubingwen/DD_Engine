#pragma once

#include "dd/renderer/frame_bindings.h"
#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/image.h"

#include <glm/mat4x4.hpp>
#include <array>
#include <span>
#include <cstddef>
#include <memory>
#include <vector>

namespace dd_renderer {

class Scene;

/// 当前帧可见表面的材质、两种法线和相机深度。
struct GBuffer {
    // location 0 基础色和金属度，1 两个八面体编码的世界法线，2 粗糙度和 AO，3 线性 HDR 自发光。
    static constexpr std::size_t motionIndex = 4; // RG 屏幕 UV 位移，BA 上一帧和本帧的视空间深度。
    static constexpr std::size_t colorCount = motionIndex + 1;
    using ColorFormats = std::array<VkFormat, colorCount>;

    GBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
            const ColorFormats& colorFormats, VkFormat depthFormat);

    std::array<dd_vulkan::Image, colorCount> colors;
    dd_vulkan::Image depth;

    [[nodiscard]] SurfaceBindings surface() const noexcept {
        return {depth.extent(), depth.view(), colors[1].view()};
    }
};

/// 在每帧槽的 GBuffer 中记录可见的不透明表面。
class GeometryPass {
public:
    GeometryPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount);

    // 调用方已等到帧槽空闲。返回的附件在本命令缓冲中进入可供片段着色器读取的布局。
    const GBuffer& record(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent,
                          const CameraBindings& camera, std::span<const glm::mat4> previousMVP);

    VkFormat depthFormat() const noexcept { return depthFormat_; }

private:
    VkDevice device_;
    VkPhysicalDevice physicalDevice_;
    const Scene& scene_;
    GBuffer::ColorFormats colorFormats_;
    VkFormat depthFormat_;
    std::vector<std::unique_ptr<GBuffer>> frames_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
};

} // namespace dd_renderer
