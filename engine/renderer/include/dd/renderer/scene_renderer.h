#pragma once

#include "dd/vulkan/swapchain.h"

#include "dd/renderer/gi/surfel_gi.h"
#include "dd/renderer/scene.h"
#include "dd/renderer/scene_ray_tracing.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

class CameraGpuResources;
class LightGpuResources;
class GeometryPass;
class LightingPass;
class TransparentPass;
class ShadowPass;
class TAAPass;

/// Sandbox 主循环通过 SceneRenderer 绘制整个场景。它管理交换链、帧同步和各个渲染 Pass。
class SceneRenderer {
public:
    // 场景和设备都由调用方持有，生命周期须覆盖渲染器。
    SceneRenderer(const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Scene& scene);
    ~SceneRenderer();

    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    /// 获取交换链图像，录制并提交本帧命令。呈现请求被接受时返回 true。
    [[nodiscard]] bool draw(VkExtent2D windowExtent);

    void setTaaEnabled(bool enabled) noexcept;
    /// 同时控制天空背景和 Surfel 射线离开场景时收到的环境光。
    void setEnvironmentEnabled(bool enabled) noexcept;
    [[nodiscard]] bool environmentEnabled() const noexcept;
    /// 直接光和反弹光同时开关点光源与聚光灯，不改变太阳、天空和材质自发光。
    void setLocalLightsEnabled(bool enabled) noexcept { localLightsEnabled_ = enabled; }
    [[nodiscard]] bool localLightsEnabled() const noexcept { return localLightsEnabled_ && !scene_.localLights().empty(); }
    /// 第 3 跳之前用轮盘赌决定是否提前查缓存，第 3 跳起每次命中都尝试查缓存。
    static constexpr std::uint32_t regularDiffuseBounces = SurfelGI::regularDiffuseBounces;
    static constexpr std::uint32_t maxDiffuseBounces = SurfelGI::maxDiffuseBounces;
    void setDiffuseBounceCount(std::uint32_t count) noexcept;
    [[nodiscard]] std::uint32_t diffuseBounceCount() const noexcept { return surfelGI_.diffuseBounceCount(); }
    /// 主画面和 B 视图共用。关闭缓存后仍可独立使用俄罗斯轮盘赌。
    void setBounceCacheEnabled(bool enabled) noexcept;
    [[nodiscard]] bool bounceCacheEnabled() const noexcept { return surfelGI_.bounceCacheEnabled(); }
    /// 轮盘赌通过时按存活概率补偿路径权重，跳过本次缓存查询。
    void setRussianRouletteEnabled(bool enabled) noexcept;
    [[nodiscard]] bool russianRouletteEnabled() const noexcept { return surfelGI_.russianRouletteEnabled(); }
    /// 主画面和 B 视图共用。通过上一帧的方向亮度引导第一段漫反射射线。
    void setSurfelRayGuidingEnabled(bool enabled) noexcept;
    [[nodiscard]] bool surfelRayGuidingEnabled() const noexcept { return surfelGI_.rayGuidingEnabled(); }
    /// 主画面和 B 视图共用。关闭空间共享后，仍然对每个圆盘独立进行 MSME 时间滤波。
    void setSurfelSharingEnabled(bool enabled) noexcept;
    [[nodiscard]] bool surfelSharingEnabled() const noexcept { return surfelGI_.sharingEnabled(); }
    /// 有圆盘池时可切换到圆盘视图。保留正常渲染的 TAA 开关和池中已有的圆盘。
    void setSurfelView(SurfelView view) noexcept;
    [[nodiscard]] SurfelView surfelView() const noexcept { return surfelGI_.view(); }
    void setSurfelVisualizationEnabled(bool enabled) noexcept {
        setSurfelView(enabled ? SurfelView::Id : SurfelView::Off);
    }
    /// 切镜后调用，使下一帧只采用当前画面。
    void resetTemporalHistory() noexcept;

private:
    /// 每个帧槽独占命令缓冲和同步对象，提交完成后才复用。
    struct FrameResources {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkFence submissionFinished = VK_NULL_HANDLE;
    };

    // 先绘制阴影和 GBuffer，再计算 Surfel 间接光，由延迟光照、前向透明和 TAA 合成主画面。
    void recordCommands(std::size_t frameIndex, const dd_vulkan::SwapchainImage& image,
                        VkExtent2D extent, VkFormat colorFormat);
    void releaseFrameResources() noexcept;

    static constexpr std::uint32_t frameCount = 2;
    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    VkSurfaceKHR surface_;
    const Scene& scene_;
    SceneRayTracing rayTracing_;
    std::unique_ptr<LightGpuResources> lightResources_;
    bool localLightsEnabled_ = true;
    std::uint64_t lastLocalLightRevision_ = 0;
    bool environmentEnabled_ = true;
    float lastEnvironmentIntensity_ = 0.0f;
    std::unique_ptr<CameraGpuResources> cameraResources_;
    std::unique_ptr<ShadowPass> shadowPass_;
    std::unique_ptr<GeometryPass> geometryPass_;
    SurfelGI surfelGI_;
    std::unique_ptr<LightingPass> lightingPass_;
    std::unique_ptr<TransparentPass> transparentPass_;
    std::unique_ptr<dd_vulkan::Swapchain> swapchain_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::array<FrameResources, frameCount> frames_{};
    std::size_t frameIndex_ = 0;
    std::unique_ptr<TAAPass> taaPass_;
    // Scene 只追加物体，下标能稳定对应到上一次成功提交的物体变换。
    std::vector<Matrix4> previousMVP_;
    std::vector<Matrix4> currentMVP_;
    unsigned jitterIndex_ = 0;
    bool historyValid_ = false;
    bool taaEnabled_ = true;
};

} // namespace dd_renderer
