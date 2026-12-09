#include "taa_pass.h"
#include "geometry_pass.h"
#include "dd/vulkan/check_result.h"

namespace dd_renderer {
namespace {

constexpr std::uint32_t vertexCode[] = {
#include "lighting.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "taa.frag.inc"
};

// 写之前丢弃旧内容，同时等待上一帧对 history 的采样。写完后交给片段着色器读取。
void transitionColor(VkCommandBuffer commands, VkImage image, bool forWriting) {
    constexpr auto output = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = forWriting ? fragment | output : output,
        .srcAccessMask = forWriting ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                                    : VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStageMask = forWriting ? output : fragment,
        .dstAccessMask = forWriting ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .oldLayout = forWriting ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .newLayout = forWriting ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo info{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &info);
}

} // namespace

glm::vec2 TAAPass::jitterNdc(unsigned sampleIndex, VkExtent2D extent) noexcept {
    // 8 个 Halton(2,3) 采样点，坐标从像素单位换成 NDC。
    constexpr glm::vec2 samples[] = {{0.5f, 1.f/3}, {0.25f, 2.f/3}, {0.75f, 1.f/9}, {0.125f, 4.f/9},
        {0.625f, 7.f/9}, {0.375f, 2.f/9}, {0.875f, 5.f/9}, {0.0625f, 8.f/9}};
    return (samples[sampleIndex % std::size(samples)] - 0.5f) * 2.0f / glm::vec2(extent.width, extent.height);
}

TAAPass::TAAPass(VkDevice device, VkPhysicalDevice physicalDevice) : device_(device), physicalDevice_(physicalDevice) {
    using dd_vulkan::checkVkResult;
	//3个binding 本帧光照图，本帧运动向量图，上阵历史光照图
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    for (std::uint32_t i = 0; i < bindings.size(); ++i) {
        bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                       .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    }
    const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<std::uint32_t>(bindings.size()), .pBindings = bindings.data()};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &info, nullptr, &layout_), "vkCreateDescriptorSetLayout(TAA)");
    try {
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 6};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 2, .poolSizeCount = 1, .pPoolSizes = &size};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool(TAA)");
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = 1, .pSetLayouts = &layout_};
        for (auto& frame : frames_)
            checkVkResult(vkAllocateDescriptorSets(device_, &alloc, &frame.set), "vkAllocateDescriptorSets(TAA)");
    } catch (...) {
        vkDestroyDescriptorPool(device_, pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
        throw;
    }
}

TAAPass::~TAAPass() {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
}
//先创建gbuffer，后面lightpass往这个gbuffer里面写
VkImageView TAAPass::prepareLightingTarget(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent) {
    auto& frame = frames_.at(frameIndex);
    if (!frame.lighting || frame.lighting->extent().width != extent.width || frame.lighting->extent().height != extent.height) {
        constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        auto lighting = std::make_unique<dd_vulkan::Image>(device_, physicalDevice_, extent, hdrFormat, usage, VK_IMAGE_ASPECT_COLOR_BIT);
        auto history = std::make_unique<dd_vulkan::Image>(device_, physicalDevice_, extent, hdrFormat, usage, VK_IMAGE_ASPECT_COLOR_BIT);
        frame.lighting = std::move(lighting);
        frame.history = std::move(history);
    }
    transitionColor(commands, frame.lighting->handle(), true);
    return frame.lighting->view();
}

void TAAPass::record(VkCommandBuffer commands, std::size_t frameIndex, const GBuffer& gbuffer, VkImageView target,
                     VkFormat targetFormat, bool historyValid) {
    auto& frame = frames_.at(frameIndex);
    const auto extent = frame.history->extent();
    if (!pipeline_ || pipeline_->colorFormat() != targetFormat) {
        const VkFormat formats[] = {targetFormat, hdrFormat};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(device_, formats, vertexCode, fragmentCode,
            std::span<const VkVertexInputBindingDescription>{}, std::span<const VkVertexInputAttributeDescription>{},
            std::span<const VkPushConstantRange>{}, std::span{&layout_, 1}, VK_FORMAT_UNDEFINED);
    }
    transitionColor(commands, frame.lighting->handle(), false);
    transitionColor(commands, frame.history->handle(), true);
    // 首帧没有历史，用已转为可读的光照图满足描述集布局。运动图的 previousDepth 为 0。
    //着色器要读得3张图得imageview写好，有上一帧用上一帧没有用当前帧
    const VkImageView views[] = {frame.lighting->view(), gbuffer.colors[GBuffer::motionIndex].view(),
        historyValid ? frames_[1 - frameIndex].history->view() : frame.lighting->view()};
    for (std::uint32_t i = 0; i < std::size(views); ++i) {
        const VkDescriptorImageInfo image{.imageView = views[i], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = frame.set,
            .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &image};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    VkRenderingAttachmentInfo display{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = target,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    VkRenderingAttachmentInfo attachments[] = {display, display};
    attachments[1].imageView = frame.history->view();
    const VkRect2D area{{0, 0}, extent};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area, .layerCount = 1,
        .colorAttachmentCount = 2, .pColorAttachments = attachments};
    vkCmdBeginRendering(commands, &rendering);
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(commands, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->layout(), 0, 1, &frame.set, 0, nullptr);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    transitionColor(commands, frame.history->handle(), false);
}

} // namespace dd_renderer
