#include "surfel_visualization_pass.h"

#include "camera/camera_gpu_resources.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "dd/vulkan/check_result.h"
#include "passes/geometry_pass.h"
#include "surfel_compute_bindings.h"

#include <iterator>

namespace dd_renderer {
namespace {

constexpr std::uint32_t vertexCode[] = {
#include "surfel_visualize.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "surfel_visualize.frag.inc"
};

} // namespace

SurfelVisualizationPass::SurfelVisualizationPass(VkDevice device, std::uint32_t frameCount)
    : device_(device), sets_(frameCount) {
    using dd_vulkan::checkVkResult;
    // set 0 的前两个绑定供顶点着色器读取，片段着色器只需要相机深度。set 1 沿用相机 UBO。
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = std::size(bindings), .pBindings = bindings};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &setLayout_),
                  "vkCreateDescriptorSetLayout(surfel visualization)");
    try {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * frameCount},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, frameCount},
        };
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = std::size(sizes), .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_),
                      "vkCreateDescriptorPool(surfel visualization)");
        const std::vector<VkDescriptorSetLayout> layouts(frameCount, setLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = frameCount, .pSetLayouts = layouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, sets_.data()), "vkAllocateDescriptorSets(surfel visualization)");
    } catch (...) {
        releaseDescriptors();
        throw;
    }
}

SurfelVisualizationPass::~SurfelVisualizationPass() { releaseDescriptors(); }

void SurfelVisualizationPass::releaseDescriptors() noexcept {
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

void SurfelVisualizationPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target,
    VkFormat colorFormat, const GBuffer& gbuffer, const CameraBindings& camera, const SurfelPool& pool) {
    if (!pipeline_ || pipeline_->colorFormat() != colorFormat) {
        const VkDescriptorSetLayout layouts[] = {setLayout_, camera.layout};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            device_, colorFormat, vertexCode, fragmentCode, std::span<const VkVertexInputBindingDescription>{},
            std::span<const VkVertexInputAttributeDescription>{}, std::span<const VkPushConstantRange>{}, layouts);
    }

    // 深度图按帧槽分配，窗口变化后也要指向本帧新建的深度图。
    const VkDescriptorSet set = sets_.at(frameIndex);
    const VkDescriptorBufferInfo geometry{pool.surfels.handle(), 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo recycle{pool.recycleInfo.handle(), 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo depth{.imageView = gbuffer.depth.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &geometry},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &recycle},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &depth},
    };
    vkUpdateDescriptorSets(device_, std::size(writes), writes, 0, nullptr);

    // 本帧 Update 和 Generate 写入的半径、寿命和新圆盘都要对顶点着色器可见。
    surfelBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);

    const VkExtent2D extent = gbuffer.depth.extent();
    const VkRect2D area{{0, 0}, extent};
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {.float32 = {0.0f, 0.0f, 0.0f, 1.0f}}}};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area,
        .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &color};
    vkCmdBeginRendering(commands, &rendering);
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(commands, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
    const VkDescriptorSet sets[] = {set, camera.set};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->layout(), 0, 2, sets, 0, nullptr);
    // 每个槽位用六个顶点组成一个方形，空槽由顶点着色器跳过，不需要 CPU 读回数量。
    vkCmdDraw(commands, 6, SurfelPool::capacity, 0, 0);
    vkCmdEndRendering(commands);

    // 两帧共用同一个池。即使下一帧关闭可视化，也要等本次读取结束才能覆盖槽位。
    surfelBarrier(commands, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}

} // namespace dd_renderer
