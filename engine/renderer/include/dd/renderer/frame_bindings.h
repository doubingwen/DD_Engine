#pragma once

#include <vulkan/vulkan.h>

namespace dd_renderer {

/// 本帧相机 UBO，对应 shaders/camera.glsl。
struct CameraBindings {
    VkDescriptorSetLayout layout;
    VkDescriptorSet set;
};

/// 环境图、局部光源和可选的局部光阴影。由光照和 GI 共用。
struct LightBindings {
    VkDescriptorSetLayout layout;
    VkDescriptorSet set;
    float environmentIntensity;
    bool localShadows;
    bool lightingChanged = false; // 灯表、环境图或环境强度变化时使漫反射历史失效。
};

/// 借用 GBuffer 的两个只读视图。法线格式见 geometry.frag 的 worldNormals。
struct SurfaceBindings {
    VkExtent2D extent;
    VkImageView depth;
    VkImageView normals;
};

} // namespace dd_renderer
