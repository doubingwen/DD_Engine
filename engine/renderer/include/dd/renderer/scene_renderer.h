#pragma once

#include "dd/vulkan/swapchain.h"

#include "dd/renderer/scene.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace dd_renderer {

class CameraGpuResources;
class GeometryPass;
class SurfelGenerationPass;
class SurfelGridBuildPass;
class SurfelRayPass;
class SurfelUpdatePass;
class SurfelVisualizationPass;
class LightingPass;
class TransparentPass;
class ShadowPass;
class TAAPass;

enum class SurfelView { Off, Id, SkyVisibility, GatheredSky, DiffuseBounce };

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
    /// 每条 Surfel 路径的漫反射上限。主画面和 B 视图使用同一设置。
    static constexpr std::uint32_t maxDiffuseBounces = 3;
    void setDiffuseBounceCount(std::uint32_t count) noexcept;
    [[nodiscard]] std::uint32_t diffuseBounceCount() const noexcept { return diffuseBounceCount_; }
    /// 有圆盘池时可切换到圆盘视图。保留正常渲染的 TAA 开关和池中已有的圆盘。
    void setSurfelView(SurfelView view) noexcept;
    [[nodiscard]] SurfelView surfelView() const noexcept { return surfelView_; }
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

    const dd_vulkan::Device& device_;
    VkPhysicalDevice physicalDevice_;
    VkSurfaceKHR surface_;
    const Scene& scene_;
    std::unique_ptr<CameraGpuResources> cameraResources_;
    std::unique_ptr<ShadowPass> shadowPass_;
    std::unique_ptr<GeometryPass> geometryPass_;
    std::unique_ptr<SurfelUpdatePass> surfelUpdatePass_;
    std::unique_ptr<SurfelGenerationPass> surfelGenerationPass_;
    std::unique_ptr<SurfelGridBuildPass> surfelGridBuildPass_;
    std::unique_ptr<SurfelRayPass> surfelRayPass_;
    std::unique_ptr<SurfelVisualizationPass> surfelVisualizationPass_;
    std::unique_ptr<LightingPass> lightingPass_;
    std::unique_ptr<TransparentPass> transparentPass_;
    std::unique_ptr<dd_vulkan::Swapchain> swapchain_;
    VkExtent2D windowExtent_{};
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::array<FrameResources, 2> frames_{};
    std::size_t frameIndex_ = 0;
    std::unique_ptr<TAAPass> taaPass_;
    // Scene 只追加物体，下标能稳定对应到上一次成功提交的物体变换。
    std::vector<Matrix4> previousMVP_;
    std::vector<Matrix4> currentMVP_;
    unsigned jitterIndex_ = 0;
    bool historyValid_ = false;
    bool taaEnabled_ = true;
    std::uint32_t diffuseBounceCount_ = maxDiffuseBounces;
    SurfelView surfelView_ = SurfelView::Off;
};

} // namespace dd_renderer
