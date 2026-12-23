#include "transparent_pass.h"

#include "camera/camera_gpu_resources.h"
#include "directional_light_constants.h"
#include "light_gpu_resources.h"
#include "shadow_pass.h"

#include <algorithm>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

namespace dd_renderer {
namespace {

constexpr std::uint32_t vertexCode[] = {
#include "transparent.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "transparent.frag.inc"
};
constexpr std::uint32_t shadowFragmentCode[] = {
#include "transparent.frag.shadows.inc"
};
constexpr VkPushConstantRange ranges[] = {{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Matrix4)}, lightRange};

struct TransparentDraw {
    const SceneObject* object;
    const ModelPrimitive* part;
    float viewDepth;
};

} // namespace

void TransparentPass::record(VkCommandBuffer commands, VkImageView target, VkFormat colorFormat, VkImageView depth,
                             VkExtent2D extent, const Scene& scene, const Matrix4& view,
                             const CameraBindings& camera, const ShadowMap& shadow, const LightBindings& lights) {
    std::vector<TransparentDraw> draws;
    for (const auto& object : scene.objects()) {
        const Matrix4 modelView = view * object.modelMatrix;
        for (const auto& part : object.model->primitives()) {
            if (object.model->material(part.materialIndex).alphaMode == AlphaMode::Blend) {
                const glm::vec4 center = modelView * glm::vec4(part.center, 1.0f);
                draws.push_back({&object, &part, -center.z});
            }
        }
    }
    if (draws.empty()) return;
    std::stable_sort(draws.begin(), draws.end(), [](const TransparentDraw& a, const TransparentDraw& b) {
        return a.viewDepth > b.viewDepth;
    });

    auto& pipeline = pipelines_[{colorFormat, lights.localShadows}];
    if (!pipeline) {
        const VkDescriptorSetLayout layouts[] = {
            draws.front().object->model->texture().layout(), camera.layout, shadow.layout, lights.layout};
        using ShaderCode = std::span<const std::uint32_t>;
        const ShaderCode fragment = lights.localShadows ? ShaderCode{shadowFragmentCode} : ShaderCode{fragmentCode};
        pipeline = std::make_unique<dd_vulkan::GraphicsPipeline>(device_, colorFormat, vertexCode, fragment,
            Model::modelVertexBindings, Model::modelVertexAttributes, ranges, layouts, depthFormat_,
            dd_vulkan::GraphicsPipeline::SurfaceMode::AlphaBlend);
    }

    // LOAD 和颜色混合都要读 LightingPass 已经写好的目标颜色。
    const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);

    const VkRenderingAttachmentInfo colorAttachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    const VkRenderingAttachmentInfo depthAttachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = depth, .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_NONE};
    const VkRect2D area{{0, 0}, extent};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area, .layerCount = 1,
        .colorAttachmentCount = 1, .pColorAttachments = &colorAttachment, .pDepthAttachment = &depthAttachment};
    vkCmdBeginRendering(commands, &rendering);
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle());
    const VkPipelineLayout layout = pipeline->layout();
    const VkDescriptorSet sceneSets[] = {camera.set, shadow.set, lights.set};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 3, sceneSets, 0, nullptr);
    pushDirectionalLight(commands, layout, scene);
    for (const auto& draw : draws) {
        const Model& model = *draw.object->model;
        const Matrix4& transform = draw.object->modelMatrix;
        const auto materialIndex = draw.part->materialIndex;
        const VkDeviceSize offset = 0;
        const VkBuffer vertices = model.vertexBuffer();
        vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
        vkCmdBindIndexBuffer(commands, model.indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        const bool mirrored = glm::determinant(glm::mat3(transform)) < 0.0f;
        vkCmdSetFrontFace(commands, mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vkCmdSetCullMode(commands, model.material(materialIndex).doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);
        const VkDescriptorSet materialSet = model.texture(materialIndex).set();
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &materialSet, 0, nullptr);
        vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Matrix4), glm::value_ptr(transform));
        vkCmdDrawIndexed(commands, draw.part->indexCount, 1, draw.part->firstIndex, 0, 0);
    }
    vkCmdEndRendering(commands);
}

} // namespace dd_renderer
