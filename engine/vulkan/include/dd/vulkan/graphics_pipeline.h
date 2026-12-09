#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

namespace dd_vulkan {

/// 用着色器和顶点输入等状态创建图形管线，并管理描述符集与推送常量使用的管线布局。
class GraphicsPipeline {
public:
    enum class SurfaceMode { Opaque, AlphaBlend };
    // 仅写深度时，colorFormat 取 VK_FORMAT_UNDEFINED，fragmentCode 传空。
    GraphicsPipeline(VkDevice device, VkFormat colorFormat,
                     std::span<const std::uint32_t> vertexCode,
                     std::span<const std::uint32_t> fragmentCode,
                     std::span<const VkVertexInputBindingDescription> bindings = {},
                     std::span<const VkVertexInputAttributeDescription> attributes = {},
                     std::span<const VkPushConstantRange> pushConstantRanges = {},
                     std::span<const VkDescriptorSetLayout> setLayouts = {},
                     VkFormat depthFormat = VK_FORMAT_UNDEFINED, SurfaceMode mode = SurfaceMode::Opaque);
    GraphicsPipeline(VkDevice device, std::span<const VkFormat> colorFormats,
                     std::span<const std::uint32_t> vertexCode,
                     std::span<const std::uint32_t> fragmentCode,
                     std::span<const VkVertexInputBindingDescription> bindings,
                     std::span<const VkVertexInputAttributeDescription> attributes,
                     std::span<const VkPushConstantRange> pushConstantRanges,
                     std::span<const VkDescriptorSetLayout> setLayouts, VkFormat depthFormat, SurfaceMode mode = SurfaceMode::Opaque);
    ~GraphicsPipeline();

    GraphicsPipeline(const GraphicsPipeline&) = delete;
    GraphicsPipeline& operator=(const GraphicsPipeline&) = delete;

    [[nodiscard]] VkPipeline handle() const noexcept;
    [[nodiscard]] VkPipelineLayout layout() const noexcept;
    [[nodiscard]] VkFormat colorFormat() const noexcept;

private:
    VkDevice device_;
    VkFormat colorFormat_;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace dd_vulkan
