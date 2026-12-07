#include "shadow_pass.h"

#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"

#include <glm/common.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <stdexcept>

namespace dd_renderer {
namespace {

constexpr std::uint32_t cascadeCount = 4;
constexpr VkExtent2D shadowExtent{2048, 2048};
constexpr float shadowDistance = 24.0f;
constexpr float logarithmicSplitWeight = 0.7f;
constexpr float cascadeBlendFraction = 0.12f;
constexpr VkImageUsageFlags shadowUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkPushConstantRange transformRange{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(Matrix4)};
constexpr std::uint32_t vertexCode[] = {
#include "shadow.vert.inc"
};

VkFormat chooseShadowFormat(VkPhysicalDevice device) {
    for (VkFormat format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
        VkImageFormatProperties properties{};
        const auto result = vkGetPhysicalDeviceImageFormatProperties(device, format, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, shadowUsage, 0, &properties);
        if (result == VK_SUCCESS && properties.maxArrayLayers >= cascadeCount &&
            properties.maxExtent.width >= shadowExtent.width && properties.maxExtent.height >= shadowExtent.height) {
            return format;
        }
    }
    throw std::runtime_error("No sampleable depth format for the shadow map");
}

// 与 model.frag 中的 std140 ShadowCascades 对齐。
struct alignas(16) CascadeUniforms {
    std::array<Matrix4, cascadeCount> lightVP;
    std::array<float, cascadeCount> splitDepths;
    std::array<float, cascadeCount> blendStarts;
    std::array<float, cascadeCount> texelDepthScales;
};
static_assert(offsetof(CascadeUniforms, splitDepths) == 256);
static_assert(offsetof(CascadeUniforms, blendStarts) == 272);
static_assert(offsetof(CascadeUniforms, texelDepthScales) == 288);
static_assert(sizeof(CascadeUniforms) == 304);

struct LightBounds {
    glm::vec3 min;
    glm::vec3 max;
};
//模型空间->光源空间
LightBounds projectBounds(const SceneObject& object, const glm::mat4& worldToLight) {
    const glm::vec3 lo = glm::make_vec3(object.model->boundsMin().data());
    const glm::vec3 hi = glm::make_vec3(object.model->boundsMax().data());
    const glm::mat4 modelToLight = worldToLight * object.modelMatrix;
    const glm::vec3 translation{modelToLight[3]};
    LightBounds bounds{translation, translation};
    // 将模型包围盒投影到光空间，兼容旋转和非均匀缩放。
    for (glm::length_t axis = 0; axis < lo.length(); ++axis) {
        const glm::vec3 column{modelToLight[axis]};
        const glm::vec3 a = column * lo[axis];
        const glm::vec3 b = column * hi[axis];
        bounds.min += glm::min(a, b);
        bounds.max += glm::max(a, b);
    }
    return bounds;
}

Matrix4 lightViewProjection(glm::mat4 worldToLight, float centerX, float centerY, float radius,
                            float nearDepth, float depthRange) {
    worldToLight[3] = {-centerX, -centerY, -nearDepth, 1.0f};
    // 光空间 Z 沿光线增大，交换上下边界以匹配 Vulkan 的正高度视口。
    const glm::mat4 projection = glm::orthoLH_ZO(-radius, radius, radius, -radius, 0.0f, depthRange);
    return projection * worldToLight;
}

CascadeUniforms buildCascades(const Scene& scene, VkExtent2D extent) {
    const auto& camera = scene.activeCamera();
    const glm::vec3 lightForward = glm::make_vec3(scene.directionalLight().direction().data());
    const glm::vec3 referenceUp = std::abs(lightForward.z) < 0.99f
        ? glm::vec3{0, 0, 1} : glm::vec3{0, 1, 0};
    const glm::vec3 lightRight = glm::normalize(glm::cross(lightForward, referenceUp));
    const glm::vec3 lightUp = glm::cross(lightRight, lightForward);
    const glm::mat3 lightAxes{lightRight, lightUp, lightForward};
    const glm::mat4 worldToLight{glm::transpose(lightAxes)};

    const auto objects = scene.objects();
    std::vector<LightBounds> casterBounds;
    casterBounds.reserve(objects.size());
    for (const auto& object : objects) casterBounds.push_back(projectBounds(object, worldToLight));

    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    constexpr float cameraNear = ModelCamera::nearPlane;
    constexpr float cameraFar = std::min(ModelCamera::farPlane, shadowDistance);
    CascadeUniforms cascades{};
    float previousSplit = cameraNear;
    float sliceNear = cameraNear;
    for (std::uint32_t index = 0; index < cascadeCount; ++index) {
        const float fraction = static_cast<float>(index + 1) / static_cast<float>(cascadeCount);
        const float linear = std::lerp(cameraNear, cameraFar, fraction);
        const float logarithmic = cameraNear * std::pow(cameraFar / cameraNear, fraction);
        const float sliceFar = index + 1 == cascadeCount ? cameraFar : std::lerp(linear, logarithmic, logarithmicSplitWeight);
        cascades.splitDepths[index] = sliceFar;
        cascades.blendStarts[index] = std::lerp(sliceFar, previousSplit, cascadeBlendFraction);

        // 用包围球固定正交投影的宽度，避免相机旋转时阴影图缩放。
        const auto [center, receiverRadius] = camera.frustumSliceBounds(sliceNear, sliceFar, aspect);
        // 留出余量覆盖 texel 对齐和级联边缘的 PCF。
		//光源移动时整像素格子移动避免 阴影闪烁。
        const float radius = receiverRadius * static_cast<float>(shadowExtent.width) /
                             static_cast<float>(shadowExtent.width - 6);
        const float texelSize = 2.0f * radius / static_cast<float>(shadowExtent.width);
        const glm::vec3 centerInLight{worldToLight * glm::vec4(center, 1.0f)};
        const float centerX = std::round(centerInLight.x / texelSize) * texelSize;
        const float centerY = std::round(centerInLight.y / texelSize) * texelSize;
        const float centerZ = centerInLight.z;
        float nearDepth = centerZ - receiverRadius;
        const float farDepth = centerZ + receiverRadius + texelSize;
		// 与该级联 XY 重叠的遮挡物可能位于相机视锥之外。扩张正交投影的近平面，避免遮挡物被裁剪掉。
        for (const auto& bounds : casterBounds) {
            if (bounds.max[0] >= centerX - radius && bounds.min[0] <= centerX + radius &&
                bounds.max[1] >= centerY - radius && bounds.min[1] <= centerY + radius) {
                nearDepth = std::min(nearDepth, bounds.min[2]);
            }
        }
        nearDepth -= texelSize;
        const float depthRange = farDepth - nearDepth;
        cascades.lightVP[index] = lightViewProjection(worldToLight, centerX, centerY, radius, nearDepth, depthRange);
        cascades.texelDepthScales[index] = texelSize / depthRange;
        previousSplit = sliceFar;
        sliceNear = cascades.blendStarts[index];
    }
    return cascades;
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
        .image = image,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = cascadeCount},
    };
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace

ShadowPass::ShadowPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount)
    : device_(device), scene_(scene), depthFormat_(chooseShadowFormat(physicalDevice)),
      pipeline_(device, VK_FORMAT_UNDEFINED, vertexCode, {}, Model::modelVertexBindings,
                std::span{Model::modelVertexAttributes}.first<1>(), std::span{&transformRange, 1}, {}, depthFormat_),
      frames_(frameCount) {
    using dd_vulkan::checkVkResult;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2, .pBindings = bindings};
    checkVkResult(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout_), "vkCreateDescriptorSetLayout(shadow)");
    try {
        const auto count = static_cast<std::uint32_t>(frameCount);
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, count}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = count, .poolSizeCount = 2, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool(shadow)");
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = 1, .pSetLayouts = &layout_};
        const CascadeUniforms initial{};
        for (auto& frame : frames_) {
            frame.depth = std::make_unique<dd_vulkan::Image>(device, physicalDevice, shadowExtent, depthFormat_,
                shadowUsage, VK_IMAGE_ASPECT_DEPTH_BIT, cascadeCount);
            frame.cascadeUniforms = std::make_unique<dd_vulkan::UploadBuffer>(device, physicalDevice,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, std::as_bytes(std::span{&initial, 1}));
            checkVkResult(vkAllocateDescriptorSets(device, &alloc, &frame.set), "vkAllocateDescriptorSets(shadow)");
            const VkDescriptorImageInfo imageInfo{.imageView = frame.depth->view(),
                .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            const VkDescriptorBufferInfo bufferInfo{frame.cascadeUniforms->handle(), 0, sizeof(CascadeUniforms)};
            const VkWriteDescriptorSet writes[] = {
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = frame.set, .dstBinding = 0,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &imageInfo},
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = frame.set, .dstBinding = 1,
                 .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
            };
            vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
        }
    } catch (...) {
        releaseDescriptors();
        throw;
    }
}

