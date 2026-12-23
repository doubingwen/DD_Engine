#include "surfel_ray_pass.h"

#include "dd/renderer/scene.h"
#include "dd/renderer/frame_bindings.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"
#include "surfel_compute_bindings.h"
#include "surfel_grid_build_pass.h"
#include "surfel_grid_config.h"
#include "surfel_ray_budget.h"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <unordered_map>

namespace dd_renderer {
namespace {
constexpr std::uint32_t rayCode[] = {
#include "surfel_ray.comp.inc"
};
constexpr std::uint32_t allocateCode[] = {
#include "surfel_ray_allocate.comp.inc"
};
constexpr std::uint32_t bounceCode[] = {
#include "surfel_ray.comp.bounce.inc"
};
constexpr std::uint32_t cachedBounceCode[] = {
#include "surfel_ray.comp.cache.inc"
};
constexpr std::uint32_t sleepingBounceCode[] = {
#include "surfel_ray.comp.sleeping.inc"
};
constexpr std::uint32_t guidedBounceCode[] = {
#include "surfel_ray.comp.guiding.inc"
};

constexpr std::uint32_t bounceStorageCount = 7; // 圆盘池 4 个缓冲、命中表、射线分配表和追踪结果
constexpr std::uint32_t cacheStorageCount = bounceStorageCount + 3; // 两个网格缓冲和调试计数
constexpr std::uint32_t sleepingStorageCount = cacheStorageCount + 1; // 休眠补点请求
constexpr std::uint32_t guidingStorageCount = sleepingStorageCount + 1; // 每盘的方向亮度历史
constexpr VkDeviceSize guideBytes = SurfelPool::capacity * surfelGuideCells * sizeof(std::uint32_t);
// 预留计数器之后紧跟请求数组。每项 std430 布局为 position + cellIndex + normal + 4 字节填充。
constexpr VkDeviceSize requestBytes = sleepingRequestHeaderBytes + SurfelPool::capacity * 32u;
// 对应 GLSL 的 RayStats，按圆盘 ID 覆盖写入当前帧的统计。
constexpr VkDeviceSize statsBytes = SurfelPool::capacity * 4 * sizeof(std::uint32_t);
// 对应 GLSL 的 SurfelRayResult。前 16 字节是本帧采样和历史长度，后 16 字节是上帧均值和填充。
constexpr VkDeviceSize resultBytes = SurfelPool::capacity * 32u;
constexpr std::uint32_t tilesPerRow = 400;
constexpr VkExtent2D depthExtent{tilesPerRow * surfelDepthSide,
    ((SurfelPool::capacity + tilesPerRow - 1) / tilesPerRow) * surfelDepthSide};
constexpr VkFormat depthFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
static_assert(surfelGridGroupSize % surfelRayTeamSize == 0);
// 只保留每个圆盘的采样数，最多 960 万条主路径由盘内线程循环追踪。
constexpr VkDeviceSize budgetBytes = SurfelPool::capacity * sizeof(std::uint32_t);

// 一个 BLAS 部件一条记录。顶点和索引直接使用原网格显存地址，纹理由数组下标引用。
struct alignas(16) HitPart {
    VkDeviceAddress vertices;
    VkDeviceAddress indices;
    std::array<float, 4> baseColor;
    std::array<float, 3> emission;
    std::uint32_t firstEmitter; // 当前部件在灯面表中的起点，非发光部件为 UINT32_MAX。
    float metallic;
    float alphaCutoff;
    std::uint32_t firstTexture;
    std::uint32_t doubleSided;
};
static_assert(offsetof(HitPart, baseColor) == 16 && offsetof(HitPart, firstTexture) == 56 && sizeof(HitPart) == 64);
static_assert(offsetof(HitPart, firstEmitter) == 44);
static_assert(offsetof(ModelVertex, position) == 0 && offsetof(ModelVertex, uv) == 12 &&
              offsetof(ModelVertex, normal) == 20 && sizeof(ModelVertex) == 48);

std::unique_ptr<dd_vulkan::DeviceLocalBuffer> uploadRayTable(const dd_vulkan::Device& device,
    VkPhysicalDevice physicalDevice, std::span<const std::byte> bytes, VkBufferUsageFlags usage) {
    const dd_vulkan::UploadBuffer staging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
    auto buffer = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device.handle(), physicalDevice, bytes.size(),
        usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const dd_vulkan::BufferUpload uploads[] = {{staging.handle(), buffer->handle(), bytes.size()}};
    dd_vulkan::initializeDeviceLocalBuffers(device, {}, uploads);
    return buffer;
}

std::unique_ptr<dd_vulkan::DeviceLocalBuffer> uploadHitTable(const dd_vulkan::Device& device,
    VkPhysicalDevice physicalDevice, const SurfelAccelerationStructure& acceleration,
    std::vector<VkDescriptorImageInfo>& images) {
    if (!device.supportsRayMaterialTextures()) return nullptr;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    const auto& limits = properties.limits;
    const auto parts = acceleration.geometries();
    if (parts.empty() || parts.size() > limits.maxStorageBufferRange / sizeof(HitPart) ||
        budgetBytes > limits.maxStorageBufferRange || resultBytes > limits.maxStorageBufferRange ||
        limits.maxPerStageDescriptorStorageBuffers < bounceStorageCount ||
        limits.maxDescriptorSetStorageBuffers < bounceStorageCount) return nullptr;
    // 预留一张环境图和它的采样器，另有 TLAS、方向深度图、相机和局部光两个 UBO。
    const auto maxTextures = std::min({limits.maxPerStageDescriptorSamplers - 1u, limits.maxDescriptorSetSamplers - 1u,
        limits.maxPerStageDescriptorSampledImages - 1u, limits.maxDescriptorSetSampledImages - 1u,
        limits.maxPerStageResources - bounceStorageCount - 5u});

    std::vector<HitPart> table;
    table.reserve(parts.size());
    std::unordered_map<const ModelTexture*, std::uint32_t> firstTextures;
    for (const auto& part : parts) {
        const auto& material = part.model->material(part.materialIndex);
        const auto& texture = part.model->texture(part.materialIndex);
        // 相同材质只登记一次，连续三个描述符依次是基础色、ORM、自发光。
        auto [entry, inserted] = firstTextures.try_emplace(&texture, static_cast<std::uint32_t>(images.size()));
        if (inserted) {
            const auto descriptors = texture.diffuseDescriptors();
            if (images.size() + descriptors.size() > maxTextures) return nullptr;
            images.insert(images.end(), descriptors.begin(), descriptors.end());
        }
        const auto& p = material.parameters;
        table.push_back({part.vertices, part.indices, p.baseColor, {p.emission[0], p.emission[1], p.emission[2]},
                         part.firstEmitter, p.metallic, p.alphaCutoff, entry->second, material.doubleSided ? 1u : 0u});
    }
    return uploadRayTable(device, physicalDevice, std::as_bytes(std::span{table}), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
}
} // namespace

SurfelRayPass::SurfelRayPass(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const SurfelPool& pool,
                             const SurfelAccelerationStructure& acceleration,
                             VkDescriptorSetLayout cameraLayout, VkDescriptorSetLayout lightLayout,
                             const SurfelGrid& grid)
    : device_(device.handle()) {
    using dd_vulkan::checkVkResult;
    geometry_ = pool.surfels.handle();
    const VkAccelerationStructureKHR tlas = acceleration.handle();
    if (!tlas) return; // 纯透明场景没有参与 GBuffer 的圆盘。

    std::vector<VkDescriptorImageInfo> images;
    hitTable_ = uploadHitTable(device, physicalDevice, acceleration, images);
    const auto textureCount = static_cast<std::uint32_t>(images.size());
    if (hitTable_) {
        // 与顶点、索引一样通过设备地址访问，不额外占用存储缓冲描述符。
        const auto emitters = acceleration.emissiveTriangles();
        if (!emitters.empty()) {
            emitters_ = uploadRayTable(device, physicalDevice, std::as_bytes(emitters),
                                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
            const VkBufferDeviceAddressInfo address{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                                                     .buffer = emitters_->handle()};
            sampling_.emitters = vkGetBufferDeviceAddress(device_, &address);
            sampling_.emitterCount = static_cast<std::uint32_t>(emitters.size());
        }
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        const auto& limits = properties.limits;
        // 给 TLAS、方向深度图、相机 UBO、局部光 UBO 和环境图预留位置。
        const auto available = std::min({limits.maxPerStageDescriptorStorageBuffers,
            limits.maxDescriptorSetStorageBuffers, limits.maxPerStageResources - textureCount - 5u});
        if (available >= cacheStorageCount && limits.maxStorageBufferRange >= statsBytes) {
            rayStats_ = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device_, physicalDevice, statsBytes,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            if (available >= sleepingStorageCount && limits.maxStorageBufferRange >= requestBytes)
                sleepingRequests_ = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device_, physicalDevice, requestBytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            if (sleepingRequests_ && available >= guidingStorageCount && limits.maxStorageBufferRange >= guideBytes)
                guidingHistory_ = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device_, physicalDevice, guideBytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        }
        rayBudget_ = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device_, physicalDevice, budgetBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        rayResults_ = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device_, physicalDevice, resultBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        depthAtlas_ = std::make_unique<dd_vulkan::Image>(device_, physicalDevice, depthExtent, depthFormat,
            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, supportsBounceCache() ? 2u : 1u);
    }
    // 设备不支持非统一纹理索引或场景超出描述符上限时，仍保留天空查询的 0～4 号绑定。
    std::uint32_t storageCount = hitTable_ ? bounceStorageCount : 4u;
    if (supportsBounceCache()) storageCount = cacheStorageCount;
    if (sleepingRequests_) storageCount = sleepingStorageCount;
    if (guidingHistory_) storageCount = guidingStorageCount;
    // 另有 TLAS，漫反射时还包括材质纹理数组和方向深度图。
    const std::uint32_t bindingCount = storageCount + (hitTable_ ? 3u : 1u);
    constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {4, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, compute, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureCount, compute, nullptr},
        {7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {9, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, compute, nullptr},
        {10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {11, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {12, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {14, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
    };
    const VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = bindingCount, .pBindings = bindings};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &setInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(rays)");
    try {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, storageCount},
            {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureCount},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1, .poolSizeCount = hitTable_ ? 4u : 2u, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(rays)");
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = 1, .pSetLayouts = &setLayout_};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, &set_), "vkAllocateDescriptorSets(rays)");

        // 绑定顺序与 surfel_ray.comp 一致。第 4 个绑定通过 pNext 传入场景加速结构。
        const VkDescriptorBufferInfo buffers[] = {
            {pool.aliveCount.handle(), 0, VK_WHOLE_SIZE}, {pool.alive.handle(), 0, VK_WHOLE_SIZE},
            {geometry_, 0, VK_WHOLE_SIZE}, {pool.recycleInfo.handle(), 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet writes[std::size(bindings)]{};
        for (std::uint32_t i = 0; i < std::size(buffers); ++i) {
            writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = i,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
        }
        const VkWriteDescriptorSetAccelerationStructureKHR sceneInfo{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .accelerationStructureCount = 1, .pAccelerationStructures = &tlas};
        writes[4] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &sceneInfo, .dstSet = set_,
            .dstBinding = 4, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR};
        VkDescriptorBufferInfo table{};
        VkDescriptorBufferInfo budget{};
        VkDescriptorBufferInfo results{};
        VkDescriptorImageInfo depth{};
        if (hitTable_) {
            table = {hitTable_->handle(), 0, VK_WHOLE_SIZE};
            writes[5] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 5,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &table};
            writes[6] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 6,
                .descriptorCount = textureCount, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = images.data()};
            budget = {rayBudget_->handle(), 0, VK_WHOLE_SIZE};
            writes[7] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 7,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &budget};
            results = {rayResults_->handle(), 0, VK_WHOLE_SIZE};
            writes[8] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 8,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &results};
            depth = {.imageView = depthAtlas_->view(), .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
            writes[9] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 9,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &depth};
            const VkSamplerCreateInfo samplerInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
            checkVkResult(vkCreateSampler(device_, &samplerInfo, nullptr, &depthSampler_), "vkCreateSampler(surfel depth)");
        }
        const VkDescriptorBufferInfo cacheBuffers[] = {
            {grid.cellInfo, 0, VK_WHOLE_SIZE}, {grid.cellToSurfel, 0, VK_WHOLE_SIZE},
            {rayStats_ ? rayStats_->handle() : VK_NULL_HANDLE, 0, VK_WHOLE_SIZE},
            {sleepingRequests_ ? sleepingRequests_->handle() : VK_NULL_HANDLE, 0, VK_WHOLE_SIZE},
            {guidingHistory_ ? guidingHistory_->handle() : VK_NULL_HANDLE, 0, VK_WHOLE_SIZE}};
        if (supportsBounceCache()) {
            for (std::uint32_t i = 0; 10 + i < bindingCount; ++i) {
                writes[10 + i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 10 + i,
                    .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &cacheBuffers[i]};
            }
        }
        vkUpdateDescriptorSets(device_, bindingCount, writes, 0, nullptr);

