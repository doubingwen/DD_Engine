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
#include <stdexcept>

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

void submitPixelCopy(const dd_vulkan::Device& device, VkCommandBuffer cmd, VkBuffer staging,
                     const dd_vulkan::Image& image) {
    using dd_vulkan::checkVkResult;
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    checkVkResult(vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer(texture)");
    constexpr auto transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    constexpr auto shader = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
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
                            shader, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    transitionMipLevels(cmd, image.handle(), last, 1,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        transfer, VK_ACCESS_2_TRANSFER_WRITE_BIT, shader, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    checkVkResult(vkEndCommandBuffer(cmd), "vkEndCommandBuffer(texture)");
    const VkCommandBufferSubmitInfo commands{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cmd};
    const VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .commandBufferInfoCount = 1, .pCommandBufferInfos = &commands};
    checkVkResult(vkQueueSubmit2(device.graphicsQueue(), 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2(texture)");
    checkVkResult(vkQueueWaitIdle(device.graphicsQueue()), "vkQueueWaitIdle(texture)");
}

// 上传发生在模型构造时。提交完成后即可释放临时命令池及其中的命令缓冲。
void uploadPixels(const dd_vulkan::Device& device, VkBuffer staging, const dd_vulkan::Image& image) {
    using dd_vulkan::checkVkResult;
    const VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = device.graphicsQueueFamilyIndex(),
    };
    VkCommandPool pool;
    checkVkResult(vkCreateCommandPool(device.handle(), &poolInfo, nullptr, &pool), "vkCreateCommandPool(texture)");
    try {
        const VkCommandBufferAllocateInfo allocation{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        VkCommandBuffer commands;
        checkVkResult(vkAllocateCommandBuffers(device.handle(), &allocation, &commands), "vkAllocateCommandBuffers(texture)");
        submitPixelCopy(device, commands, staging, image);
    } catch (...) {
        vkDestroyCommandPool(device.handle(), pool, nullptr);
        throw;
    }
    vkDestroyCommandPool(device.handle(), pool, nullptr);
}

std::unique_ptr<dd_vulkan::Image> loadImage(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                                            const TextureSource& source, VkFormat format,
                                            std::array<stbi_uc, 4> fallback = {255, 255, 255, 255}) {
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
    auto image = std::make_unique<dd_vulkan::Image>(device.handle(), physicalDevice, extent, format,
        usage, VK_IMAGE_ASPECT_COLOR_BIT, 1, levels);

    const auto bytes = std::as_bytes(std::span{pixels ? pixels.get() : fallback.data(), static_cast<std::size_t>(width) * height * 4});
    //将数据放buffer缓冲中
    dd_vulkan::UploadBuffer staging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
	//改布局，并且将buffer数据拷贝到image中，GPU端的image现在有数据了
    uploadPixels(device, staging.handle(), *image);
    return image;
}

} // namespace

ModelTexture::ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                           const Material& material)
    : device_(device.handle()), materialUniforms_(device_, physicalDevice, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        std::as_bytes(std::span{&material.parameters, 1})) {
    using dd_vulkan::checkVkResult;
    images_[0] = loadImage(device, physicalDevice, material.diffuse, VK_FORMAT_R8G8B8A8_SRGB);
    images_[1] = loadImage(device, physicalDevice, material.normal, VK_FORMAT_R8G8B8A8_UNORM, {128, 128, 255, 255});
    images_[2] = loadImage(device, physicalDevice, material.orm, VK_FORMAT_R8G8B8A8_UNORM);
    images_[3] = loadImage(device, physicalDevice, material.emissive, VK_FORMAT_R8G8B8A8_SRGB);

    try {
        const float anisotropy = std::min(16.0f, device.maxSamplerAnisotropy());
        const VkSamplerCreateInfo samplerInfo{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE,
            .maxAnisotropy = anisotropy,
            .maxLod = VK_LOD_CLAMP_NONE,
        };
        checkVkResult(vkCreateSampler(device_, &samplerInfo, nullptr, &sampler_), "vkCreateSampler");
        // 材质 set 0：binding 0 基础色、1 法线、2 ORM、3 材质参数、4 自发光。
        constexpr std::array<std::uint32_t, 4> imageBindings{0, 1, 2, 4};
        constexpr std::uint32_t uniformBinding = 3;
        constexpr std::uint32_t imageCount = imageBindings.size();
        std::array<VkDescriptorSetLayoutBinding, imageCount + 1> bindings{};
        for (std::uint32_t i = 0; i < imageCount; ++i) {
            bindings[i] = {.binding = imageBindings[i], .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        }
        bindings[imageCount] = {.binding = uniformBinding, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()), .pBindings = bindings.data()};
        checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreateDescriptorSetLayout");
      
        const VkDescriptorPoolSize poolSizes[] = {
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, imageCount},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
        };
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = poolSizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool");
        const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = 1, .pSetLayouts = &layout_};
        checkVkResult(vkAllocateDescriptorSets(device_, &allocation, &set_), "vkAllocateDescriptorSets");
       
        for (std::uint32_t i = 0; i < images_.size(); ++i) {
            const VkDescriptorImageInfo imageInfo{.sampler = sampler_, .imageView = images_[i]->view(),
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = imageBindings[i],
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imageInfo};
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }
        const VkDescriptorBufferInfo bufferInfo{materialUniforms_.handle(), 0, sizeof(material.parameters)};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_,
            .dstBinding = uniformBinding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pBufferInfo = &bufferInfo};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    } catch (...) {
        release();
        throw;
    }
}

ModelTexture::~ModelTexture() { release(); }

void ModelTexture::release() noexcept {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
    vkDestroySampler(device_, sampler_, nullptr);
}

} // namespace dd_renderer
