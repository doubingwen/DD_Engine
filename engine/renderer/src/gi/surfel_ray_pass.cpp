#include "surfel_ray_pass.h"

#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"
#include "surfel_compute_bindings.h"
#include "surfel_grid_config.h"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <unordered_map>

namespace dd_renderer {
namespace {
constexpr std::uint32_t rayCode[] = {
#include "surfel_ray.comp.inc"
};
constexpr std::uint32_t bounceCode[] = {
#include "surfel_ray.comp.bounce.inc"
};

// 一个 BLAS 部件一条记录。顶点和索引直接使用原网格显存地址，纹理由数组下标引用。
struct alignas(16) HitPart {
    VkDeviceAddress vertices;
    VkDeviceAddress indices;
    std::array<float, 4> baseColor;
    std::array<float, 4> emission;
    float metallic;
    float alphaCutoff;
    std::uint32_t firstTexture;
    std::uint32_t doubleSided;
};
static_assert(offsetof(HitPart, baseColor) == 16 && offsetof(HitPart, firstTexture) == 56 && sizeof(HitPart) == 64);
static_assert(offsetof(ModelVertex, position) == 0 && offsetof(ModelVertex, uv) == 12 &&
              offsetof(ModelVertex, normal) == 20 && sizeof(ModelVertex) == 48);

std::unique_ptr<dd_vulkan::DeviceLocalBuffer> uploadHitTable(const dd_vulkan::Device& device,
    VkPhysicalDevice physicalDevice, const SurfelAccelerationStructure& acceleration,
    std::vector<VkDescriptorImageInfo>& images) {
    if (!device.supportsRayMaterialTextures()) return nullptr;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    const auto& limits = properties.limits;
    const auto parts = acceleration.geometries();
    if (parts.empty() || parts.size() > limits.maxStorageBufferRange / sizeof(HitPart)) return nullptr;
    const auto maxTextures = std::min({limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSamplers,
        limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages, limits.maxPerStageResources - 6u});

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
        table.push_back({part.vertices, part.indices, p.baseColor, p.emission, p.metallic, p.alphaCutoff,
                         entry->second, material.doubleSided ? 1u : 0u});
    }
    const auto bytes = std::as_bytes(std::span{table});
    const dd_vulkan::UploadBuffer staging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
    auto buffer = std::make_unique<dd_vulkan::DeviceLocalBuffer>(device.handle(), physicalDevice, bytes.size(),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const dd_vulkan::BufferUpload uploads[] = {{staging.handle(), buffer->handle(), bytes.size()}};
    dd_vulkan::initializeDeviceLocalBuffers(device, {}, uploads);
    return buffer;
}
} // namespace

SurfelRayPass::SurfelRayPass(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Scene& scene)
    : device_(device.handle()), acceleration_(device, physicalDevice, scene) {
    using dd_vulkan::checkVkResult;
    const SurfelPool* pool = scene.surfelPool();
    if (!pool) return;
    geometry_ = pool->surfels.handle();
    const VkAccelerationStructureKHR tlas = acceleration_.handle();
    if (!tlas) return; // 纯透明场景没有参与 GBuffer 的圆盘。

    std::vector<VkDescriptorImageInfo> images;
    hitTable_ = uploadHitTable(device, physicalDevice, acceleration_, images);
    const auto textureCount = static_cast<std::uint32_t>(images.size());
    // 设备不支持非统一纹理索引或场景超出描述符上限时，仍保留天空查询的 0～4 号绑定。
    const std::uint32_t bindingCount = hitTable_ ? 7 : 5;
    constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {4, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, compute, nullptr},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, compute, nullptr},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureCount, compute, nullptr},
    };
    const VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = bindingCount, .pBindings = bindings};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &setInfo, nullptr, &setLayout_), "vkCreateDescriptorSetLayout(rays)");
    try {
        const VkDescriptorPoolSize sizes[] = {
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, hitTable_ ? 5u : 4u},
            {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureCount}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1, .poolSizeCount = hitTable_ ? 3u : 2u, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_), "vkCreateDescriptorPool(rays)");
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptorPool_, .descriptorSetCount = 1, .pSetLayouts = &setLayout_};
        checkVkResult(vkAllocateDescriptorSets(device_, &alloc, &set_), "vkAllocateDescriptorSets(rays)");

        // 绑定顺序与 surfel_ray.comp 一致。第 4 个绑定通过 pNext 传入场景加速结构。
        const VkDescriptorBufferInfo buffers[] = {
            {pool->aliveCount.handle(), 0, VK_WHOLE_SIZE}, {pool->alive.handle(), 0, VK_WHOLE_SIZE},
            {geometry_, 0, VK_WHOLE_SIZE}, {pool->recycleInfo.handle(), 0, VK_WHOLE_SIZE}};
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
        if (hitTable_) {
            table = {hitTable_->handle(), 0, VK_WHOLE_SIZE};
            writes[5] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 5,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &table};
            writes[6] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = 6,
                .descriptorCount = textureCount, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = images.data()};
        }
        vkUpdateDescriptorSets(device_, bindingCount, writes, 0, nullptr);

        const VkPushConstantRange frameRange{compute, 0, sizeof(Sampling)};
        const VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1, .pSetLayouts = &setLayout_, .pushConstantRangeCount = 1, .pPushConstantRanges = &frameRange};
        checkVkResult(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreatePipelineLayout(rays)");
        pipeline_ = createSurfelComputePipeline(device_, layout_, rayCode);
        if (hitTable_) bouncePipeline_ = createSurfelComputePipeline(device_, layout_, bounceCode);
    } catch (...) {
        release();
        throw;
    }
}

SurfelRayPass::~SurfelRayPass() { release(); }

void SurfelRayPass::release() noexcept {
    vkDestroyPipeline(device_, bouncePipeline_, nullptr);
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
}

bool SurfelRayPass::matches(const Scene& scene) const noexcept {
    return scene.surfelPool() && scene.surfelPool()->surfels.handle() == geometry_ && acceleration_.matches(scene);
}

void SurfelRayPass::record(VkCommandBuffer commands, const DirectionalLight* bounceLight,
                           std::uint32_t bounceCount) {
    if (!pipeline_) return;
    const bool bounce = bounceLight != nullptr;
    if (bounce && !bouncePipeline_) throw std::logic_error("Surfel bounce requires indexed material textures");
    if (!bounce) bounceCount = 0;
    if (bounceCount != sampling_.bounceCount) resetHistory();
    sampling_.bounceCount = bounceCount;
    if (bounce) {
        if (sampling_.direction != bounceLight->direction() || sampling_.color != bounceLight->color() ||
            sampling_.intensity != bounceLight->intensity()) resetHistory();
        sampling_.direction = bounceLight->direction();
        sampling_.color = bounceLight->color();
        sampling_.intensity = bounceLight->intensity();
    }
    // GridBuild 结束后读取本帧活跃圆盘。
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, bounce ? bouncePipeline_ : pipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(sampling_), &sampling_);
    constexpr auto groups = (SurfelPool::capacity + surfelGridGroupSize - 1) / surfelGridGroupSize;
    vkCmdDispatch(commands, groups, 1, 1);
    // Generate 要读取可见度或反弹光，也会写入新圆盘和回收标记。
    surfelBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    ++sampling_.traceFrame;
}

} // namespace dd_renderer
