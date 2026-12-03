#include "shadow_pass.h"

#include "dd/renderer/scene.h"

#include <cmath>
#include <span>
#include <stdexcept>

namespace dd_renderer {
namespace {

constexpr VkExtent2D shadowExtent{1024, 1024};
constexpr VkPushConstantRange transformRange{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(Matrix4)};
constexpr std::uint32_t vertexCode[] = {
#include "shadow.vert.inc"
};

VkFormat chooseShadowFormat(VkPhysicalDevice device) {
    constexpr auto required = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    for (VkFormat format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(device, format, &properties);
        if ((properties.optimalTilingFeatures & required) == required) return format;
    }
    throw std::runtime_error("No sampleable depth format for the shadow map");
}

using Vec3 = std::array<float, 3>;

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Matrix4 lightViewProjection(const Vec3& forward) {
    // 场景以原点为中心。光沿 forward 照射，光源空间深度从近到远映射到 Vulkan 的 [0, 1]。
    constexpr float halfExtent = 3.0f;
    const Vec3 upReference = std::abs(forward[2]) < 0.99f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    Vec3 right = cross(forward, upReference);
    const float length = std::hypot(right[0], right[1], right[2]);
    for (float& component : right) component /= length;
    const Vec3 up = cross(right, forward);
    Matrix4 vp{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        vp[4 * axis]     = right[axis] / halfExtent;
        vp[4 * axis + 1] = -up[axis] / halfExtent;
        vp[4 * axis + 2] = forward[axis] / (2 * halfExtent);
    }
    vp[14] = 0.5f;
    vp[15] = 1.0f;
    return vp;
}

void depthBarrier(VkCommandBuffer commands, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                  VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage, .srcAccessMask = srcAccess,
        .dstStageMask = dstStage, .dstAccessMask = dstAccess,
        .oldLayout = oldLayout, .newLayout = newLayout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace

ShadowPass::ShadowPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount)
    : scene_(scene), depthFormat_(chooseShadowFormat(physicalDevice)),
      pipeline_(device, VK_FORMAT_UNDEFINED, vertexCode, {}, Model::modelVertexBindings,
                std::span{Model::modelVertexAttributes}.first<1>(), std::span{&transformRange, 1}, {}, depthFormat_) {
    for (std::size_t i = 0; i < frameCount; ++i) {
        maps_.push_back(std::make_unique<dd_vulkan::Image>(device, physicalDevice, shadowExtent, depthFormat_,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT));
    }
}

ShadowMap ShadowPass::record(VkCommandBuffer commands, std::size_t frameIndex) const {
    const auto& map = *maps_[frameIndex];
    const Matrix4 vp = lightViewProjection(scene_.directionalLight().direction());
    constexpr auto depthStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    // 帧槽已等完 fence，本次清空整张图。
    depthBarrier(commands, map.handle(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, depthStages,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = map.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRect2D area{{0, 0}, shadowExtent};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = area, .layerCount = 1, .pDepthAttachment = &depth};
    vkCmdBeginRendering(commands, &rendering);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    const VkViewport viewport{0, 0, static_cast<float>(shadowExtent.width), static_cast<float>(shadowExtent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    vkCmdPushConstants(commands, pipeline_.layout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Matrix4), vp.data());
    for (const auto& object : scene_.objects()) {
        const VkBuffer vertices = object.model->vertexBuffer();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
        vkCmdBindIndexBuffer(commands, object.model->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(commands, pipeline_.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                           sizeof(Matrix4), sizeof(Matrix4), object.modelMatrix.data());
        vkCmdDrawIndexed(commands, object.model->indexCount(), 1, 0, 0, 0);
    }
    vkCmdEndRendering(commands);
    depthBarrier(commands, map.handle(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, depthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    return {map.view(), vp};
}

} // namespace dd_renderer
