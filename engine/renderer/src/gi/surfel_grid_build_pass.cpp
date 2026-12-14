#include "surfel_grid_build_pass.h"
#include "dd/renderer/gi/surfel_pool.h"
#include "dd/vulkan/check_result.h"
#include "surfel_grid_config.h"

#include <array>
#include <span>
#include <stdexcept>

namespace dd_renderer {
namespace {
using dd_vulkan::checkVkResult;
constexpr uint32_t prepareCode[] = {
#include "surfel_grid_prepare.comp.inc"
};
constexpr uint32_t countCode[] = {
#include "surfel_grid_count.comp.inc"
};
constexpr uint32_t allocateCode[] = {
#include "surfel_grid_allocate.comp.inc"
};
constexpr uint32_t fillCode[] = {
#include "surfel_grid_fill.comp.inc"
};

// 中心区有 resolution 层，六个外区各有 layers 层，每层均为 resolution² 个格子。
static_assert(surfelGridResolution > 0 && surfelGridResolution % 2 == 0);
static_assert(surfelGridLayers > 0 && surfelGridGroupSize > 0);
constexpr uint32_t cellCount = surfelGridResolution * surfelGridResolution *
                               (surfelGridResolution + 6 * surfelGridLayers);
// 对应 surfel_grid_buffers.glsl 中两个全局计数器和每格的 {offset, count}。
constexpr VkDeviceSize cellInfoBytes = (2 + 2 * cellCount) * sizeof(uint32_t);
// 共享容量预算，单个圆盘可以引用超过 32 格。实际可用项数由着色器查询缓冲长度。
constexpr uint32_t referenceCapacity = SurfelPool::capacity * 32;

constexpr uint32_t groupCount(uint32_t itemCount) {
    //整数除法向上取整写法  按理应该是itemCount/64
    return (itemCount + surfelGridGroupSize - 1) / surfelGridGroupSize;
}

constexpr auto gridUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
constexpr auto storageWrite = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
constexpr auto storageAccess = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | storageWrite;

VkPipeline makePipeline(VkDevice device, VkPipelineLayout layout, std::span<const uint32_t> code) {
    const VkShaderModuleCreateInfo moduleInfo{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = code.size_bytes(), .pCode = code.data()};
    VkShaderModule module{};
    checkVkResult(vkCreateShaderModule(device, &moduleInfo, nullptr, &module), "vkCreateShaderModule(surfel grid)");
    const VkComputePipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
    VkPipeline pipeline{};
    const VkResult result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device, module, nullptr);
    checkVkResult(result, "vkCreateComputePipelines(surfel grid)");
    return pipeline;
}

void gridBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 src, VkAccessFlags2 srcAccess,
                 VkPipelineStageFlags2 dst, VkAccessFlags2 dstAccess) {
    const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = src, .srcAccessMask = srcAccess, .dstStageMask = dst, .dstAccessMask = dstAccess};
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1, .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(commands, &dependency);
}
} // namespace

SurfelGridBuildPass::SurfelGridBuildPass(VkDevice device, VkPhysicalDevice physicalDevice,
                                         VkDescriptorSetLayout cameraLayout, uint32_t frameCount)
    : cellInfo(device, physicalDevice, cellInfoBytes, gridUsage),
      cellToSurfel(device, physicalDevice, referenceCapacity * sizeof(uint32_t), gridUsage),
      device_(device), sets_(frameCount) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    constexpr uint32_t bindingCount = 5;
    if (properties.limits.maxPerStageDescriptorStorageBuffers < bindingCount ||
        properties.limits.maxDescriptorSetStorageBuffers < bindingCount)
        throw std::runtime_error("Surfel grid requires five compute storage buffer bindings");
    try {
        std::array<VkDescriptorSetLayoutBinding, bindingCount> bindings{};
        for (uint32_t i = 0; i < bindings.size(); ++i)
            bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
        const VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = bindingCount, .pBindings = bindings.data()};
        checkVkResult(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(grid)");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, bindingCount * frameCount};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = 1, .pPoolSizes = &size};
        checkVkResult(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(grid)");
        const std::vector<VkDescriptorSetLayout> frameLayouts(frameCount, setLayout_);
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = frameCount, .pSetLayouts = frameLayouts.data()};
        checkVkResult(vkAllocateDescriptorSets(device, &alloc, sets_.data()), "vkAllocateDescriptorSets(grid)");
        const VkDescriptorSetLayout layouts[] = {setLayout_, cameraLayout};
        const VkPipelineLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2, .pSetLayouts = layouts};
        checkVkResult(vkCreatePipelineLayout(device, &info, nullptr, &layout_), "vkCreatePipelineLayout(grid)");
        prepare_ = makePipeline(device, layout_, prepareCode);
        count_ = makePipeline(device, layout_, countCode);
        allocate_ = makePipeline(device, layout_, allocateCode);
        fill_ = makePipeline(device, layout_, fillCode);
    } catch (...) {
        release();
        throw;
    }
}

