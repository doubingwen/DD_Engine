#include "dd/renderer/model_texture.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/upload_buffer.h"

#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <cstdint>
#include <span>
#include <stdexcept>

namespace dd_renderer {
namespace {

void submitPixelCopy(const dd_vulkan::Device& device, VkCommandBuffer cmd, VkBuffer staging,
                  const dd_vulkan::Image& image) {
    using dd_vulkan::checkVkResult;
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    checkVkResult(vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer(texture)");
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image.handle(), .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                               .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
	//改layout布局，告诉GPU这个image要被拷贝数据了
    vkCmdPipelineBarrier2(cmd, &dep);
    const VkBufferImageCopy copy{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {image.extent().width, image.extent().height, 1},
    };
    vkCmdCopyBufferToImage(cmd, staging, image.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
	//改layout布局，告诉GPU这个image要被shader采样了
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(cmd, &dep);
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
                                            const std::filesystem::path& file, VkFormat format) {
    int width{}, height{};
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load(file.string().c_str(), &width, &height, nullptr, STBI_rgb_alpha), stbi_image_free);
    if (!pixels) throw std::runtime_error("Could not decode PNG " + file.string());
    const VkExtent2D extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
	// 创建 GPU 图像，imageview，资源空壳里面还没拷贝数据。
    auto image = std::make_unique<dd_vulkan::Image>(device.handle(), physicalDevice, extent, format,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);

    const auto bytes = std::as_bytes(std::span{pixels.get(), static_cast<std::size_t>(width) * height * 4});
    //将数据放buffer缓冲中
    dd_vulkan::UploadBuffer staging(device.handle(), physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, bytes);
	//改布局，并且将buffer数据拷贝到image中，GPU端的image现在有数据了
    uploadPixels(device, staging.handle(), *image);
    return image;
}

} // namespace

ModelTexture::ModelTexture(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                           const Material& material) : device_(device.handle()) {
    using dd_vulkan::checkVkResult;
    images_[0] = loadImage(device, physicalDevice, material.diffuseTexturePath, VK_FORMAT_R8G8B8A8_SRGB);
    images_[1] = loadImage(device, physicalDevice, material.normalTexturePath, VK_FORMAT_R8G8B8A8_UNORM);
    images_[2] = loadImage(device, physicalDevice, material.ormTexturePath, VK_FORMAT_R8G8B8A8_UNORM);

    try {
        const VkSamplerCreateInfo samplerInfo{
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST, .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        };
        checkVkResult(vkCreateSampler(device_, &samplerInfo, nullptr, &sampler_), "vkCreateSampler");
        // 材质 set 0：binding 0 基础色、1 切线空间法线、2 ORM。
        std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
        for (std::uint32_t i = 0; i < bindings.size(); ++i) {
            bindings[i] = {.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        }
        const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()), .pBindings = bindings.data()};
        checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreateDescriptorSetLayout");
      
        const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, layoutInfo.bindingCount};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &poolSize};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool");
        const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = 1, .pSetLayouts = &layout_};
        checkVkResult(vkAllocateDescriptorSets(device_, &allocation, &set_), "vkAllocateDescriptorSets");
       
        for (std::uint32_t i = 0; i < images_.size(); ++i) {
            const VkDescriptorImageInfo imageInfo{.sampler = sampler_, .imageView = images_[i]->view(),
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set_, .dstBinding = i,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &imageInfo};
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }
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
