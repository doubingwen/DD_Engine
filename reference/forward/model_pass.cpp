#include "model_pass.h"
#include "../../engine/renderer/src/camera/camera_gpu_resources.h"
#include "../../engine/renderer/src/passes/draw_scene_models.h"
#include "../../engine/renderer/src/passes/shadow_pass.h"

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
    float ambientIntensity;
};
static_assert(offsetof(DirectionalLightConstants, intensity) == 12);
static_assert(offsetof(DirectionalLightConstants, color) == 16);
static_assert(offsetof(DirectionalLightConstants, ambientIntensity) == 28);
static_assert(sizeof(DirectionalLightConstants) == 32 && sizeof(Matrix4) == 64);

constexpr VkPushConstantRange lightRange{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(Matrix4), sizeof(DirectionalLightConstants)};
constexpr VkPushConstantRange pushRanges[] = {modelRange, lightRange};

constexpr std::uint32_t vertexCode[] = {
#include "model.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "model.frag.inc"
};
} // namespace

ModelPass::ModelPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount)
    : device_(device), physicalDevice_(physicalDevice), scene_(scene), depthImages_(frameCount) {
}

void ModelPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView colorView,
                       VkExtent2D extent, VkFormat colorFormat, const CameraBindings& camera, const ShadowMap& shadow) {
    auto& depth = depthImages_[frameIndex];
    if (!depth || depth->extent().width != extent.width || depth->extent().height != extent.height) {
        depth = std::make_unique<dd_vulkan::Image>(device_, physicalDevice_, extent, depthFormat,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    const auto objects = scene_.objects();
    if (!objects.empty() && (!pipeline_ || pipeline_->colorFormat() != colorFormat)) {
        // 所有 ModelTexture 的 set 0 布局相同，场景中的模型共用这条管线。
        const VkDescriptorSetLayout setLayouts[] = {objects.front().model->texture().layout(), camera.layout, shadow.layout};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            device_, colorFormat, vertexCode, fragmentCode,
            Model::modelVertexBindings, Model::modelVertexAttributes, pushRanges, setLayouts, depthFormat);
    }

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
    drawObjects(commands, camera.set, shadow.set);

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
    const DirectionalLightConstants lightData{light.direction(), light.intensity(), light.color(), scene_.ambientIntensity()};
    vkCmdPushConstants(commands, layout, lightRange.stageFlags, lightRange.offset, lightRange.size, &lightData);

    drawSceneModels(commands, layout, objects);
}

} // namespace dd_renderer
