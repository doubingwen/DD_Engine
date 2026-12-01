#pragma once

#include <cstdint>

namespace dd_vulkan {

/// 保存 Vulkan 加载器支持的实例 API 版本号，包括主版本、次版本和补丁号。
struct LoaderVersion {
    std::uint32_t major;
    std::uint32_t minor;
    std::uint32_t patch;
};

[[nodiscard]] LoaderVersion queryLoaderVersion();

} // namespace dd_vulkan
