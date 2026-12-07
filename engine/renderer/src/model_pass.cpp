#include "model_pass.h"
#include "shadow_pass.h"

#include "dd/renderer/scene.h"

#include <glm/gtc/type_ptr.hpp>

#include <array>
#include <cstddef>

namespace dd_renderer {
namespace {

constexpr VkFormat depthFormat = VK_FORMAT_D16_UNORM;

/// 对应 model.frag 的方向光推送常量，direction 表示光线在世界空间中的传播方向。
struct alignas(16) DirectionalLightConstants {
    std::array<float, 3> direction;
    float intensity;
    std::array<float, 3> color;
    float padding{};
};
static_assert(offsetof(DirectionalLightConstants, intensity) == 12);
static_assert(offsetof(DirectionalLightConstants, color) == 16);
static_assert(sizeof(DirectionalLightConstants) == 32 && sizeof(Matrix4) == 64);

constexpr VkPushConstantRange modelRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Matrix4)};
constexpr VkPushConstantRange lightRange{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(Matrix4), sizeof(DirectionalLightConstants)};
constexpr VkPushConstantRange pushRanges[] = {modelRange, lightRange};

constexpr std::uint32_t vertexCode[] = {
#include "model.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "model.frag.inc"
};
} // namespace

ModelPass::ModelPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::uint32_t frameCount)
    : device_(device), physicalDevice_(physicalDevice), scene_(scene),
      cameraResources_(device, physicalDevice, frameCount), depthImages_(frameCount) {
}

void ModelPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView colorView,
                       VkExtent2D extent, VkFormat colorFormat, const ShadowMap& shadow) {
    auto& depth = depthImages_[frameIndex];
    if (!depth || depth->extent().width != extent.width || depth->extent().height != extent.height) {
        depth = std::make_unique<dd_vulkan::Image>(device_, physicalDevice_, extent, depthFormat,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    const auto objects = scene_.objects();
    if (!objects.empty() && (!pipeline_ || pipeline_->colorFormat() != colorFormat)) {
        // 所有 ModelTexture 的 set 0 布局相同，场景中的模型共用这条管线。
        const VkDescriptorSetLayout setLayouts[] = {objects.front().model->texture().layout(), cameraResources_.layout(), shadow.layout};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            device_, colorFormat, vertexCode, fragmentCode,
            Model::modelVertexBindings, Model::modelVertexAttributes, pushRanges, setLayouts, depthFormat);
    }

    // 当前帧槽的 fence 已完成，可安全更新 V 和 P。投影使用实际交换链尺寸。
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const VkDescriptorSet cameraSet = cameraResources_.update(frameIndex, scene_.activeCamera(), aspect);

    const VkRenderingAttachmentInfo colorAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = colorView,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {.float32 = {0.018f, 0.08f, 0.28f, 1.0f}}},
    };
    // 这个帧槽上一次提交已完成；另一帧使用自己的深度图。
    const VkImageMemoryBarrier2 depthBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = depth->handle(), .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo depthDependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &depthBarrier};
    vkCmdPipelineBarrier2(commands, &depthDependency);
    const VkRenderingAttachmentInfo depthAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = depth->view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorAttachment,
        .pDepthAttachment = &depthAttachment,
    };
    vkCmdBeginRendering(commands, &rendering);

    const VkViewport viewport{
        .width = static_cast<float>(extent.width),
        .height = static_cast<float>(extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor{.offset = {0, 0}, .extent = extent};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    drawObjects(commands, cameraSet, shadow.set);

    vkCmdEndRendering(commands);
}

void ModelPass::drawObjects(VkCommandBuffer commands, VkDescriptorSet cameraSet, VkDescriptorSet shadowSet) const {
    const auto objects = scene_.objects();
    if (objects.empty()) return;

    const VkPipelineLayout layout = pipeline_->layout();
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
    // 本帧所有物体共享 set 1（相机）和 set 2（级联深度图与 CSM 参数）。
    const VkDescriptorSet frameSets[] = {cameraSet, shadowSet};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 2, frameSets, 0, nullptr);

    // 场景中所有物体共用这盏灯，每次录制只推送一次。
    const auto& light = scene_.directionalLight();
    const DirectionalLightConstants lightData{light.direction(), light.intensity(), light.color()};
    vkCmdPushConstants(commands, layout, lightRange.stageFlags, lightRange.offset, lightRange.size, &lightData);

    const Model* boundModel = nullptr;
    VkDescriptorSet boundMaterial = VK_NULL_HANDLE;
    for (const auto& object : objects) {
        const Model& model = *object.model;
        if (boundModel != &model) {
            // 同一模型的部件和实例共用几何缓冲。
            const VkBuffer vertices = model.vertexBuffer();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
            vkCmdBindIndexBuffer(commands, model.indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            boundModel = &model;
        }
        vkCmdPushConstants(commands, layout, modelRange.stageFlags, modelRange.offset,
                           modelRange.size, glm::value_ptr(object.modelMatrix));
        for (const auto& part : model.primitives()) {
            const VkDescriptorSet materialSet = model.texture(part.materialIndex).set();
            if (materialSet != boundMaterial) {
                vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &materialSet, 0, nullptr);
                boundMaterial = materialSet;
            }
            vkCmdDrawIndexed(commands, part.indexCount, 1, part.firstIndex, 0, 0);
        }
    }
}

} // namespace dd_renderer
