#include "dd/renderer/triangle_renderer.h"

#include "dd/vulkan/check_result.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numbers>
#include <span>

namespace dd_renderer {
namespace {

struct Vertex {
    float position[2];
    float color[3];
};

constexpr Vertex rectangleVertices[] = {
    {{-0.72f, -0.36f}, {1.00f, 0.12f, 0.12f}}, // 0 左上
    {{ 0.72f, -0.36f}, {1.00f, 0.85f, 0.10f}}, // 1 右上
    {{ 0.72f,  0.36f}, {0.20f, 0.40f, 1.00f}}, // 2 右下
    {{-0.72f,  0.36f}, {0.10f, 1.00f, 0.30f}}, // 3 左下
};

constexpr std::uint16_t rectangleIndices[] = {
    0, 1, 2,
    2, 3, 0,
};

// 字段顺序与 triangle.vert 的 push_constant 块一致，偏移以字节计。
struct RectanglePushConstants {
    float angleRadians;
    float aspectRatio;
};
static_assert(offsetof(RectanglePushConstants, aspectRatio) == 4);
static_assert(sizeof(RectanglePushConstants) == 8);

constexpr VkPushConstantRange rectanglePushRange{
    .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
    .offset = 0,
    .size = sizeof(RectanglePushConstants),
};

// 一个顶点缓冲绑到槽位 0，每读一个顶点，地址前进 sizeof(Vertex) 字节。
constexpr VkVertexInputBindingDescription vertexBindings[] = {
    {.binding = 0, .stride = sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};

// 同一条绑定提供两个属性。location 与 triangle.vert 中的 in 对应。
constexpr VkVertexInputAttributeDescription vertexAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(Vertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, color)},
};

constexpr std::uint32_t vertexCode[] = {
#include "triangle.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "triangle.frag.inc"
};

} // namespace

using dd_vulkan::checkVkResult;

TriangleRenderer::TriangleRenderer(const dd_vulkan::Device& device,
                                   VkPhysicalDevice physicalDevice, VkSurfaceKHR surface)
    : device_(device), physicalDevice_(physicalDevice), surface_(surface),
      vertexBuffer_(device.handle(), physicalDevice, std::as_bytes(std::span{rectangleVertices})),
      indexBuffer_(device.handle(), physicalDevice, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                   std::as_bytes(std::span{rectangleIndices})) {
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
        checkVkResult(vkAllocateCommandBuffers(handle, &bufferInfo, &commandBuffer_), "vkAllocateCommandBuffers");

        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        checkVkResult(vkCreateSemaphore(handle, &semaphoreInfo, nullptr, &imageAvailable_), "vkCreateSemaphore");

        const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        checkVkResult(vkCreateFence(handle, &fenceInfo, nullptr, &renderFinished_), "vkCreateFence");
    } catch (...) {
        releaseFrameResources();
        throw;
    }
}

TriangleRenderer::~TriangleRenderer() {
    vkDeviceWaitIdle(device_.handle());
    pipeline_.reset();
    swapchain_.reset();
    releaseFrameResources();
}

void TriangleRenderer::releaseFrameResources() noexcept {
    const VkDevice handle = device_.handle();
    vkDestroyFence(handle, renderFinished_, nullptr);
    vkDestroySemaphore(handle, imageAvailable_, nullptr);
    // Destroying the pool also frees its command buffer.
    vkDestroyCommandPool(handle, commandPool_, nullptr);
}

void TriangleRenderer::recordCommands(const dd_vulkan::SwapchainImage& image, VkExtent2D extent) const {
    checkVkResult(vkResetCommandBuffer(commandBuffer_, 0), "vkResetCommandBuffer");
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    checkVkResult(vkBeginCommandBuffer(commandBuffer_, &beginInfo), "vkBeginCommandBuffer");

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
    vkCmdPipelineBarrier2(commandBuffer_, &dependency);

    const VkRenderingAttachmentInfo colorAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = image.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {.float32 = {0.018f, 0.08f, 0.28f, 1.0f}}},
    };
    const VkRenderingInfo rendering{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorAttachment,
    };
    vkCmdBeginRendering(commandBuffer_, &rendering);

    const VkViewport viewport{
        .width = static_cast<float>(extent.width),
        .height = static_cast<float>(extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor{.offset = {0, 0}, .extent = extent};
    // 绑定到图形管线绑定点，后续 vkCmdDrawIndexed 使用这条管线。
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->handle());
    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
    const VkBuffer buffer = vertexBuffer_.handle();
    const VkDeviceSize bufferOffset = 0;
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &buffer, &bufferOffset);
    // 从索引缓冲的第 0 字节开始，每个 uint16_t 选取绑定点 0 中的一个顶点。
    vkCmdBindIndexBuffer(commandBuffer_, indexBuffer_.handle(), 0, VK_INDEX_TYPE_UINT16);

    constexpr double secondsPerTurn = 8.0;
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - animationStart_;
    const double turn = std::fmod(elapsed.count(), secondsPerTurn) / secondsPerTurn;
    const RectanglePushConstants transform{
        .angleRadians = static_cast<float>(turn * 2.0 * std::numbers::pi),
        .aspectRatio = viewport.width / viewport.height,
    };
    vkCmdPushConstants(commandBuffer_, pipeline_->layout(), rectanglePushRange.stageFlags,
                       rectanglePushRange.offset, rectanglePushRange.size, &transform);
    vkCmdDrawIndexed(commandBuffer_, static_cast<std::uint32_t>(std::size(rectangleIndices)), 1, 0, 0, 0);

    vkCmdEndRendering(commandBuffer_);

    barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier2(commandBuffer_, &dependency);

    checkVkResult(vkEndCommandBuffer(commandBuffer_), "vkEndCommandBuffer");
}

bool TriangleRenderer::draw(VkExtent2D windowExtent) {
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

    if (!pipeline_ || pipeline_->colorFormat() != swapchain_->colorFormat()) {
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            handle, swapchain_->colorFormat(), vertexCode, fragmentCode, vertexBindings, vertexAttributes,
            std::span{&rectanglePushRange, 1});
    }

    std::uint32_t imageIndex = 0;
	//50毫秒超时，防止GPU长时间阻塞，超时后返回false不渲染本振
    constexpr std::uint64_t acquireTimeoutNanoseconds = 50'000'000;
    const VkResult acquireResult = vkAcquireNextImageKHR(
        handle, swapchainHandle, acquireTimeoutNanoseconds, imageAvailable_, VK_NULL_HANDLE, &imageIndex);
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
	//记录命令，选择交换链图像，清除颜色，提交命令，等待GPU完成，提交交换链图像显示
    recordCommands(swapchain_->image(imageIndex), swapchain_->extent());
    //描述这个信号量提交时怎么用
    const VkSemaphoreSubmitInfo imageReady{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = imageAvailable_,
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };
    const VkCommandBufferSubmitInfo commands{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = commandBuffer_,
    };
    const VkSubmitInfo2 submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &imageReady,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &commands,
    };
    checkVkResult(vkResetFences(handle, 1, &renderFinished_), "vkResetFences");
    checkVkResult(vkQueueSubmit2(device_.graphicsQueue(), 1, &submitInfo, renderFinished_), "vkQueueSubmit2");

    // This first renderer completes the GPU submission before calling present.
    checkVkResult(vkWaitForFences(handle, 1, &renderFinished_, VK_TRUE,
                                  std::numeric_limits<std::uint64_t>::max()),
                  "vkWaitForFences");
	//给交互链提交命令，告诉交换链图像已经准备好显示了
    const VkPresentInfoKHR presentInfo{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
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
