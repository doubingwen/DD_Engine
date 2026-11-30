#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

namespace dd_vulkan {

class GraphicsPipeline {
public:
    GraphicsPipeline(VkDevice device, VkFormat colorFormat,
                     std::span<const std::uint32_t> vertexCode,
                     std::span<const std::uint32_t> fragmentCode,
                     std::span<const VkVertexInputBindingDescription> bindings = {},
                     std::span<const VkVertexInputAttributeDescription> attributes = {},
                     std::span<const VkPushConstantRange> pushConstantRanges = {});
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
