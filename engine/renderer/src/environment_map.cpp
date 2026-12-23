#include "environment_map.h"

#include "dd/vulkan/check_result.h"
#include "dd/vulkan/device.h"
#include "dd/vulkan/upload_buffer.h"

#include <glm/gtc/packing.hpp>
#include <stb_image.h>

#include <cstdint>
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace dd_renderer {
namespace {

// 从内存解码以支持 Windows 宽字符路径。保留线性亮度，不做 sRGB 转换或色调映射。
std::vector<std::uint64_t> loadPanorama(const std::filesystem::path& path, VkExtent2D& extent) {
    // 没指定环境图时，仍需给使用 sampler2D 的管线绑定有效描述符。
    if (path.empty()) {
        extent = {1, 1};
        return {0};
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size <= 0 || size > std::numeric_limits<int>::max())
        throw std::runtime_error("Cannot read HDR environment: " + path.string());
    std::vector<stbi_uc> data(static_cast<std::size_t>(size));
    file.seekg(0);
    const int bytes = static_cast<int>(size);
    if (!file.read(reinterpret_cast<char*>(data.data()), bytes) || !stbi_is_hdr_from_memory(data.data(), bytes))
        throw std::runtime_error("Expected a Radiance .hdr environment: " + path.string());
    int width = 0, height = 0;
    std::unique_ptr<float, decltype(&stbi_image_free)> rgb(
        stbi_loadf_from_memory(data.data(), bytes, &width, &height, nullptr, STBI_rgb), stbi_image_free);
    if (!rgb || height <= 0 || width != 2 * height)
        throw std::runtime_error("Expected a 2:1 HDR panorama: " + path.string());
    extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    std::vector<std::uint64_t> pixels(static_cast<std::size_t>(width) * height);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const auto* color = rgb.get() + 3 * i;
        const glm::vec4 linear(color[0], color[1], color[2], 1.0f);
        pixels[i] = glm::packHalf4x16(glm::clamp(linear, 0.0f, 65504.0f));
    }
    return pixels;
}

} // namespace

EnvironmentMap::EnvironmentMap(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                               const std::filesystem::path& path)
    : device_(device.handle()), path_(path) {
    using dd_vulkan::checkVkResult;
    VkExtent2D extent{};
    const auto pixels = loadPanorama(path_, extent);
    const dd_vulkan::UploadBuffer staging(device_, physicalDevice, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                           std::as_bytes(std::span{pixels}));
    image_ = std::make_unique<dd_vulkan::Image>(device_, physicalDevice, extent, VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    VkPipelineStageFlags2 stages = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    if (device.supportsRayMaterialTextures()) stages |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    const auto upload = [&](VkCommandBuffer commands) {
        image_->recordPixelCopy(commands, staging.handle(), stages);
    };
    device.submitUploadAndWait(upload);

    // 经度首尾相接，纬度到达天顶或地底后不能绕回另一极。
    const VkSamplerCreateInfo samplerInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    checkVkResult(vkCreateSampler(device_, &samplerInfo, nullptr, &sampler_), "vkCreateSampler(environment)");
}

EnvironmentMap::~EnvironmentMap() {
    vkDestroySampler(device_, sampler_, nullptr);
}

VkDescriptorImageInfo EnvironmentMap::descriptor() const noexcept {
    return {sampler_, image_->view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
}

} // namespace dd_renderer
