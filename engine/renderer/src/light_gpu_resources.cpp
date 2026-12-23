#include "light_gpu_resources.h"

#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/device.h"

#include <cmath>
#include <glm/vec4.hpp>

namespace dd_renderer {
namespace {

// 与 local_lights.glsl 的 std140 对齐，角度余弦只在 CPU 端转换一次。
struct LocalLightGpu {
    glm::vec4 positionRange;
    glm::vec4 colorIntensity;
    glm::vec4 directionOuter;
    glm::vec4 innerCone;
};
struct LocalLightUniforms {
    std::uint32_t count{};
    alignas(16) LocalLightGpu lights[Scene::maxLocalLights]{};
};
static_assert(sizeof(LocalLightGpu) == 64 && offsetof(LocalLightUniforms, lights) == 16);
static_assert(sizeof(LocalLightUniforms) == 16 + 128 * 64);

} // namespace

LightGpuResources::LightGpuResources(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                                     std::uint32_t frameCount, const std::filesystem::path& environment)
    : device_(device.handle()), environment_(device, physicalDevice, environment), frames_(frameCount) {
    using dd_vulkan::checkVkResult;
    constexpr auto stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stages, nullptr},
        {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, stages, nullptr},
        {2, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    const std::uint32_t count = device.supportsRayQuery() ? 3u : 2u;
    const VkDescriptorSetLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = count, .pBindings = bindings};
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreateDescriptorSetLayout(lights)");
    try {
        const VkDescriptorPoolSize sizes[] = {
            {bindings[0].descriptorType, frameCount}, {bindings[1].descriptorType, frameCount},
            {bindings[2].descriptorType, frameCount}};
        const VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount, .poolSizeCount = count, .pPoolSizes = sizes};
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool(lights)");
        const VkDescriptorSetAllocateInfo alloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_, .descriptorSetCount = 1, .pSetLayouts = &layout_};
        const LocalLightUniforms empty{};
        const auto sky = environment_.descriptor();
        for (auto& frame : frames_) {
            frame.lights = std::make_unique<dd_vulkan::UploadBuffer>(device_, physicalDevice,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, std::as_bytes(std::span{&empty, 1}));
            checkVkResult(vkAllocateDescriptorSets(device_, &alloc, &frame.set), "vkAllocateDescriptorSets(lights)");
            const VkDescriptorBufferInfo buffer{frame.lights->handle(), 0, sizeof(LocalLightUniforms)};
            const VkWriteDescriptorSet writes[] = {
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = frame.set, .dstBinding = 0,
                 .descriptorCount = 1, .descriptorType = bindings[0].descriptorType, .pImageInfo = &sky},
                {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = frame.set, .dstBinding = 1,
                 .descriptorCount = 1, .descriptorType = bindings[1].descriptorType, .pBufferInfo = &buffer},
            };
            vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
        }
    } catch (...) {
        release();
        throw;
    }
}

LightGpuResources::~LightGpuResources() { release(); }

void LightGpuResources::release() noexcept {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
}

LightBindings LightGpuResources::update(std::size_t frameIndex, const Scene& scene, bool localLightsEnabled,
                                        float environmentIntensity, VkAccelerationStructureKHR tlas) {
    auto& frame = frames_.at(frameIndex);
    // 此帧槽已等待 fence。版本 0 对应空灯表，静态场景无需每帧重传。
    const auto revision = localLightsEnabled ? scene.localLightRevision() : 0;
    if (frame.revision != revision) {
        LocalLightUniforms data{};
        if (localLightsEnabled) {
            for (const auto& lamp : scene.localLights()) {
                if (lamp.intensity == 0.0f || lamp.color == glm::vec3(0.0f)) continue;
                const float outer = lamp.outerConeAngle > 0.0f ? std::cos(lamp.outerConeAngle) : -1.0f;
                data.lights[data.count++] = {
                    {lamp.position, lamp.range}, {lamp.color, lamp.intensity},
                    {lamp.direction, outer}, {std::cos(lamp.innerConeAngle), 0, 0, 0}};
            }
        }
        frame.lights->write(std::as_bytes(std::span{&data, 1}));
        frame.revision = revision;
    }
    // 没有可追踪表面时，片段着色器使用不访问 binding 2 的版本。
    if (tlas) {
        const VkWriteDescriptorSetAccelerationStructureKHR acceleration{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .accelerationStructureCount = 1, .pAccelerationStructures = &tlas};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &acceleration,
            .dstSet = frame.set, .dstBinding = 2, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    return {layout_, frame.set, environmentIntensity, tlas != VK_NULL_HANDLE};
}

} // namespace dd_renderer
