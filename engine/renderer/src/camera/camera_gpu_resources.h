#pragma once

#include "dd/vulkan/upload_buffer.h"

#include <glm/vec2.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

struct CameraView;

struct CameraBindings {
    VkDescriptorSetLayout layout;
    VkDescriptorSet set;
};

/// 管理几何和光照 Pass 共享的相机 UBO 和描述符，每个在途帧各用一套。
class CameraGpuResources {
public:
    CameraGpuResources(VkDevice device, VkPhysicalDevice physicalDevice, std::uint32_t frameCount);
    ~CameraGpuResources();

    CameraGpuResources(const CameraGpuResources&) = delete;
    CameraGpuResources& operator=(const CameraGpuResources&) = delete;

    // 调用方等到该帧槽空闲后再更新。返回的描述集指向刚写入的 UBO。
    [[nodiscard]] CameraBindings update(std::size_t frameIndex, const CameraView& view,
                                        VkExtent2D extent, glm::vec2 jitterNdc);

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
