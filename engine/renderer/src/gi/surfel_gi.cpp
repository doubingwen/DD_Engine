#include "dd/renderer/gi/surfel_gi.h"

#include "dd/renderer/scene.h"
#include "dd/vulkan/check_result.h"
#include "dd/vulkan/device.h"
#include "surfel_generation_pass.h"
#include "surfel_grid_build_pass.h"
#include "surfel_integrate_pass.h"
#include "surfel_ray_pass.h"
#include "surfel_update_pass.h"
#include "surfel_visualization_pass.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace dd_renderer {
namespace {

bool isSkyView(SurfelView view) {
    return view == SurfelView::SkyVisibility || view == SurfelView::GatheredSky;
}

} // namespace

SurfelGI::SurfelGI(SceneRayTracing& rayTracing, std::uint32_t frameCount)
    : device_(rayTracing.device()), physicalDevice_(rayTracing.physicalDevice()), scene_(rayTracing.scene()),
      rayTracing_(rayTracing), frameCount_(frameCount) {
    if (frameCount == 0) throw std::invalid_argument("Surfel GI requires at least one frame slot");
}

SurfelGI::~SurfelGI() = default;

void SurfelGI::preparePasses(VkDescriptorSetLayout cameraLayout) {
    const VkDevice device = device_.handle();
    if (!updatePass_)
        updatePass_ = std::make_unique<SurfelUpdatePass>(device, physicalDevice_, cameraLayout, frameCount_);
    if (!gridBuildPass_)
        gridBuildPass_ = std::make_unique<SurfelGridBuildPass>(device, physicalDevice_, cameraLayout, frameCount_);
    if (!generationPass_)
        generationPass_ = std::make_unique<SurfelGenerationPass>(device, physicalDevice_, cameraLayout, frameCount_);
}

// 光追描述集引用池和 TLAS。两者之一替换后要重绑，同时丢弃旧场景留下的休眠盘。
bool SurfelGI::prepareRayPass(const SurfelPool& pool, VkDescriptorSetLayout cameraLayout,
                              VkDescriptorSetLayout lightLayout) {
    const auto& acceleration = rayTracing_.acceleration();
    const bool geometryChanged = rayPass_ && geometryRevision_ != rayTracing_.revision();
    const bool poolChanged = rayPass_ && !rayPass_->matchesPool(pool);
    if (geometryChanged || poolChanged) {
        // 重建加速结构时已经等待 GPU，单独换池时还需要等待旧描述集结束使用。
        if (!geometryChanged)
            dd_vulkan::checkVkResult(vkDeviceWaitIdle(device_.handle()), "vkDeviceWaitIdle(change surfel pool)");
        rayPass_.reset();
    }
    if (!rayPass_) {
        rayPass_ = std::make_unique<SurfelRayPass>(device_, physicalDevice_, pool, acceleration,
                                                   cameraLayout, lightLayout, gridBuildPass_->grid());
        geometryRevision_ = rayTracing_.revision();
        if (device_.supportsRayMaterialTextures() && !rayPass_->supportsBounce())
            std::cerr << "No traceable surface or insufficient material descriptors. Direct lighting only.\n";
    }
    return geometryChanged || poolChanged;
}

