#include "surfel_compute_bindings.h"
#include "dd/vulkan/check_result.h"

#include <stdexcept>

namespace dd_renderer {
using dd_vulkan::checkVkResult;

SurfelComputeBindings::SurfelComputeBindings(VkDevice device, VkPhysicalDevice physicalDevice,
    VkDescriptorSetLayout cameraLayout, uint32_t frameCount, uint32_t bufferCount, uint32_t pushConstantBytes,
    bool hasSampledImage)
    : device_(device), sets_(frameCount), buffers_(bufferCount), writes_(bufferCount + (hasSampledImage ? 1u : 0u)) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    if (properties.limits.maxPerStageDescriptorStorageBuffers < bufferCount ||
        properties.limits.maxDescriptorSetStorageBuffers < bufferCount)
        throw std::runtime_error("Not enough storage buffer bindings for surfel compute");
    try {
        std::vector<VkDescriptorSetLayoutBinding> bindings(writes_.size());
        for (uint32_t i = 0; i < bindings.size(); ++i)
            bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
        if (hasSampledImage) bindings.back().descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        const VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        checkVkResult(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(surfel)");
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, bufferCount * frameCount},
                                              {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frameCount}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = hasSampledImage ? 2u : 1u, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(surfel)");
        const std::vector<VkDescriptorSetLayout> frameLayouts(frameCount, setLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = frameCount, .pSetLayouts = frameLayouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device, &alloc, sets_.data()), "vkAllocateDescriptorSets(surfel)");
        const VkDescriptorSetLayout layouts[] = {setLayout_, cameraLayout};
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, pushConstantBytes};
        const VkPipelineLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2, .pSetLayouts = layouts, .pushConstantRangeCount = pushConstantBytes ? 1u : 0u,
            .pPushConstantRanges = pushConstantBytes ? &range : nullptr};
        checkVkResult(vkCreatePipelineLayout(device, &info, nullptr, &layout_), "vkCreatePipelineLayout(surfel)");
    } catch (...) {
        release();
        throw;
    }
}

SurfelComputeBindings::~SurfelComputeBindings() { release(); }

void SurfelComputeBindings::release() noexcept {
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

VkPipeline SurfelComputeBindings::makePipeline(std::span<const uint32_t> code) const {
    return createSurfelComputePipeline(device_, layout_, code);
}

VkPipeline createSurfelComputePipeline(VkDevice device, VkPipelineLayout layout, std::span<const uint32_t> code) {
    const VkShaderModuleCreateInfo moduleInfo{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = code.size_bytes(), .pCode = code.data()};
    VkShaderModule module{};
    checkVkResult(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "vkCreateShaderModule(surfel)");
    const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
    VkPipeline pipeline{};
    const VkResult result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device, module, nullptr);
    checkVkResult(result, "vkCreateComputePipelines(surfel)");
    return pipeline;
}

void SurfelComputeBindings::bind(VkCommandBuffer commands, std::size_t frameIndex, VkDescriptorSet cameraSet,
                                  std::span<const VkBuffer> handles, const VkDescriptorImageInfo* sampledImage) {
    if (handles.size() != buffers_.size() || handles.size() + (sampledImage ? 1u : 0u) != writes_.size())
        throw std::logic_error("Wrong surfel compute bindings");
    const VkDescriptorSet set = sets_.at(frameIndex);
    for (uint32_t i = 0; i < buffers_.size(); ++i) {
        buffers_[i] = {handles[i], 0, VK_WHOLE_SIZE};
        writes_[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers_[i]};
    }
    if (sampledImage) {
        writes_.back() = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
            .dstBinding = static_cast<uint32_t>(buffers_.size()), .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = sampledImage};
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes_.size()), writes_.data(), 0, nullptr);
    const VkDescriptorSet sets[] = {set, cameraSet};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 2, sets, 0, nullptr);
}

void surfelBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 src, VkAccessFlags2 srcAccess,
                 VkPipelineStageFlags2 dst, VkAccessFlags2 dstAccess) {
    const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = src, .srcAccessMask = srcAccess, .dstStageMask = dst, .dstAccessMask = dstAccess};
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
}
} // namespace dd_renderer
