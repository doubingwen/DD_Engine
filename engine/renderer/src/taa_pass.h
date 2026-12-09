#pragma once

#include "dd/vulkan/graphics_pipeline.h"
#include "dd/vulkan/image.h"

#include <glm/vec2.hpp>
#include <array>
#include <memory>

namespace dd_renderer {

struct GBuffer;

/// 管理线性光照图和两张交替读写的历史图，用运动向量在全屏 Pass 中累积颜色。
class TAAPass {
public:
    static constexpr VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    static glm::vec2 jitterNdc(unsigned sampleIndex, VkExtent2D extent) noexcept;

    TAAPass(VkDevice device, VkPhysicalDevice physicalDevice);
    ~TAAPass();
    TAAPass(const TAAPass&) = delete;
    TAAPass& operator=(const TAAPass&) = delete;

    VkImageView prepareLightingTarget(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent);
    void record(VkCommandBuffer commands, std::size_t frameIndex, const GBuffer& gbuffer, VkImageView target,
                VkFormat targetFormat, bool historyValid);

private:
    struct Frame {
        std::unique_ptr<dd_vulkan::Image> lighting;
        std::unique_ptr<dd_vulkan::Image> history;
        VkDescriptorSet set{};
    };

    VkDevice device_;
    VkPhysicalDevice physicalDevice_;
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
    std::array<Frame, 2> frames_;
    std::unique_ptr<dd_vulkan::GraphicsPipeline> pipeline_;
};

} // namespace dd_renderer
