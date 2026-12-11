#include "geometry_pass.h"
#include "camera/camera_gpu_resources.h"
#include "draw_scene_models.h"

#include <stdexcept>

namespace dd_renderer {
namespace {

constexpr VkImageUsageFlags colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

constexpr std::uint32_t vertexCode[] = {
#include "geometry.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "geometry.frag.inc"
};

VkFormat chooseDepthFormat(VkPhysicalDevice physicalDevice) {
    for (const VkFormat format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
        VkImageFormatProperties properties{};
        if (vkGetPhysicalDeviceImageFormatProperties(physicalDevice, format, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, depthUsage, 0, &properties) == VK_SUCCESS) {
            return format;
        }
    }
    throw std::runtime_error("No sampleable depth attachment format for the G-buffer");
}

VkFormat chooseEmissionFormat(VkPhysicalDevice physicalDevice) {
    // 自发光只有非负 RGB。优先使用每像素 4 字节的 HDR 格式。
    VkImageFormatProperties properties{};
    if (vkGetPhysicalDeviceImageFormatProperties(physicalDevice, VK_FORMAT_B10G11R11_UFLOAT_PACK32,
        VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, colorUsage, 0, &properties) == VK_SUCCESS)
        return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    return VK_FORMAT_R16G16B16A16_SFLOAT;
}

struct ImageAccess {
    VkImageLayout layout;
    VkPipelineStageFlags2 stage;
    VkAccessFlags2 access;
};

constexpr ImageAccess discard{VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
constexpr ImageAccess colorWrite{VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
constexpr ImageAccess depthWrite{VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
constexpr ImageAccess colorRead{VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr ImageAccess depthRead{VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT};

VkImageMemoryBarrier2 imageBarrier(VkImage image, VkImageAspectFlags aspect, ImageAccess src, ImageAccess dst) {
    return {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = src.stage, .srcAccessMask = src.access,
        .dstStageMask = dst.stage, .dstAccessMask = dst.access,
        .oldLayout = src.layout, .newLayout = dst.layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {.aspectMask = aspect, .levelCount = 1, .layerCount = 1},
    };
}

void transitionGBuffer(VkCommandBuffer commands, const GBuffer& buffer, ImageAccess colorSrc,
                       ImageAccess colorDst, ImageAccess depthSrc, ImageAccess depthDst) {
    std::array<VkImageMemoryBarrier2, GBuffer::colorCount + 1> barriers;
    for (std::size_t i = 0; i < buffer.colors.size(); ++i) {
        barriers[i] = imageBarrier(buffer.colors[i].handle(), VK_IMAGE_ASPECT_COLOR_BIT, colorSrc, colorDst);
    }
    barriers.back() = imageBarrier(buffer.depth.handle(), VK_IMAGE_ASPECT_DEPTH_BIT, depthSrc, depthDst);
    const VkDependencyInfo dependency{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = static_cast<std::uint32_t>(barriers.size()),
        .pImageMemoryBarriers = barriers.data(),
    };
    vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace
GBuffer::GBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkExtent2D extent,
                 const ColorFormats& colorFormats, VkFormat depthFormat)
    : colors{
          dd_vulkan::Image{device, physicalDevice, extent, colorFormats[0], colorUsage, VK_IMAGE_ASPECT_COLOR_BIT},
          dd_vulkan::Image{device, physicalDevice, extent, colorFormats[1], colorUsage, VK_IMAGE_ASPECT_COLOR_BIT},
          dd_vulkan::Image{device, physicalDevice, extent, colorFormats[2], colorUsage, VK_IMAGE_ASPECT_COLOR_BIT},
          dd_vulkan::Image{device, physicalDevice, extent, colorFormats[3], colorUsage, VK_IMAGE_ASPECT_COLOR_BIT},
          dd_vulkan::Image{device, physicalDevice, extent, colorFormats[motionIndex], colorUsage, VK_IMAGE_ASPECT_COLOR_BIT},
      },
      depth(device, physicalDevice, extent, depthFormat, depthUsage, VK_IMAGE_ASPECT_DEPTH_BIT) {
}

GeometryPass::GeometryPass(VkDevice device, VkPhysicalDevice physicalDevice, const Scene& scene, std::size_t frameCount)
    : device_(device), physicalDevice_(physicalDevice), scene_(scene),
      colorFormats_{VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8_UNORM,
                    chooseEmissionFormat(physicalDevice), VK_FORMAT_R16G16B16A16_SFLOAT},
      depthFormat_(chooseDepthFormat(physicalDevice)), frames_(frameCount) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
    if (properties.limits.maxColorAttachments < GBuffer::colorCount ||
        properties.limits.maxFragmentOutputAttachments < GBuffer::colorCount)
        throw std::runtime_error("The geometry pass requires five color attachments including motion vectors");
}

const GBuffer& GeometryPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkExtent2D extent,
                                   const CameraBindings& camera, std::span<const Matrix4> previousMVP) {
    auto& frame = frames_.at(frameIndex);
    if (!frame || frame->depth.extent().width != extent.width || frame->depth.extent().height != extent.height) {
        frame = std::make_unique<GBuffer>(device_, physicalDevice_, extent, colorFormats_, depthFormat_);
    }

    const auto objects = scene_.objects();
    if (!objects.empty() && !pipeline_) {
        const VkDescriptorSetLayout layouts[] = {objects.front().model->texture().layout(), camera.layout};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            device_, colorFormats_, vertexCode, fragmentCode,
            Model::modelVertexBindings, Model::modelVertexAttributes, std::span{&geometryTransformRange, 1}, layouts, depthFormat_);
    }

    transitionGBuffer(commands, *frame, discard, colorWrite, discard, depthWrite);
    std::array<VkRenderingAttachmentInfo, GBuffer::colorCount> colors;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        colors[i] = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = frame->colors[i].view(),
            .imageLayout = colorWrite.layout,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {},
        };
    }
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = frame->depth.view(),
        .imageLayout = depthWrite.layout,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRect2D area{{0, 0}, extent};
    const VkRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area, .layerCount = 1,
        .colorAttachmentCount = static_cast<std::uint32_t>(colors.size()),
        .pColorAttachments = colors.data(), .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(commands, &rendering);
    if (!objects.empty()) {
        const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &area);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
        const auto layout = pipeline_->layout();
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &camera.set, 0, nullptr);
        drawSceneModels(commands, layout, objects, 0, previousMVP);
    }
    vkCmdEndRendering(commands);
    transitionGBuffer(commands, *frame, colorWrite, colorRead, depthWrite, depthRead);
    return *frame;
}

} // namespace dd_renderer
