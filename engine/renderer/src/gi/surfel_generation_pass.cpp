#include "surfel_generation_pass.h"

#include "dd/renderer/gi/surfel_pool.h"
#include "dd/vulkan/check_result.h"
#include "dd/renderer/frame_bindings.h"
#include "surfel_compute_bindings.h"
#include "surfel_grid_build_pass.h"
#include "surfel_grid_config.h"

#include <array>
#include <stdexcept>

namespace dd_renderer {
namespace {

// set 0 包括圆盘池、GBuffer、网格和半分辨率输出。
constexpr std::uint32_t bufferBindings[] = {0, 1, 2, 3, 4, 7, 8};
constexpr std::uint32_t bufferCount = std::size(bufferBindings);
constexpr std::uint32_t depthBinding = 5;
constexpr std::uint32_t normalBinding = 6;
constexpr std::uint32_t resultBinding = 9;
constexpr std::uint32_t surfelDepthBinding = 10;
constexpr std::uint32_t bindingCount = surfelDepthBinding + 1;
struct GenerationConstants {
    std::uint32_t generationFrame;
    std::uint32_t gatherLighting;
    std::uint32_t inheritLighting;
};
constexpr std::uint32_t computeCode[] = {
#include "surfel_generate.comp.inc"
};
constexpr std::uint32_t bounceCode[] = {
#include "surfel_generate.comp.bounce.inc"
};
constexpr std::uint32_t sleepingCode[] = {
#include "surfel_generate_sleeping.comp.inc"
};

} // namespace

SurfelGenerationPass::SurfelGenerationPass(VkDevice device, VkPhysicalDevice physicalDevice,
                                           VkDescriptorSetLayout cameraLayout, std::uint32_t frameCount)
    : device_(device), physicalDevice_(physicalDevice),
      sleepingBindings_(device, physicalDevice, cameraLayout, frameCount, 6),
      sets_(frameCount), resultMaps_(frameCount) {
    using dd_vulkan::checkVkResult;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    if (properties.limits.maxPerStageDescriptorStorageBuffers < bufferCount ||
        properties.limits.maxDescriptorSetStorageBuffers < bufferCount)
        throw std::runtime_error("Surfel generation requires seven compute storage buffer bindings");
    if (properties.limits.maxComputeWorkGroupInvocations < surfelCoverageGroupSize * surfelCoverageGroupSize)
        throw std::runtime_error("Surfel coverage requires 16x16 compute workgroups");

    std::array<VkDescriptorSetLayoutBinding, bindingCount> bindings{};
    for (std::uint32_t i = 0; i < bindings.size(); ++i) {
        bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    }
    bindings[depthBinding].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[normalBinding].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    bindings[resultBinding].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[surfelDepthBinding].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = bindingCount, .pBindings = bindings.data()};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(surfel)");
    try {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, bufferCount * frameCount},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2 * frameCount},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, frameCount},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frameCount},
        };
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = std::size(sizes), .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(surfel)");
        const std::vector<VkDescriptorSetLayout> frameLayouts(frameCount, setLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = frameCount, .pSetLayouts = frameLayouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, sets_.data()), "vkAllocateDescriptorSets(surfel)");

        const VkDescriptorSetLayout layouts[] = {setLayout_, cameraLayout};
        const VkPushConstantRange frameRange{.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            .offset = 0, .size = sizeof(GenerationConstants)};
        const VkPipelineLayoutCreateInfo pipelineLayoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2, .pSetLayouts = layouts,
            .pushConstantRangeCount = 1, .pPushConstantRanges = &frameRange};
        checkVkResult(vkCreatePipelineLayout(device_, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "vkCreatePipelineLayout(surfel)");
        pipeline_ = createSurfelComputePipeline(device_, pipelineLayout_, computeCode);
    } catch (...) {
        release();
        throw;
    }
}

SurfelGenerationPass::~SurfelGenerationPass() { release(); }