        const VkPushConstantRange frameRange{compute, 0, sizeof(Sampling)};
        const VkDescriptorSetLayout layouts[] = {setLayout_, cameraLayout, lightLayout};
        const VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = hitTable_ ? 3u : 1u, .pSetLayouts = layouts,
            .pushConstantRangeCount = 1, .pPushConstantRanges = &frameRange};
        checkVkResult(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreatePipelineLayout(rays)");
        pipeline_ = createSurfelComputePipeline(device_, layout_, rayCode);
        if (hitTable_) {
            allocateRays_ = createSurfelComputePipeline(device_, layout_, allocateCode);
            std::span<const std::uint32_t> code = bounceCode;
            if (supportsBounceCache()) code = cachedBounceCode;
            if (sleepingRequests_) code = sleepingBounceCode;
            bouncePipeline_ = createSurfelComputePipeline(device_, layout_, code);
            if (guidingHistory_) guidedPipeline_ = createSurfelComputePipeline(device_, layout_, guidedBounceCode);
        }
    } catch (...) {
        release();
        throw;
    }
}

SurfelRayPass::~SurfelRayPass() { release(); }

void SurfelRayPass::release() noexcept {
    vkDestroySampler(device_, depthSampler_, nullptr);
    vkDestroyPipeline(device_, bouncePipeline_, nullptr);
    vkDestroyPipeline(device_, guidedPipeline_, nullptr);
    vkDestroyPipeline(device_, allocateRays_, nullptr);
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

bool SurfelRayPass::matchesPool(const SurfelPool& pool) const noexcept {
    return pool.surfels.handle() == geometry_;
}

SurfelRayOutput SurfelRayPass::record(VkCommandBuffer commands, VkDescriptorSet cameraSet,
                                      const LightBindings& lights,
                                      const DirectionalLight* bounceLight, SurfelRaySteps steps) {
    if (!pipeline_) return {};
    const bool bounce = bounceLight != nullptr;
    if (bounce && !bouncePipeline_) throw std::logic_error("Surfel bounce requires indexed material textures");
    if (!bounce) steps = {};
    const std::uint32_t useCache = steps.cacheEnabled && supportsBounceCache() && steps.maxStep > 1;
    const VkBuffer requests = useCache && sleepingRequests_ ? sleepingRequests_->handle() : VK_NULL_HANDLE;
    const std::uint32_t useRoulette = steps.rouletteEnabled && steps.rayStep > 1;
    const bool useGuiding = steps.guidingEnabled && supportsRayGuiding();
    if (steps.rayStep != sampling_.rayStep || steps.maxStep != sampling_.maxStep ||
        useCache != sampling_.cacheEnabled || useRoulette != sampling_.rouletteEnabled ||
        useGuiding != guidingEnabled_) resetHistory();
    guidingEnabled_ = useGuiding;
    sampling_.rayStep = steps.rayStep;
    sampling_.maxStep = steps.maxStep;
    sampling_.cacheEnabled = useCache;
    sampling_.rouletteEnabled = useRoulette;
    if (bounce) {
        if (sampling_.direction != bounceLight->direction() || sampling_.color != bounceLight->color() ||
            sampling_.intensity != bounceLight->intensity()) resetHistory();
        sampling_.direction = bounceLight->direction();
        sampling_.color = bounceLight->color();
        sampling_.intensity = bounceLight->intensity();
        sampling_.environmentIntensity = lights.environmentIntensity;
    }
    const VkDescriptorSet sets[] = {set_, cameraSet, lights.set};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0,
                            bounce ? 3u : 1u, sets, 0, nullptr);
    vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(sampling_), &sampling_);
    constexpr auto groups = (SurfelPool::capacity + surfelGridGroupSize - 1) / surfelGridGroupSize;
    constexpr auto bounceThreadCount = SurfelPool::capacity * surfelRayTeamSize;
    constexpr auto bounceGroups = (bounceThreadCount + surfelGridGroupSize - 1) / surfelGridGroupSize;
    constexpr auto compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    constexpr auto write = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    constexpr auto access = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | write;
    if (bounce) {
        // 只在首次使用时转换布局。此后以 GENERAL 跨帧保留深度，下面的计算屏障串联两帧的读写。
        if (!depthLayoutReady_) {
            const VkImageMemoryBarrier2 prepare{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .dstStageMask = compute, .dstAccessMask = access,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = depthAtlas_->handle(),
                .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1,
                                     .layerCount = VK_REMAINING_ARRAY_LAYERS}};
            const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &prepare};
            vkCmdPipelineBarrier2(commands, &dependency);
            depthLayoutReady_ = true;
        }
        // 等上帧读完共用缓冲。Allocate 覆盖所有活跃 ID 的采样数，无需先清空。
        surfelBarrier(commands, compute | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                      write | VK_ACCESS_2_TRANSFER_WRITE_BIT, compute | VK_PIPELINE_STAGE_2_CLEAR_BIT,
                      access | VK_ACCESS_2_TRANSFER_WRITE_BIT);
        // 清空休眠请求计数和分配路径互相独立，Ray 需要两者都完成。
        if (requests) vkCmdFillBuffer(commands, requests, 0, sleepingRequestHeaderBytes, 0);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, allocateRays_);
        vkCmdDispatch(commands, groups, 1, 1);
        surfelBarrier(commands, compute | VK_PIPELINE_STAGE_2_CLEAR_BIT,
                      write | VK_ACCESS_2_TRANSFER_WRITE_BIT, compute, access);
    }
    // 关闭引导时使用原管线，不读写方向亮度表，也不占用引导采样的组内共享内存。
    VkPipeline tracePipeline = bounce ? bouncePipeline_ : pipeline_;
    if (useGuiding) tracePipeline = guidedPipeline_;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, tracePipeline);
    // 漫反射按 8 个线程一盘并行追踪，天空查询仍为一个线程一盘。
    vkCmdDispatch(commands, bounce ? bounceGroups : groups, 1, 1);
    // Integrate 读取原始光照，Integrate 和 Generate 都要采样刚更新的方向深度图。
    surfelBarrier(commands, compute, write, compute | VK_PIPELINE_STAGE_2_COPY_BIT,
                  access | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);
    const std::uint32_t traceFrame = sampling_.traceFrame++;
    if (!bounce) return {};
    const auto layer = supportsBounceCache() ? traceFrame % 2u : 0u;
    return {rayResults_->handle(), {depthSampler_, depthAtlas_->layerView(layer), VK_IMAGE_LAYOUT_GENERAL},
            traceFrame, requests};
}

} // namespace dd_renderer
