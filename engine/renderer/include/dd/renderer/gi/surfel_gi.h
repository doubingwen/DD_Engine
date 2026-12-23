#pragma once

#include "dd/renderer/frame_bindings.h"
#include "dd/renderer/scene_ray_tracing.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace dd_renderer {

class SurfelPool;
class SurfelUpdatePass;
class SurfelGridBuildPass;
class SurfelRayPass;
class SurfelIntegratePass;
class SurfelGenerationPass;
class SurfelVisualizationPass;

/// Off 表示显示主画面，间接光仍参与延迟光照。
enum class SurfelView { Off, Id, SkyVisibility, GatheredSky, DiffuseBounce };

/// 仅调试视图需要，调用方将目标转换到 COLOR_ATTACHMENT_OPTIMAL。
struct SurfelDebugTarget {
    VkImageView view{};
    VkFormat format{};
};

struct SurfelGIResult {
    // 半分辨率 RGBA16F，布局 GENERAL。借用到此帧槽下次复用，空句柄表示本帧无间接光。
    VkImageView indirectDiffuse{};
    // 调试图已经画到目标时，跳过主画面的光照、透明和 TAA。
    bool debugDrawn = false;
};

/// 负责圆盘更新、空间网格、射线追踪、光照整合、屏幕插值和调试显示。
/// 圆盘池由 Scene 持有。设备、场景和共享光追资源的生命周期须覆盖本对象。
class SurfelGI {
public:
    SurfelGI(SceneRayTracing& rayTracing, std::uint32_t frameCount);
    ~SurfelGI();
    SurfelGI(const SurfelGI&) = delete;
    SurfelGI& operator=(const SurfelGI&) = delete;

    /// GBuffer 就绪后每帧调用一次。调用方已等待本帧槽空闲，负责提交这个命令缓冲。
    /// 首次创建或重建光追资源时会同步上传。相机和灯光描述集布局须跨帧兼容。
    /// depth / normals 分别处于 DEPTH_STENCIL_READ_ONLY_OPTIMAL 和 SHADER_READ_ONLY_OPTIMAL。
    [[nodiscard]] SurfelGIResult record(VkCommandBuffer commands, std::size_t frameIndex,
                                        const SurfaceBindings& surface, const CameraBindings& camera,
                                        const LightBindings& lights, SurfelDebugTarget debugTarget = {});

    static constexpr std::uint32_t regularDiffuseBounces = 3;
    static constexpr std::uint32_t maxDiffuseBounces = 6;
    static_assert(regularDiffuseBounces <= maxDiffuseBounces);

    // 设置返回 true 时，主渲染器还需清除 TAA 历史。圆盘光照历史在 GI 内部处理。
    bool setView(SurfelView view) noexcept;
    bool setDiffuseBounceCount(std::uint32_t count) noexcept;
    bool setBounceCacheEnabled(bool enabled) noexcept;
    bool setRussianRouletteEnabled(bool enabled) noexcept;
    bool setRayGuidingEnabled(bool enabled) noexcept;
    bool setSharingEnabled(bool enabled) noexcept;
    [[nodiscard]] SurfelView view() const noexcept { return view_; }
    [[nodiscard]] std::uint32_t diffuseBounceCount() const noexcept { return diffuseBounceCount_; }
    [[nodiscard]] bool bounceCacheEnabled() const noexcept;
    [[nodiscard]] bool russianRouletteEnabled() const noexcept;
    [[nodiscard]] bool rayGuidingEnabled() const noexcept;
    [[nodiscard]] bool sharingEnabled() const noexcept { return sharingEnabled_; }

private:
    void preparePasses(VkDescriptorSetLayout cameraLayout);
    bool prepareRayPass(const SurfelPool& pool, VkDescriptorSetLayout cameraLayout,
                        VkDescriptorSetLayout lightLayout);

    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    const Scene& scene_;
    SceneRayTracing& rayTracing_;
    std::uint32_t frameCount_;
    std::uint64_t geometryRevision_ = 0;
    std::unique_ptr<SurfelUpdatePass> updatePass_;
    std::unique_ptr<SurfelGridBuildPass> gridBuildPass_;
    std::unique_ptr<SurfelRayPass> rayPass_;
    std::unique_ptr<SurfelIntegratePass> integratePass_;
    std::unique_ptr<SurfelGenerationPass> generationPass_;
    std::unique_ptr<SurfelVisualizationPass> visualizationPass_;

    SurfelView view_ = SurfelView::Off;
    std::uint32_t diffuseBounceCount_ = maxDiffuseBounces;
    bool bounceCacheEnabled_ = true;
    bool russianRouletteEnabled_ = true;
    bool rayGuidingEnabled_ = false;
    bool sharingEnabled_ = true;
};

} // namespace dd_renderer
