#pragma once

#include "dd/renderer/frame_bindings.h"
#include "environment_map.h"
#include "dd/vulkan/upload_buffer.h"

#include <cstdint>
#include <vector>

namespace dd_renderer {

class Scene;

/// 反弹、延迟和透明 Pass 共用同一份场景光照描述。每个在途帧独占局部光 UBO。
class LightGpuResources {
public:
    LightGpuResources(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                      std::uint32_t frameCount, const std::filesystem::path& environment);
    ~LightGpuResources();
    LightGpuResources(const LightGpuResources&) = delete;
    LightGpuResources& operator=(const LightGpuResources&) = delete;

    [[nodiscard]] const auto& environmentPath() const noexcept { return environment_.path(); }
    [[nodiscard]] LightBindings update(std::size_t frameIndex, const Scene& scene, bool localLightsEnabled,
                                       float environmentIntensity, VkAccelerationStructureKHR tlas);

private:
    void release() noexcept;
    struct Frame {
        VkDescriptorSet set{};
        std::unique_ptr<dd_vulkan::UploadBuffer> lights;
        std::uint64_t revision{};
    };
    VkDevice device_;
    EnvironmentMap environment_;
    std::vector<Frame> frames_;
    VkDescriptorSetLayout layout_{};
    VkDescriptorPool pool_{};
};

} // namespace dd_renderer
