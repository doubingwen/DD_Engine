#include "dd/renderer/model_renderer.h"

#include "camera_gpu_resources.h"
#include "dd/renderer/model.h"
#include "dd/vulkan/check_result.h"

#include <cstdint>
#include <limits>
#include <span>

namespace dd_renderer {
namespace {

constexpr VkFormat depthFormat = VK_FORMAT_D16_UNORM;
constexpr VkPushConstantRange modelRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Matrix4)};

constexpr std::uint32_t vertexCode[] = {
#include "model.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "model.frag.inc"
};

} // namespace

using dd_vulkan::checkVkResult;

ModelRenderer::ModelRenderer(const dd_vulkan::Device& device,
                             VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Scene& scene)
    : device_(device), physicalDevice_(physicalDevice), surface_(surface), scene_(scene) {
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
            static_cast<std::uint32_t>(frames_.size()));
    } catch (...) {
        releaseFrameResources();
        throw;
    }
}

ModelRenderer::~ModelRenderer() {
    vkDeviceWaitIdle(device_.handle());
    pipeline_.reset();
    swapchain_.reset();
    releaseFrameResources();
}

void ModelRenderer::releaseFrameResources() noexcept {
    const VkDevice handle = device_.handle();
    for (const auto& frame : frames_) {
        vkDestroyFence(handle, frame.submissionFinished, nullptr);
        vkDestroySemaphore(handle, frame.imageAvailable, nullptr);
    }
    // 销毁命令池会释放两套帧资源的命令缓冲。
    vkDestroyCommandPool(handle, commandPool_, nullptr);
}

void ModelRenderer::recordCommands(const FrameResources& frame, const dd_vulkan::SwapchainImage& image,
                                   VkExtent2D extent, VkDescriptorSet cameraSet) const {
    checkVkResult(vkResetCommandBuffer(frame.commands, 0), "vkResetCommandBuffer");
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    checkVkResult(vkBeginCommandBuffer(frame.commands, &beginInfo), "vkBeginCommandBuffer");

    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image.handle,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    const VkDependencyInfo dependency{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    // The whole image is cleared, so the previous contents can be discarded.
    vkCmdPipelineBarrier2(frame.commands, &dependency);

    const VkRenderingAttachmentInfo colorAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {.float32 = {0.018f, 0.08f, 0.28f, 1.0f}}},
    };
    // 这个帧槽上一次提交已完成；另一帧使用自己的深度图。
    const VkImageMemoryBarrier2 depthBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = frame.depth->handle(), .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo depthDependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &depthBarrier};
    vkCmdPipelineBarrier2(frame.commands, &depthDependency);
    const VkRenderingAttachmentInfo depthAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = frame.depth->view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 1.0f}},
    };
    const VkRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorAttachment,
        .pDepthAttachment = &depthAttachment,
    };
    vkCmdBeginRendering(frame.commands, &rendering);

    const VkViewport viewport{
        .width = static_cast<float>(extent.width),
        .height = static_cast<float>(extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor{.offset = {0, 0}, .extent = extent};
    vkCmdSetViewport(frame.commands, 0, 1, &viewport);
    vkCmdSetScissor(frame.commands, 0, 1, &scissor);
    drawObjects(frame.commands, cameraSet);

    vkCmdEndRendering(frame.commands);

    barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier2(frame.commands, &dependency);

    checkVkResult(vkEndCommandBuffer(frame.commands), "vkEndCommandBuffer");
}

void ModelRenderer::drawObjects(VkCommandBuffer commands, VkDescriptorSet cameraSet) const {
    const auto objects = scene_.objects();
    if (objects.empty()) return;

    const VkPipelineLayout layout = pipeline_->layout();
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
    // set 1 是本帧相机，所有物体共享。
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &cameraSet, 0, nullptr);

    const Model* boundModel = nullptr;
    for (const auto& object : objects) {
        const Model& model = *object.model;
        if (boundModel != &model) {
            // 换模型时绑定顶点、索引和材质（set 0）。相邻实例复用这些绑定。
            const VkBuffer vertices = model.vertexBuffer();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &offset);
            vkCmdBindIndexBuffer(commands, model.indexBuffer(), 0, VK_INDEX_TYPE_UINT32);
            const VkDescriptorSet materialSet = model.texture().set();
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &materialSet, 0, nullptr);
            boundModel = &model;
        }
        vkCmdPushConstants(commands, layout, modelRange.stageFlags, modelRange.offset,
                           modelRange.size, object.modelMatrix.data());
        vkCmdDrawIndexed(commands, model.indexCount(), 1, 0, 0, 0);
    }
}

bool ModelRenderer::draw(VkExtent2D windowExtent) {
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
    if (!frame.depth || frame.depth->extent().width != extent.width || frame.depth->extent().height != extent.height) {
        frame.depth = std::make_unique<dd_vulkan::Image>(handle, physicalDevice_, extent, depthFormat,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    const auto objects = scene_.objects();
    if (!objects.empty() && (!pipeline_ || pipeline_->colorFormat() != swapchain_->colorFormat())) {
        // 所有 ModelTexture 的 set 0 布局相同，场景中的模型共用这条管线。
        const VkDescriptorSetLayout setLayouts[] = {objects.front().model->texture().layout(), cameraResources_->layout()};
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            handle, swapchain_->colorFormat(), vertexCode, fragmentCode,
            Model::modelVertexBindings, Model::modelVertexAttributes, std::span{&modelRange, 1}, setLayouts, depthFormat);
    }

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
    // 当前帧槽的 fence 已完成，可安全更新 V 和 P。投影使用实际交换链尺寸。
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const VkDescriptorSet cameraSet = cameraResources_->update(frameIndex_, scene_.activeCamera(), aspect);
    recordCommands(frame, image, extent, cameraSet);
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
