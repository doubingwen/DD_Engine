#pragma once

#include "dd/vulkan/image.h"

#include <filesystem>
#include <memory>

namespace dd_vulkan { class Device; }

namespace dd_renderer {

/// 持有天空背景和 Surfel 漫反射共用的线性 HDR 环境图与采样器。
class EnvironmentMap {
public:
    EnvironmentMap(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                   const std::filesystem::path& path);
    ~EnvironmentMap();
    EnvironmentMap(const EnvironmentMap&) = delete;
    EnvironmentMap& operator=(const EnvironmentMap&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] VkDescriptorImageInfo descriptor() const noexcept;

private:
    VkDevice device_;
    std::filesystem::path path_;
    std::unique_ptr<dd_vulkan::Image> image_;
    VkSampler sampler_{};
};

} // namespace dd_renderer