ShadowPass::~ShadowPass() { releaseDescriptors(); }

void ShadowPass::releaseDescriptors() noexcept {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
}

ShadowMap ShadowPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent) const {
    const auto& frame = frames_[frameIndex];
    const auto& map = *frame.depth;
    const CascadeUniforms cascades = buildCascades(scene_, extent);
    frame.cascadeUniforms->write(std::as_bytes(std::span{&cascades, 1}));
    constexpr auto depthStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    // 帧槽已等完 fence，本次清空整张图。
    depthBarrier(commands, map.handle(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, depthStages,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    const VkRect2D area{{0, 0}, shadowExtent};
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.handle());
    const VkViewport viewport{0, 0, static_cast<float>(shadowExtent.width), static_cast<float>(shadowExtent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    for (std::uint32_t index = 0; index < cascadeCount; ++index) {
        const VkRenderingAttachmentInfo depth{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = map.layerView(index),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.depthStencil = {.depth = 1.0f}},
        };
        const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = area, .layerCount = 1, .pDepthAttachment = &depth};
        vkCmdBeginRendering(commands, &rendering);
        vkCmdPushConstants(commands, pipeline_.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                           0, sizeof(Matrix4), glm::value_ptr(cascades.lightVP[index]));
        for (const auto& object : scene_.objects()) {
            const VkBuffer vertices = object.model->vertexBuffer();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
            vkCmdBindIndexBuffer(commands, object.model->indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdPushConstants(commands, pipeline_.layout(), VK_SHADER_STAGE_VERTEX_BIT,
                               sizeof(Matrix4), sizeof(Matrix4), glm::value_ptr(object.modelMatrix));
            vkCmdDrawIndexed(commands, object.model->indexCount(), 1, 0, 0, 0);
        }
        vkCmdEndRendering(commands);
    }
    depthBarrier(commands, map.handle(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, depthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    return {layout_, frame.set};
}

} // namespace dd_renderer