void SurfelGenerationPass::release() noexcept {
    vkDestroyPipeline(device_, sleepingPipeline_, nullptr);
    vkDestroyPipeline(device_, bouncePipeline_, nullptr);
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

const dd_vulkan::Image& SurfelGenerationPass::record(VkCommandBuffer commands, std::size_t frameIndex,
    const SurfaceBindings& surface, VkDescriptorSet cameraSet, const SurfelPool& pool, const SurfelGrid& grid,
    SurfelOutput output, const VkDescriptorImageInfo& surfelDepth, bool sharingEnabled, VkBuffer sleepingRequests) {
    const bool bounce = output == SurfelOutput::DiffuseBounce;
    const bool gather = output != SurfelOutput::Coverage;
    if (bounce && !bouncePipeline_) bouncePipeline_ = createSurfelComputePipeline(device_, pipelineLayout_, bounceCode);
    // 帧槽已空闲。每个 2×2 像素块输出一个值，向上取整保留边缘像素。
    const VkExtent2D extent = surface.extent;
    const VkExtent2D size{(extent.width + 1) / 2, (extent.height + 1) / 2};
    const VkFormat format = bounce ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R32_SFLOAT;
    auto& frame = resultMaps_.at(frameIndex);
    auto& result = frame.image;
    if (!result || frame.format != format || result->extent().width != size.width || result->extent().height != size.height) {
        result = std::make_unique<dd_vulkan::Image>(device_, physicalDevice_, size, format,
            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT);
        frame.format = format;
    }

    // 本帧会写满整张图，上一帧槽的内容可以丢弃。
    const VkImageMemoryBarrier2 prepare{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = result->handle(), .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}};
    const VkDependencyInfo before{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &prepare};
    vkCmdPipelineBarrier2(commands, &before);

    const VkDescriptorBufferInfo buffers[bufferCount] = {
        {pool.aliveCount.handle(), 0, VK_WHOLE_SIZE}, {pool.surfels.handle(), 0, VK_WHOLE_SIZE},
        {pool.alive.handle(), 0, VK_WHOLE_SIZE}, {pool.dead.handle(), 0, VK_WHOLE_SIZE},
        {pool.recycleInfo.handle(), 0, VK_WHOLE_SIZE},
        {grid.cellInfo, 0, VK_WHOLE_SIZE}, {grid.cellToSurfel, 0, VK_WHOLE_SIZE},
    };
    const VkDescriptorSet set = sets_.at(frameIndex);
    std::array<VkWriteDescriptorSet, bindingCount> writes{};
    for (std::uint32_t i = 0; i < bufferCount; ++i) {
        const auto binding = bufferBindings[i];
        writes[binding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = binding,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    }
    const VkDescriptorImageInfo depth{.imageView = surface.depth,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo normals{.imageView = surface.normals,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo resultImage{.imageView = result->view(), .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    writes[depthBinding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = depthBinding,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &depth};
    writes[normalBinding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = normalBinding,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &normals};
    writes[resultBinding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = resultBinding,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &resultImage};
    // 天空和覆盖度的 shader 不声明 binding 10，纯光栅设备也能运行。
    if (bounce) {
        writes[surfelDepthBinding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
            .dstBinding = surfelDepthBinding, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &surfelDepth};
    }
    vkUpdateDescriptorSets(device_, bounce ? bindingCount : surfelDepthBinding, writes.data(), 0, nullptr);
    const VkDescriptorSet sets[] = {set, cameraSet};
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, bounce ? bouncePipeline_ : pipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 2, sets, 0, nullptr);
    const GenerationConstants constants{generationFrame_, gather ? 1u : 0u, bounce && sharingEnabled ? 1u : 0u};
    vkCmdPushConstants(commands, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
    ++generationFrame_;
    constexpr std::uint32_t groupSize = surfelCoverageGroupSize;
    vkCmdDispatch(commands, (size.width + groupSize - 1) / groupSize, (size.height + groupSize - 1) / groupSize, 1);

    if (sleepingRequests) {
        // 普通盘先分配，再从同一个空闲栈取 ID。Ray 和 Integrate 都不会读到本帧刚出生的盘。
        if (!sleepingPipeline_) sleepingPipeline_ = sleepingBindings_.makePipeline(sleepingCode);
        constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        constexpr auto write = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        surfelBarrier(commands, compute, write, compute, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | write);
        const VkBuffer handles[] = {pool.aliveCount.handle(), pool.surfels.handle(), pool.alive.handle(),
                                    pool.dead.handle(), pool.recycleInfo.handle(), sleepingRequests};
        sleepingBindings_.bind(commands, frameIndex, cameraSet, handles);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, sleepingPipeline_);
        // 请求数在 GPU 上产生。按池容量发出线程，只有前 requestCount 个线程读取请求。
        vkCmdDispatch(commands, (SurfelPool::capacity + surfelGridGroupSize - 1) / surfelGridGroupSize, 1, 1);
    }

    // 圆盘池供后续计算和调试读回。插值图还要供 LightingPass 或 G/B 视图的片段着色器采样。
    VkPipelineStageFlags2 stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;
    VkAccessFlags2 access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
                            VK_ACCESS_2_TRANSFER_READ_BIT;
    if (gather) {
        stages |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        access |= VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    }
    surfelBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  stages, access);
    return *result;
}

} // namespace dd_renderer
