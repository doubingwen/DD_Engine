#include "dd/renderer/model_renderer.h"

#include "dd/vulkan/check_result.h"
#include "model_texture.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace dd_renderer {
namespace {

constexpr VkFormat depthFormat = VK_FORMAT_D16_UNORM;
/// 传给顶点着色器的推送常量，用模型中心、半径和视口宽高比计算固定视角下的顶点位置。
struct ViewConstants {
    std::array<float, 3> center;
    float radius;
    float aspect;
};
static_assert(offsetof(ViewConstants, radius) == 12 && offsetof(ViewConstants, aspect) == 16);
constexpr VkPushConstantRange viewRange{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ViewConstants)};

constexpr VkVertexInputBindingDescription vertexBindings[] = {
    {.binding = 0, .stride = sizeof(ModelVertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
};
constexpr VkVertexInputAttributeDescription vertexAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(ModelVertex, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(ModelVertex, uv)},
};

constexpr std::uint32_t vertexCode[] = {
#include "model.vert.inc"
};
constexpr std::uint32_t fragmentCode[] = {
#include "model.frag.inc"
};

} // namespace

using dd_vulkan::checkVkResult;

ModelRenderer::ModelRenderer(const dd_vulkan::Device& device,
                             VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, const Model& model)
    : device_(device), physicalDevice_(physicalDevice), surface_(surface),
      vertexBuffer_(device.handle(), physicalDevice, std::as_bytes(std::span{model.vertices})),
      indexBuffer_(device.handle(), physicalDevice, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                   std::as_bytes(std::span{model.indices})),
      indexCount_(static_cast<std::uint32_t>(model.indices.size())), center_(model.center), radius_(model.radius) {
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

        texture_ = std::make_unique<ModelTexture>(device_, physicalDevice_, commandBuffer_, model.texturePath);

        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        checkVkResult(vkCreateSemaphore(handle, &semaphoreInfo, nullptr, &imageAvailable_), "vkCreateSemaphore");

        const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        checkVkResult(vkCreateFence(handle, &fenceInfo, nullptr, &renderFinished_), "vkCreateFence");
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
    vkDestroyFence(handle, renderFinished_, nullptr);
    vkDestroySemaphore(handle, imageAvailable_, nullptr);
    // Destroying the pool also frees its command buffer.
    vkDestroyCommandPool(handle, commandPool_, nullptr);
}

void ModelRenderer::recordCommands(const dd_vulkan::SwapchainImage& image, VkExtent2D extent) const {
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
    // 上一帧已通过 fence 完成。每帧清除深度，旧内容可丢弃。
    const VkImageMemoryBarrier2 depthBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = depth_->handle(), .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1},
    };
    const VkDependencyInfo depthDependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &depthBarrier};
    vkCmdPipelineBarrier2(commandBuffer_, &depthDependency);
    const VkRenderingAttachmentInfo depthAttachment{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = depth_->view(),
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
    // 从索引缓冲的第 0 字节开始，每个 uint32_t 选取绑定点 0 中的一个顶点。
    vkCmdBindIndexBuffer(commandBuffer_, indexBuffer_.handle(), 0, VK_INDEX_TYPE_UINT32);

    const VkDescriptorSet material = texture_->set();
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_->layout(), 0, 1, &material, 0, nullptr);
    const ViewConstants view{center_, radius_, viewport.width / viewport.height};
    vkCmdPushConstants(commandBuffer_, pipeline_->layout(), viewRange.stageFlags, viewRange.offset, viewRange.size, &view);
    vkCmdDrawIndexed(commandBuffer_, indexCount_, 1, 0, 0, 0);

    vkCmdEndRendering(commandBuffer_);

    barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier2(commandBuffer_, &dependency);

    checkVkResult(vkEndCommandBuffer(commandBuffer_), "vkEndCommandBuffer");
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

    const auto extent = swapchain_->extent();
    if (!depth_ || depth_->extent().width != extent.width || depth_->extent().height != extent.height) {
        depth_ = std::make_unique<dd_vulkan::Image>(handle, physicalDevice_, extent, depthFormat,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    }
    if (!pipeline_ || pipeline_->colorFormat() != swapchain_->colorFormat()) {
        const VkDescriptorSetLayout materialLayout = texture_->layout();
        pipeline_ = std::make_unique<dd_vulkan::GraphicsPipeline>(
            handle, swapchain_->colorFormat(), vertexCode, fragmentCode, vertexBindings, vertexAttributes,
            std::span{&viewRange, 1}, std::span{&materialLayout, 1}, depthFormat);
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
