#include "dd/renderer/scene_renderer.h"

#include "camera/camera_gpu_resources.h"
#include "light_gpu_resources.h"
#include "passes/geometry_pass.h"
#include "passes/lighting_pass.h"
#include "passes/shadow_pass.h"
#include "passes/taa_pass.h"
#include "passes/transparent_pass.h"
#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <limits>

namespace dd_renderer {
namespace {

/// 描述交换链图像在屏障一侧的布局、流水线阶段和访问类型。
struct ImageAccess {
    VkImageLayout layout;
    VkPipelineStageFlags2 stage;
    VkAccessFlags2 access;
};

// 清屏允许丢弃旧内容；源阶段与获取图像的信号量等待阶段对齐。
constexpr ImageAccess acquiredForClear{
    VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE};
constexpr ImageAccess colorAttachmentWrite{
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
constexpr ImageAccess readyForPresent{
    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};

void transitionSwapchainImage(VkCommandBuffer commands, VkImage image, ImageAccess src, ImageAccess dst) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = src.stage,
        .srcAccessMask = src.access,
        .dstStageMask = dst.stage,
        .dstAccessMask = dst.access,
        .oldLayout = src.layout,
        .newLayout = dst.layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo dependency{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace

using dd_vulkan::checkVkResult;

SceneRenderer::SceneRenderer(const dd_vulkan::Device& device,
                             VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Scene& scene)
    : device_(device), physicalDevice_(physicalDevice), surface_(surface), scene_(scene),
      rayTracing_(device, physicalDevice, scene), surfelGI_(rayTracing_, frameCount) {
    const VkDevice handle = device_.handle();
    try {
        const VkCommandPoolCreateInfo poolInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = device_.graphicsQueueFamilyIndex(),
        };
        checkVkResult(vkCreateCommandPool(handle, &poolInfo, nullptr, &commandPool_), "vkCreateCommandPool");

        const VkCommandBufferAllocateInfo bufferInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = commandPool_,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        const VkFenceCreateInfo fenceInfo{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT, // 第一次使用时，这套资源已空闲。
        };
        for (auto& frame : frames_) {
            checkVkResult(vkAllocateCommandBuffers(handle, &bufferInfo, &frame.commands), "vkAllocateCommandBuffers");
            checkVkResult(vkCreateSemaphore(handle, &semaphoreInfo, nullptr, &frame.imageAvailable), "vkCreateSemaphore(acquire)");
            checkVkResult(vkCreateFence(handle, &fenceInfo, nullptr, &frame.submissionFinished), "vkCreateFence");
        }

        cameraResources_ = std::make_unique<CameraGpuResources>(handle, physicalDevice_,
            frameCount);
        shadowPass_ = std::make_unique<ShadowPass>(handle, physicalDevice_, scene_, frames_.size());
        geometryPass_ = std::make_unique<GeometryPass>(handle, physicalDevice_, scene_, frames_.size());
        transparentPass_ = std::make_unique<TransparentPass>(handle, geometryPass_->depthFormat());
        taaPass_ = std::make_unique<TAAPass>(handle, physicalDevice_);
        lightingPass_ = std::make_unique<LightingPass>(handle, frameCount);
    } catch (...) {
        releaseFrameResources();
        throw;
    }
}

SceneRenderer::~SceneRenderer() {
    vkDeviceWaitIdle(device_.handle());
    lightingPass_.reset();
    swapchain_.reset();
    releaseFrameResources();
}

void SceneRenderer::releaseFrameResources() noexcept {
    const VkDevice handle = device_.handle();
    for (const auto& frame : frames_) {
        vkDestroyFence(handle, frame.submissionFinished, nullptr);
        vkDestroySemaphore(handle, frame.imageAvailable, nullptr);
    }
    // 销毁命令池会释放两套帧资源的命令缓冲。
    vkDestroyCommandPool(handle, commandPool_, nullptr);
}

void SceneRenderer::resetTemporalHistory() noexcept {
    previousMVP_.clear();
    jitterIndex_ = 0;
    historyValid_ = false;
}

void SceneRenderer::setTaaEnabled(bool enabled) noexcept {
    if (taaEnabled_ != enabled) {
        taaEnabled_ = enabled;
        resetTemporalHistory();
    }
}

void SceneRenderer::setEnvironmentEnabled(bool enabled) noexcept {
    environmentEnabled_ = enabled;
}

bool SceneRenderer::environmentEnabled() const noexcept {
    return environmentEnabled_ && !scene_.environmentMap().empty() && scene_.environmentIntensity() > 0.0f;
}

void SceneRenderer::setDiffuseBounceCount(std::uint32_t count) noexcept {
    if (surfelGI_.setDiffuseBounceCount(count)) resetTemporalHistory();
}

void SceneRenderer::setBounceCacheEnabled(bool enabled) noexcept {
    if (surfelGI_.setBounceCacheEnabled(enabled)) resetTemporalHistory();
}

void SceneRenderer::setRussianRouletteEnabled(bool enabled) noexcept {
    if (surfelGI_.setRussianRouletteEnabled(enabled)) resetTemporalHistory();
}

void SceneRenderer::setSurfelRayGuidingEnabled(bool enabled) noexcept {
    if (surfelGI_.setRayGuidingEnabled(enabled)) resetTemporalHistory();
}

void SceneRenderer::setSurfelSharingEnabled(bool enabled) noexcept {
    if (surfelGI_.setSharingEnabled(enabled)) resetTemporalHistory();
}

void SceneRenderer::setSurfelView(SurfelView view) noexcept {
    if (surfelGI_.setView(view)) resetTemporalHistory();
}

void SceneRenderer::recordCommands(std::size_t frameIndex, const dd_vulkan::SwapchainImage& image,
                                   VkExtent2D extent, VkFormat colorFormat) {
    // 换图时两个在途帧仍可能引用旧描述集。仅改变强度或按 E 时，无需等待或重新上传。
    const bool environmentChanged = !lightResources_ || lightResources_->environmentPath() != scene_.environmentMap();
    if (environmentChanged) {
        if (lightResources_) checkVkResult(vkDeviceWaitIdle(device_.handle()), "vkDeviceWaitIdle(change environment)");
        lightResources_ = std::make_unique<LightGpuResources>(
            device_, physicalDevice_, frameCount, scene_.environmentMap());
    }
    const float environmentIntensity = environmentEnabled() ? scene_.environmentIntensity() : 0.0f;
    const auto lightRevision = localLightsEnabled() ? scene_.localLightRevision() : 0;
    const bool lightingChanged = environmentChanged || lightRevision != lastLocalLightRevision_ ||
                                 lastEnvironmentIntensity_ != environmentIntensity;
    if (lightingChanged) {
        resetTemporalHistory();
        lastEnvironmentIntensity_ = environmentIntensity;
        lastLocalLightRevision_ = lightRevision;
    }
    const bool visualize = surfelView() != SurfelView::Off;
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const CameraView view = scene_.activeCamera().buildView(aspect);
    // 圆盘视图不使用亚像素抖动，便于观察圆心和边界。
    const glm::vec2 jitter = taaEnabled_ && !visualize ? TAAPass::jitterNdc(jitterIndex_, extent) : glm::vec2(0.0f);
    const CameraBindings cameraBindings = cameraResources_->update(frameIndex, view, extent, jitter);
    // 局部光阴影可以独立于 GI 使用光追，二者共享场景加速结构。
    const bool traceShadows = !visualize && localLightsEnabled();
    auto lights = lightResources_->update(frameIndex, scene_, localLightsEnabled(), environmentIntensity,
                                          traceShadows ? rayTracing_.tlas() : VK_NULL_HANDLE);
    lights.lightingChanged = lightingChanged;

    const VkCommandBuffer commands = frames_[frameIndex].commands;
    checkVkResult(vkResetCommandBuffer(commands, 0), "vkResetCommandBuffer");
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    checkVkResult(vkBeginCommandBuffer(commands, &beginInfo), "vkBeginCommandBuffer");

    const auto objects = scene_.objects();
    previousMVP_.resize(objects.size(), Matrix4{0.0f});
    currentMVP_.resize(objects.size());
    for (std::size_t i = 0; i < objects.size(); ++i)
        currentMVP_[i] = view.viewProjection * objects[i].modelMatrix;
    ShadowMap shadow{};
    if (!visualize) shadow = shadowPass_->record(commands, frameIndex, extent);
    const GBuffer& gbuffer = geometryPass_->record(commands, frameIndex, extent, cameraBindings, previousMVP_);

    transitionSwapchainImage(commands, image.handle, acquiredForClear, colorAttachmentWrite);
    const auto gi = surfelGI_.record(commands, frameIndex, gbuffer.surface(), cameraBindings, lights,
                                     {image.view, colorFormat});
    if (!gi.debugDrawn) {
        const VkImageView litColor = taaEnabled_ ? taaPass_->prepareLightingTarget(commands, frameIndex, extent) : image.view;
        const VkFormat litFormat = taaEnabled_ ? TAAPass::hdrFormat : colorFormat;
        lightingPass_->record(commands, frameIndex, litColor, extent, litFormat, gbuffer, cameraBindings, shadow,
                              scene_, lights, gi.indirectDiffuse);
        transparentPass_->record(commands, litColor, litFormat, gbuffer.depth.view(), extent, scene_, view.view,
                                 cameraBindings, shadow, lights);
        if (taaEnabled_) {
            taaPass_->record(commands, frameIndex, gbuffer, image.view, colorFormat, historyValid_);
        }
    }
    transitionSwapchainImage(commands, image.handle, colorAttachmentWrite, readyForPresent);

    checkVkResult(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
}

bool SceneRenderer::draw(VkExtent2D windowExtent) {
    if (windowExtent.width == 0 || windowExtent.height == 0) {
        return false;
    }

    const VkDevice handle = device_.handle();
    if (!swapchain_ || windowExtent_.width != windowExtent.width || windowExtent_.height != windowExtent.height) {
        if (swapchain_) {
			//等待GPU完成所有操作，确保交换链可以安全释放
            //vkDeviceWaitIdle和vkWaitForFences区别，
            // vkDeviceWaitIdle不用创建任何东西就等设备所有操作完成
            checkVkResult(vkDeviceWaitIdle(handle), "vkDeviceWaitIdle");
			//GPU使用完交换链的图像后，才会释放交换链资源
            swapchain_.reset();
        }
		//创建新的交换链
        swapchain_ = std::make_unique<dd_vulkan::Swapchain>(device_, physicalDevice_, surface_, windowExtent);
        resetTemporalHistory();
        windowExtent_ = windowExtent;
    }

    const VkSwapchainKHR swapchainHandle = swapchain_->handle();
    if (swapchainHandle == VK_NULL_HANDLE) {
        swapchain_.reset();
        return false;
    }

    auto& frame = frames_[frameIndex_];
    // 只等即将复用的帧槽。另一套帧资源仍可在 GPU 上执行。
    checkVkResult(vkWaitForFences(handle, 1, &frame.submissionFinished, VK_TRUE,
                                  std::numeric_limits<std::uint64_t>::max()), "vkWaitForFences");
    const auto extent = swapchain_->extent();
    std::uint32_t imageIndex = 0;
	//50毫秒超时，防止GPU长时间阻塞，超时后返回false不渲染本振
    constexpr std::uint64_t acquireTimeoutNanoseconds = 50'000'000;
    const VkResult acquireResult = vkAcquireNextImageKHR(
        handle, swapchainHandle, acquireTimeoutNanoseconds, frame.imageAvailable, VK_NULL_HANDLE, &imageIndex);
    if (acquireResult == VK_TIMEOUT || acquireResult == VK_NOT_READY) {
        return false;
    }
    if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
        checkVkResult(vkDeviceWaitIdle(handle), "vkDeviceWaitIdle");
        swapchain_.reset();
        return false;
    }
    if (acquireResult != VK_SUBOPTIMAL_KHR) {
        checkVkResult(acquireResult, "vkAcquireNextImageKHR");
    }
    const auto& image = swapchain_->image(imageIndex);
    recordCommands(frameIndex_, image, extent, swapchain_->colorFormat());
    //描述这个信号量提交时怎么用
    const VkSemaphoreSubmitInfo imageReady{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = frame.imageAvailable,
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };
    // 按图像索引选择信号量，直到同一张图再次获取后才复用。
    const VkSemaphoreSubmitInfo renderDone{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = image.readyForPresent,
        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    };
    const VkCommandBufferSubmitInfo commands{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = frame.commands,
    };
    const VkSubmitInfo2 submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &imageReady,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &commands,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &renderDone,
    };
    // 取图超时或交换链过期会提前返回，确定要提交时才重置栅栏。
    checkVkResult(vkResetFences(handle, 1, &frame.submissionFinished), "vkResetFences");
    checkVkResult(vkQueueSubmit2(device_.graphicsQueue(), 1, &submitInfo, frame.submissionFinished), "vkQueueSubmit2");
    previousMVP_.swap(currentMVP_);
    historyValid_ = taaEnabled_ && surfelView() == SurfelView::Off;
    if (historyValid_) ++jitterIndex_;
    frameIndex_ = (frameIndex_ + 1) % frames_.size();

    // 呈现队列等待绘制完成信号量，CPU 可以继续准备下一帧。
    const VkPresentInfoKHR presentInfo{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &image.readyForPresent,
        .swapchainCount = 1,
        .pSwapchains = &swapchainHandle,
        .pImageIndices = &imageIndex,
    };
    const VkResult presentResult = vkQueuePresentKHR(device_.presentQueue(), &presentInfo);
    if (presentResult != VK_SUBOPTIMAL_KHR && presentResult != VK_ERROR_OUT_OF_DATE_KHR) {
        checkVkResult(presentResult, "vkQueuePresentKHR");
    }
    if (acquireResult == VK_SUBOPTIMAL_KHR || presentResult != VK_SUCCESS) {
        checkVkResult(vkDeviceWaitIdle(handle), "vkDeviceWaitIdle");
        swapchain_.reset();
    }
    return presentResult != VK_ERROR_OUT_OF_DATE_KHR;
}

} // namespace dd_renderer
