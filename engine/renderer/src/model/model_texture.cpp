#include "dd/renderer/model_texture.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace dd_renderer {
namespace {

void transitionMipLevels(VkCommandBuffer cmd, VkImage image, std::uint32_t first, std::uint32_t count,
                         VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                         VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = srcStage, .srcAccessMask = srcAccess,
        .dstStageMask = dstStage, .dstAccessMask = dstAccess,
        .oldLayout = oldLayout, .newLayout = newLayout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image, .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = first,
                                            .levelCount = count, .layerCount = 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                               .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dep);
}

void recordPixelCopy(VkCommandBuffer cmd, VkBuffer staging, const dd_vulkan::Image& image,
                     VkPipelineStageFlags2 samplingStages) {
    constexpr auto transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    transitionMipLevels(cmd, image.handle(), 0, image.mipLevels(),
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_PIPELINE_STAGE_2_NONE, 0, transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferImageCopy copy{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {image.extent().width, image.extent().height, 1},
    };
    vkCmdCopyBufferToImage(cmd, staging, image.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    VkOffset3D srcSize{static_cast<int32_t>(image.extent().width), static_cast<int32_t>(image.extent().height), 1};
    for (std::uint32_t level = 1; level < image.mipLevels(); ++level) {
        // 上一层已经写好，现在作为 blit 源生成下一层。
        transitionMipLevels(cmd, image.handle(), level - 1, 1,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_2_TRANSFER_READ_BIT);
        const VkOffset3D dstSize{std::max(1, srcSize.x / 2), std::max(1, srcSize.y / 2), 1};
        const VkImageBlit blit{
            .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level - 1, .layerCount = 1},
            .srcOffsets = {{}, srcSize},
            .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = level, .layerCount = 1},
            .dstOffsets = {{}, dstSize},
        };
        vkCmdBlitImage(cmd, image.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       image.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        srcSize = dstSize;
    }
    // 前面的层已转为 SRC，最后一层仍在 DST；分别过渡到着色器采样布局。
    const auto last = image.mipLevels() - 1;
    if (last > 0) {
        transitionMipLevels(cmd, image.handle(), 0, last,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            transfer, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            samplingStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    transitionMipLevels(cmd, image.handle(), last, 1,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, samplingStages, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

// 材质 set 0。基础色和自发光使用同一张 sRGB 默认白图。
enum DefaultImage : std::size_t { whiteSrgb, flatNormal, whiteLinear, defaultImageCount };

struct MaterialImageSlot {
    std::uint32_t binding;
    VkFormat format;
    DefaultImage fallback;
};
constexpr std::array<MaterialImageSlot, 4> imageSlots{{
    {0, VK_FORMAT_R8G8B8A8_SRGB, whiteSrgb},   // 基础色
    {1, VK_FORMAT_R8G8B8A8_UNORM, flatNormal}, // 法线
    {2, VK_FORMAT_R8G8B8A8_UNORM, whiteLinear}, // ORM
    {4, VK_FORMAT_R8G8B8A8_SRGB, whiteSrgb},   // 自发光
}};
constexpr std::uint32_t uniformBinding = 3;

} // namespace

/// 仅在模型加载期间持有 staging 和文件索引。材质持有最终图像。
struct ModelTexture::TextureUploadBatch {
    const dd_vulkan::Device& device;
    VkPhysicalDevice physicalDevice;

    struct Copy {
        std::unique_ptr<dd_vulkan::UploadBuffer> staging;
        std::shared_ptr<dd_vulkan::Image> image;
    };
    std::vector<Copy> pending;
    std::size_t pendingBytes = 0;
    std::map<std::pair<std::filesystem::path, VkFormat>, std::shared_ptr<dd_vulkan::Image>> fileImages;

    std::shared_ptr<dd_vulkan::Image> loadImage(const TextureSource& source, VkFormat format,
                                                std::array<stbi_uc, 4> fallback);
    void submit();
};

void ModelTexture::TextureUploadBatch::submit() {
    if (pending.empty()) return;
    const auto recordTextureCopies = [this](VkCommandBuffer commands) {
        // 光栅化在片段阶段采样，Ray Query 在计算阶段采样同一套纹理。
        VkPipelineStageFlags2 samplingStages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        if (device.supportsRayQuery()) samplingStages |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        for (const auto& copy : pending) {
            recordPixelCopy(commands, copy.staging->handle(), *copy.image, samplingStages);
        }
    };
    device.submitUploadAndWait(recordTextureCopies);
    pending.clear();
    pendingBytes = 0;
}

std::shared_ptr<dd_vulkan::Image> ModelTexture::TextureUploadBatch::loadImage(
    const TextureSource& source, VkFormat format, std::array<stbi_uc, 4> fallback) {
    const bool fromFile = !source.encoded && !source.path.empty();
    const auto key = std::pair{source.path, format};
    if (fromFile) {
        const auto found = fileImages.find(key);
        if (found != fileImages.end()) return found->second;
    }
    int width = 1, height = 1;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(nullptr, stbi_image_free);
    if (source.encoded) {
        if (source.encoded->size() > std::numeric_limits<int>::max())
            throw std::runtime_error("Embedded image exceeds decoder limits");
        pixels.reset(stbi_load_from_memory(source.encoded->data(), static_cast<int>(source.encoded->size()),
                                           &width, &height, nullptr, STBI_rgb_alpha));
    } else if (!source.path.empty()) {
        pixels.reset(stbi_load(source.path.string().c_str(), &width, &height, nullptr, STBI_rgb_alpha));
    }
    if ((source.encoded || !source.path.empty()) && !pixels)
        throw std::runtime_error("Could not decode texture: " + source.path.string());
    const VkExtent2D extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    const auto levels = std::bit_width(std::max(extent.width, extent.height));
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (levels > 1) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &properties);
        constexpr auto required = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((properties.optimalTilingFeatures & required) != required)
            throw std::runtime_error("Material texture format does not support linear mipmap blits");
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    const auto bytes = std::as_bytes(std::span{pixels ? pixels.get() : fallback.data(), static_cast<std::size_t>(width) * height * 4});
    // 限制同一批的 staging 像素总量。单张超大图独占一批。
    constexpr std::size_t byteBudget = 64 * 1024 * 1024;
    constexpr std::size_t maxCopies = 32;
    if (!pending.empty() && (pending.size() >= maxCopies || pendingBytes >= byteBudget ||
                             bytes.size() > byteBudget - pendingBytes)) {
        submit();
    }
    auto image = std::make_shared<dd_vulkan::Image>(device.handle(), physicalDevice, extent, format,
        usage, VK_IMAGE_ASPECT_COLOR_BIT, 1, levels);
    auto staging = std::make_unique<dd_vulkan::UploadBuffer>(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
    pending.push_back({std::move(staging), image});
    pendingBytes += bytes.size();
    if (fromFile) fileImages.emplace(key, image);
    return image;
}

/// 同一模型的所有材质共用，最后一份材质释放时一起销毁。
struct ModelTexture::SharedResources {
    VkDevice device;
    VkSampler sampler{};
    VkDescriptorSetLayout layout{};
    VkDescriptorPool pool{};
    std::array<std::shared_ptr<dd_vulkan::Image>, defaultImageCount> defaultImages;

    SharedResources(const dd_vulkan::Device& logicalDevice, std::size_t materialCount)
        : device(logicalDevice.handle()) {
        using dd_vulkan::checkVkResult;
        if (materialCount > std::numeric_limits<std::uint32_t>::max() / imageSlots.size())
            throw std::length_error("Too many material descriptors");
        const auto maxSets = static_cast<std::uint32_t>(materialCount);
        const float anisotropy = std::min(16.0f, logicalDevice.maxSamplerAnisotropy());
        const VkSamplerCreateInfo samplerInfo{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
            .maxAnisotropy = anisotropy, .maxLod = VK_LOD_CLAMP_NONE,
        };
        checkVkResult(vkCreateSampler(device, &samplerInfo, nullptr, &sampler), "vkCreateSampler(material)");
        try {
            std::array<VkDescriptorSetLayoutBinding, imageSlots.size() + 1> bindings{};
            for (std::size_t i = 0; i < imageSlots.size(); ++i) {
                bindings[i] = {.binding = imageSlots[i].binding, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
            }
            bindings.back() = {.binding = uniformBinding, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
            const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .bindingCount = static_cast<std::uint32_t>(bindings.size()), .pBindings = bindings.data()};
            VkDescriptorSetLayout createdLayout;
            checkVkResult(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &createdLayout), "vkCreateDescriptorSetLayout(material)");
            layout = createdLayout;

            const VkDescriptorPoolSize sizes[] = {
                {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets * static_cast<std::uint32_t>(imageSlots.size())},
                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, maxSets},
            };
            const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets = maxSets, .poolSizeCount = 2, .pPoolSizes = sizes};
            checkVkResult(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool(material)");
        } catch (...) {
            vkDestroyDescriptorSetLayout(device, layout, nullptr);
            vkDestroySampler(device, sampler, nullptr);
            throw;
        }
    }

    ~SharedResources() {
        vkDestroyDescriptorPool(device, pool, nullptr);
        vkDestroyDescriptorSetLayout(device, layout, nullptr);
        vkDestroySampler(device, sampler, nullptr);
    }
};

std::vector<std::shared_ptr<ModelTexture>> ModelTexture::createForModel(
    const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, std::span<const Material> materials) {
    std::vector<std::shared_ptr<ModelTexture>> textures;
    if (materials.empty()) return textures;
    textures.reserve(materials.size());
    auto shared = std::make_shared<SharedResources>(device, materials.size());
    TextureUploadBatch uploads{device, physicalDevice};
    for (auto it = materials.begin(); it != materials.end(); ++it) {
        const auto existing = std::find(materials.begin(), it, *it);
        if (existing == it) {
            auto texture = std::shared_ptr<ModelTexture>(new ModelTexture(device, physicalDevice, *it, shared));
            texture->initializeDescriptors(uploads, *it);
            textures.push_back(std::move(texture));
        } else {
            textures.push_back(textures[existing - materials.begin()]);
        }
    }
    uploads.submit();
    return textures;
}

ModelTexture::ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Material& material)
    : ModelTexture(device, physicalDevice, material, std::make_shared<SharedResources>(device, 1)) {
    TextureUploadBatch uploads{device, physicalDevice};
    initializeDescriptors(uploads, material);
    uploads.submit();
}

ModelTexture::ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, const Material& material,
                           std::shared_ptr<SharedResources> shared)
    : shared_(std::move(shared)), materialUniforms_(device.handle(), physicalDevice, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        std::as_bytes(std::span{&material.parameters, 1})) {}

void ModelTexture::initializeDescriptors(TextureUploadBatch& uploads, const Material& material) {
    const TextureSource* sources[] = {&material.diffuse, &material.normal, &material.orm, &material.emissive};
    std::array<VkWriteDescriptorSet, imageSlots.size() + 1> writes{};
    for (std::size_t i = 0; i < imageSlots.size(); ++i) {
        const auto& slot = imageSlots[i];
        const auto& source = *sources[i];
        const bool hasTexture = source.encoded || !source.path.empty();
        auto& image = hasTexture ? images_[i] : shared_->defaultImages[slot.fallback];
        if (!image) {
            constexpr std::array<stbi_uc, 4> white{255, 255, 255, 255};
            constexpr std::array<stbi_uc, 4> normal{128, 128, 255, 255};
            image = uploads.loadImage(source, slot.format, slot.fallback == flatNormal ? normal : white);
        }
        imageInfos_[i] = {.sampler = shared_->sampler, .imageView = image->view(),
                          .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }

    const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = shared_->pool, .descriptorSetCount = 1, .pSetLayouts = &shared_->layout};
    dd_vulkan::checkVkResult(vkAllocateDescriptorSets(shared_->device, &allocation, &set_), "vkAllocateDescriptorSets(material)");
    for (std::size_t i = 0; i < imageSlots.size(); ++i) {
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = imageSlots[i].binding,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imageInfos_[i]};
    }
    const VkDescriptorBufferInfo uniformInfo{materialUniforms_.handle(), 0, sizeof(material.parameters)};
    writes.back() = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = uniformBinding,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &uniformInfo};
    vkUpdateDescriptorSets(shared_->device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

ModelTexture::~ModelTexture() = default;

VkDescriptorSetLayout ModelTexture::layout() const noexcept { return shared_->layout; }

std::array<VkDescriptorImageInfo, 3> ModelTexture::diffuseDescriptors() const noexcept {
    // 跳过法线贴图。自发光在图像数组中是第 3 号槽，对应光栅化的 binding 4。
    return {imageInfos_[0], imageInfos_[2], imageInfos_[3]};
}

} // namespace dd_renderer
