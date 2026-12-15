#include "camera_gpu_resources.h"

#include "dd/renderer/model_camera.h"
#include "dd/vulkan/check_result.h"

#include <array>
#include <span>

namespace dd_renderer {
namespace {

/// 相机 UBO 与 camera.glsl 中的 std140 布局一致。
struct CameraUniforms {
    Matrix4 V;
    Matrix4 P;
    std::array<float, 4> eye;
    Matrix4 inverseVP;
    std::array<float, 2> jitter;
    std::array<float, 2> viewportSize;
};
static_assert(offsetof(CameraUniforms, jitter) == 208 && offsetof(CameraUniforms, viewportSize) == 216);
static_assert(sizeof(CameraUniforms) == 224);
static_assert(offsetof(CameraUniforms, V) == 0 && offsetof(CameraUniforms, P) == 64);
static_assert(offsetof(CameraUniforms, eye) == 128 && offsetof(CameraUniforms, inverseVP) == 144);

} // namespace

CameraGpuResources::CameraGpuResources(VkDevice device, VkPhysicalDevice physicalDevice, std::uint32_t frameCount)
    : device_(device), frames_(frameCount) {
    using dd_vulkan::checkVkResult;
    const VkDescriptorSetLayoutBinding binding{
        .binding = 0,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &binding,
    };
    checkVkResult(vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreateDescriptorSetLayout(camera)");
    try {
        const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, frameCount};
        const VkDescriptorPoolCreateInfo poolInfo{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = frameCount,
            .poolSizeCount = 1,
            .pPoolSizes = &poolSize,
        };
        checkVkResult(vkCreateDescriptorPool(device_, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool(camera)");
        const VkDescriptorSetAllocateInfo alloc{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &layout_,
        };
        const CameraUniforms initial{};
        for (auto& frame : frames_) {
            frame.buffer = std::make_unique<dd_vulkan::UploadBuffer>(device_, physicalDevice,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, std::as_bytes(std::span{&initial, 1}));
            checkVkResult(vkAllocateDescriptorSets(device_, &alloc, &frame.set), "vkAllocateDescriptorSets(camera)");
            const VkDescriptorBufferInfo buffer{
                .buffer = frame.buffer->handle(), .offset = 0, .range = sizeof(CameraUniforms),
            };
            const VkWriteDescriptorSet write{
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = frame.set,
                .dstBinding = binding.binding,
                .descriptorCount = 1,
                .descriptorType = binding.descriptorType,
                .pBufferInfo = &buffer,
            };
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }
    } catch (...) {
        release();
        throw;
    }
}

CameraGpuResources::~CameraGpuResources() {
    release();
}

void CameraGpuResources::release() noexcept {
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyDescriptorSetLayout(device_, layout_, nullptr);
}

CameraBindings CameraGpuResources::update(std::size_t frameIndex, const CameraView& view,
                                          VkExtent2D extent, glm::vec2 jitterNdc) {
    const CameraUniforms uniforms{
        .V = view.view,
        .P = view.projection,
        .eye = {view.position.x, view.position.y, view.position.z, 1},
        .inverseVP = view.inverseViewProjection,
        .jitter = {jitterNdc.x, jitterNdc.y},
        .viewportSize = {static_cast<float>(extent.width), static_cast<float>(extent.height)},
    };
    auto& frame = frames_[frameIndex];
    frame.buffer->write(std::as_bytes(std::span{&uniforms, 1}));
    return {layout_, frame.set};
}

} // namespace dd_renderer