SurfelGridBuildPass::~SurfelGridBuildPass() { release(); }

void SurfelGridBuildPass::release() noexcept {
    vkDestroyPipeline(device_, fill_, nullptr);
    vkDestroyPipeline(device_, allocate_, nullptr);
    vkDestroyPipeline(device_, count_, nullptr);
    vkDestroyPipeline(device_, prepare_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

SurfelGrid SurfelGridBuildPass::record(VkCommandBuffer commands, std::size_t frameIndex,
                                       VkDescriptorSet cameraSet, const SurfelPool& pool) {
    const VkBuffer handles[] = {pool.aliveCount.handle(), pool.alive.handle(), pool.surfels.handle(),
                                cellInfo.handle(), cellToSurfel.handle()};
    const VkDescriptorSet set = sets_.at(frameIndex);
    std::array<VkDescriptorBufferInfo, std::size(handles)> buffers{};
    std::array<VkWriteDescriptorSet, std::size(handles)> writes{};
    for (uint32_t i = 0; i < buffers.size(); ++i) {
        buffers[i] = {handles[i], 0, VK_WHOLE_SIZE};
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    const VkDescriptorSet sets[] = {set, cameraSet};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 2, sets, 0, nullptr);

    // 两个在途帧共享相机相对网格。等上一帧访问和可能的读回完成后，再重建网格。
    gridBarrier(commands, compute | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, storageWrite | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                compute, storageAccess);

    // Prepare：每个线程清空一个格子，线程 0 同时重置全局计数器。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, prepare_);
    vkCmdDispatch(commands, groupCount(cellCount), 1, 1);
    gridBarrier(commands, compute, storageWrite, compute, storageAccess);

    // Count：每个活跃圆盘为所覆盖的格子增加引用数。知道每个cell放多少个surfel和他们的id
    constexpr uint32_t surfelGroups = groupCount(SurfelPool::capacity);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, count_);
    vkCmdDispatch(commands, surfelGroups, 1, 1);
    gridBarrier(commands, compute, storageWrite, compute, storageAccess);

    // Allocate：为每个非空格子预留连续的 ID 区间，并清零写入游标。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, allocate_);
    vkCmdDispatch(commands, groupCount(cellCount), 1, 1);
    gridBarrier(commands, compute, storageWrite, compute, storageAccess);

    //这边我们引入一个问题，到底是用时间换显存还是用显存换时间
	//上面拿到cellinfo 知道需要多少显存来存储cellToSurfel
    //我们提前申请最大cellToSurfel，随后用cellinfo 往里面填写数据，但这可能出现显存浪费
    //但是也可以再拿到cellinfo ，动态申请内存，但这多一个CPU与GPU交互


    // Fill：再次遍历圆盘，把 ID 写入对应格子的区间。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, fill_);
    vkCmdDispatch(commands, surfelGroups, 1, 1);
    gridBarrier(commands, compute, storageWrite,
                compute | VK_PIPELINE_STAGE_2_COPY_BIT, storageAccess | VK_ACCESS_2_TRANSFER_READ_BIT);
    return {cellInfo.handle(), cellToSurfel.handle()};
}
} // namespace dd_renderer
