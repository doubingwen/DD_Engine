#include "lighting_pass.h"
#include "directional_light_constants.h"
#include "camera/camera_gpu_resources.h"
#include "light_gpu_resources.h"
#include "geometry_pass.h"
#include "shadow_pass.h"
#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"

#include <array>
#include <cstddef>

namespace dd_renderer {
namespace {

constexpr std::uint32_t materialAttachmentCount = 4;
constexpr std::uint32_t depthBinding = materialAttachmentCount;
constexpr std::uint32_t indirectBinding = depthBinding + 1;
constexpr std::uint32_t bindingCount = indirectBinding + 1;

constexpr std::uint32_t vertexCode[] = {
#include "lighting.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "lighting.frag.inc"
};
constexpr std::uint32_t bounceFragmentCode[] = {
#include "lighting.frag.bounce.inc"
};
constexpr std::uint32_t shadowFragmentCode[] = {
#include "lighting.frag.shadows.inc"
};
constexpr std::uint32_t shadowBounceFragmentCode[] = {
#include "lighting.frag.shadows_bounce.inc"
};

// set 0 的 binding 0～3 为材质，4 为相机深度，5 为 Generate 写入的半分辨率间接光。
void writeGBufferSet(VkDevice device, VkDescriptorSet set, const GBuffer& gbuffer, VkImageView indirectDiffuse) {
    std::array<VkDescriptorImageInfo, bindingCount> images{};
    for (std::size_t i = 0; i < materialAttachmentCount; ++i) {
        images[i] = {.imageView = gbuffer.colors[i].view(), .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }
    images[depthBinding] = {.imageView = gbuffer.depth.view(), .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    images[indirectBinding] = {.imageView = indirectDiffuse, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    // 纯直接光的着色器没有 binding 5，无需绑定占位图。
    const std::uint32_t writeCount = indirectDiffuse ? bindingCount : indirectBinding;
    std::array<VkWriteDescriptorSet, bindingCount> writes{};
    for (std::uint32_t i = 0; i < writeCount; ++i) {
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i,
                     .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &images[i]};
    }
    vkUpdateDescriptorSets(device, writeCount, writes.data(), 0, nullptr);
}
} // namespace

LightingPass::LightingPass(VkDevice device, std::uint32_t frameCount) : device_(device), sets_(frameCount) {
    using dd_vulkan::checkVkResult;
    std::array<VkDescriptorSetLayoutBinding, bindingCount> bindings{};
    for (std::uint32_t i = 0; i < bindingCount; ++i) {
        bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                       .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    }
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = bindingCount, .pBindings = bindings.data()};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &gbufferLayout_),
                  "vkCreateDescriptorSetLayout(lighting)");
    try {
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, frameCount * bindingCount};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = 1, .pPoolSizes = &size};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool(lighting)");
        const std::vector<VkDescriptorSetLayout> layouts(frameCount, gbufferLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = frameCount, .pSetLayouts = layouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, sets_.data()), "vkAllocateDescriptorSets(lighting)");
    } catch (...) {
        releaseDescriptors();
        throw;
    }
}

LightingPass::~LightingPass() {
    releaseDescriptors();
}

void LightingPass::releaseDescriptors() noexcept {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, gbufferLayout_, nullptr);
}

void LightingPass::record(VkCommandBuffer commands, std::size_t frameIndex, VkImageView target, VkExtent2D extent,
                          VkFormat colorFormat, const GBuffer& gbuffer, const CameraBindings& camera,
                          const ShadowMap& shadow, const Scene& scene, const LightBindings& lights,
                          VkImageView indirectDiffuse) {
    auto& pipeline = pipelines_[{colorFormat, indirectDiffuse != VK_NULL_HANDLE, lights.localShadows}];
    if (!pipeline) {
        const VkDescriptorSetLayout layouts[] = {gbufferLayout_, camera.layout, shadow.layout, lights.layout};
        using ShaderCode = std::span<const std::uint32_t>;
        ShaderCode fragment = indirectDiffuse ? ShaderCode{bounceFragmentCode} : ShaderCode{fragmentCode};
        if (lights.localShadows)
            fragment = indirectDiffuse ? ShaderCode{shadowBounceFragmentCode} : ShaderCode{shadowFragmentCode};
        pipeline = std::make_unique<dd_vulkan::GraphicsPipeline>(
            device_, colorFormat, vertexCode, fragment, std::span<const VkVertexInputBindingDescription>{},
            std::span<const VkVertexInputAttributeDescription>{}, std::span{&lightRange, 1}, layouts);
    }

    // 当前帧槽已由 fence 等待完成，窗口缩放后也会绑定本帧的新附件。
    const VkDescriptorSet gbufferSet = sets_.at(frameIndex);
    writeGBufferSet(device_, gbufferSet, gbuffer, indirectDiffuse);
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    const VkRect2D area{{0, 0}, extent};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = area,
        .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &color};
    vkCmdBeginRendering(commands, &rendering);
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &area);
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(commands, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle());
    const VkDescriptorSet sets[] = {gbufferSet, camera.set, shadow.set, lights.set};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->layout(), 0, 4, sets, 0, nullptr);
    pushDirectionalLight(commands, pipeline->layout(), scene, lights.environmentIntensity);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
}

} // namespace dd_renderer
