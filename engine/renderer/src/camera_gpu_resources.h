#pragma once

#include "dd/vulkan/upload_buffer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

class ModelCamera;

/// 管理顶点着色器读取 V、P 矩阵所需的 UBO 和描述符，每个在途帧各用一套。
class CameraGpuResources {
public:
    CameraGpuResources(VkDevice device, VkPhysicalDevice physicalDevice, std::uint32_t frameCount);
    ~CameraGpuResources();

    CameraGpuResources(const CameraGpuResources&) = delete;
    CameraGpuResources& operator=(const CameraGpuResources&) = delete;

    [[nodiscard]] VkDescriptorSetLayout layout() const noexcept;
    // 调用方等到该帧槽空闲后再更新。返回的 set 指向刚写入的 UBO。
    [[nodiscard]] VkDescriptorSet update(std::size_t frameIndex, const ModelCamera& camera, float aspect);

private:
    /// 一组配对的帧资源，set 的 binding 0 始终指向这个 buffer。
    struct Frame {
        std::unique_ptr<dd_vulkan::UploadBuffer> buffer;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };

    void release() noexcept;

    VkDevice device_;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    std::vector<Frame> frames_;
};

} // namespace dd_renderer