SurfelGIResult SurfelGI::record(VkCommandBuffer commands, std::size_t frameIndex,
                                const SurfaceBindings& surface, const CameraBindings& camera,
                                const LightBindings& lights, SurfelDebugTarget debugTarget) {
    const SurfelPool* pool = scene_.surfelPool();
    if (!pool) return {};
    if (frameIndex >= frameCount_) throw std::out_of_range("Invalid Surfel GI frame index");
    if (view_ != SurfelView::Off && (!debugTarget.view || debugTarget.format == VK_FORMAT_UNDEFINED))
        throw std::invalid_argument("Surfel debug view requires a color target and format");

    preparePasses(camera.layout);
    const bool requestBounce = device_.supportsRayMaterialTextures() &&
                               (view_ == SurfelView::Off || view_ == SurfelView::DiffuseBounce);
    bool invalidateSleeping = false;
    if (requestBounce || isSkyView(view_))
        invalidateSleeping = prepareRayPass(*pool, camera.layout, lights.layout);
    const bool bounce = requestBounce && rayPass_->supportsBounce();
    if (view_ == SurfelView::DiffuseBounce && !bounce) setView(SurfelView::GatheredSky);
    if (lights.lightingChanged && rayPass_ && !isSkyView(view_)) rayPass_->resetHistory();

    // 先消费上一帧的可见和过密标记，回收后再以本帧的活跃列表建表。
    SleepingMode sleeping = SleepingMode::Disabled;
    if (invalidateSleeping) sleeping = SleepingMode::Invalidate;
    else if (view_ == SurfelView::Id) sleeping = SleepingMode::Inspect;
    else if (bounce && bounceCacheEnabled()) sleeping = SleepingMode::Active;
    updatePass_->record(commands, frameIndex, camera.set, *pool, sleeping);
    const SurfelGrid grid = gridBuildPass_->record(commands, frameIndex, camera.set, *pool);

    SurfelOutput output = SurfelOutput::Coverage;
    SurfelRayOutput rays{};
    if (bounce) {
        const SurfelRaySteps steps{
            .rayStep = std::min(regularDiffuseBounces, diffuseBounceCount_),
            .maxStep = diffuseBounceCount_,
            .cacheEnabled = bounceCacheEnabled(),
            .rouletteEnabled = russianRouletteEnabled(),
            .guidingEnabled = rayGuidingEnabled(),
        };
        rays = rayPass_->record(commands, camera.set, lights, &scene_.directionalLight(), steps);
        if (!integratePass_)
            integratePass_ = std::make_unique<SurfelIntegratePass>(device_.handle(), physicalDevice_,
                                                                   camera.layout, frameCount_);
        integratePass_->record(commands, frameIndex, camera.set, *pool, grid, rays, sharingEnabled_);
        output = SurfelOutput::DiffuseBounce;
    } else if (isSkyView(view_)) {
        rayPass_->record(commands, camera.set, lights);
        if (view_ == SurfelView::GatheredSky) output = SurfelOutput::SkyVisibility;
    }

    // 插值和补点共用一次网格查询。新盘从下一帧开始参与建表和追踪。
    const auto& result = generationPass_->record(commands, frameIndex, surface, camera.set, *pool, grid,
                                                  output, rays.depth, sharingEnabled_, rays.sleepingRequests);
    if (view_ != SurfelView::Off) {
        if (!visualizationPass_)
            visualizationPass_ = std::make_unique<SurfelVisualizationPass>(device_.handle(), frameCount_);
        const VkImageView gathered = output == SurfelOutput::Coverage ? VK_NULL_HANDLE : result.view();
        visualizationPass_->record(commands, frameIndex, debugTarget.view, debugTarget.format,
                                    surface, camera, *pool, view_, gathered);
        return {.debugDrawn = true};
    }
    return {.indirectDiffuse = bounce ? result.view() : VK_NULL_HANDLE};
}

bool SurfelGI::setView(SurfelView view) noexcept {
    if (!scene_.surfelPool()) view = SurfelView::Off;
    if (isSkyView(view) && !device_.supportsRayQuery()) return false;
    if (view == SurfelView::DiffuseBounce && !device_.supportsRayMaterialTextures()) return false;
    if (view_ == view) return false;
    // V 暂停采样。主画面与 B 共用反弹历史，R 与 G 共用天空历史。
    if (rayPass_ && view == SurfelView::Id) rayPass_->resetHistory();
    view_ = view;
    return true;
}

bool SurfelGI::setDiffuseBounceCount(std::uint32_t count) noexcept {
    count = std::clamp(count, 1u, maxDiffuseBounces);
    if (count == diffuseBounceCount_) return false;
    diffuseBounceCount_ = count;
    return true;
}

bool SurfelGI::setBounceCacheEnabled(bool enabled) noexcept {
    if (bounceCacheEnabled_ == enabled) return false;
    bounceCacheEnabled_ = enabled;
    return diffuseBounceCount_ > 1;
}

bool SurfelGI::bounceCacheEnabled() const noexcept {
    return bounceCacheEnabled_ && diffuseBounceCount_ > 1 && rayPass_ && rayPass_->supportsBounceCache();
}

bool SurfelGI::setRussianRouletteEnabled(bool enabled) noexcept {
    if (russianRouletteEnabled_ == enabled) return false;
    russianRouletteEnabled_ = enabled;
    return diffuseBounceCount_ > 1;
}

bool SurfelGI::russianRouletteEnabled() const noexcept {
    return russianRouletteEnabled_ && diffuseBounceCount_ > 1;
}

bool SurfelGI::setRayGuidingEnabled(bool enabled) noexcept {
    if (rayGuidingEnabled_ == enabled) return false;
    rayGuidingEnabled_ = enabled;
    return true;
}

bool SurfelGI::rayGuidingEnabled() const noexcept {
    return rayGuidingEnabled_ && rayPass_ && rayPass_->supportsRayGuiding();
}

bool SurfelGI::setSharingEnabled(bool enabled) noexcept {
    if (sharingEnabled_ == enabled) return false;
    sharingEnabled_ = enabled;
    if (rayPass_ && !isSkyView(view_)) rayPass_->resetHistory();
    return true;
}

} // namespace dd_renderer
