#include "surfel_generation_pass.h"

#include "dd/renderer/gi/surfel_pool.h"
#include "dd/vulkan/check_result.h"
#include "passes/geometry_pass.h"

#include <array>
#include <stdexcept>

namespace dd_renderer {
namespace {

constexpr std::uint32_t poolBufferCount = 5;
constexpr std::uint32_t imageCount = 2;
constexpr std::uint32_t bindingCount = poolBufferCount + imageCount;
constexpr std::uint32_t computeCode[] = {
#include "surfel_generate.comp.inc"
};

} // namespace

SurfelGenerationPass::SurfelGenerationPass(VkDevice device, VkPhysicalDevice physicalDevice,
                                           VkDescriptorSetLayout cameraLayout, std::uint32_t frameCount)
    : device_(device), sets_(frameCount) {
    using dd_vulkan::checkVkResult;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    if (properties.limits.maxPerStageDescriptorStorageBuffers < poolBufferCount ||
        properties.limits.maxDescriptorSetStorageBuffers < poolBufferCount)
        throw std::runtime_error("Surfel generation requires five compute storage buffer bindings");

    std::array<VkDescriptorSetLayoutBinding, bindingCount> bindings{};
    for (std::uint32_t i = 0; i < bindings.size(); ++i) {
        bindings[i] = {.binding = i,
            .descriptorType = i < poolBufferCount ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    }
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = bindingCount, .pBindings = bindings.data()};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(surfel)");
    VkShaderModule shader{};
    try {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, poolBufferCount * frameCount},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, imageCount * frameCount},
        };
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = 2, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(surfel)");
        const std::vector<VkDescriptorSetLayout> frameLayouts(frameCount, setLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = frameCount, .pSetLayouts = frameLayouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, sets_.data()), "vkAllocateDescriptorSets(surfel)");

        const VkDescriptorSetLayout layouts[] = {setLayout_, cameraLayout};
        const VkPipelineLayoutCreateInfo pipelineLayoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2, .pSetLayouts = layouts};
        checkVkResult(vkCreatePipelineLayout(device_, &pipelineLayoutInfo, nullptr, &pipelineLayout_), "vkCreatePipelineLayout(surfel)");
        const VkShaderModuleCreateInfo shaderInfo{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = sizeof(computeCode), .pCode = computeCode};
        checkVkResult(vkCreateShaderModule(device_, &shaderInfo, nullptr, &shader), "vkCreateShaderModule(surfel)");
        const VkComputePipelineCreateInfo pipelineInfo{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                      .module = shader, .pName = "main"}, .layout = pipelineLayout_};
        checkVkResult(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline_),
                      "vkCreateComputePipelines(surfel)");
    } catch (...) {
        vkDestroyShaderModule(device_, shader, nullptr);
        release();
        throw;
    }
    vkDestroyShaderModule(device_, shader, nullptr);
}

SurfelGenerationPass::~SurfelGenerationPass() { release(); }

void SurfelGenerationPass::release() noexcept {
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

void SurfelGenerationPass::record(VkCommandBuffer commands, std::size_t frameIndex, const GBuffer& gbuffer,
                                  VkDescriptorSet cameraSet, const SurfelPool& pool) {
    // set 0 的 binding 0～4 对应圆盘池，5 和 6 读取本帧的深度与法线。
    const VkDescriptorBufferInfo buffers[poolBufferCount] = {
        {pool.aliveCount.handle(), 0, VK_WHOLE_SIZE}, {pool.surfels.handle(), 0, VK_WHOLE_SIZE},
        {pool.alive.handle(), 0, VK_WHOLE_SIZE}, {pool.dead.handle(), 0, VK_WHOLE_SIZE},
        {pool.recycleInfo.handle(), 0, VK_WHOLE_SIZE},
    };
    const VkDescriptorImageInfo images[imageCount] = {
        {.imageView = gbuffer.depth.view(), .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
        {.imageView = gbuffer.colors[1].view(), .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    const VkDescriptorSet set = sets_.at(frameIndex);
    std::array<VkWriteDescriptorSet, bindingCount> writes{};
    for (std::uint32_t i = 0; i < poolBufferCount; ++i) {
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    }
    for (std::uint32_t i = 0; i < imageCount; ++i) {
        const auto binding = poolBufferCount + i;
        writes[binding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = binding,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &images[i]};
    }
    vkUpdateDescriptorSets(device_, bindingCount, writes.data(), 0, nullptr);
    const VkDescriptorSet sets[] = {set, cameraSet};
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 2, sets, 0, nullptr);
    vkCmdDispatch(commands, 1, 1, 1);

    // 所有帧共用同一池：下一次 dispatch 检查 aliveCount 和调试读回前，本次写入须已可见。
    const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT};
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace dd_renderer
