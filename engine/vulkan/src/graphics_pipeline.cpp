#include "dd/vulkan/graphics_pipeline.h"

#include "dd/vulkan/check_result.h"

#include <optional>
#include <iterator>
#include <vector>

namespace dd_vulkan {
namespace {

/// 将 SPIR-V 字节码创建为临时着色器模块，并在图形管线创建结束后释放模块。
struct ShaderModule {
    ShaderModule(VkDevice device, std::span<const std::uint32_t> code) : device(device) {
        const VkShaderModuleCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = code.size_bytes(),
            .pCode = code.data(),
        };
        checkVkResult(vkCreateShaderModule(device, &info, nullptr, &handle), "vkCreateShaderModule");
    }

    ~ShaderModule() {
        vkDestroyShaderModule(device, handle, nullptr);
    }

    ShaderModule(const ShaderModule&) = delete;
    ShaderModule& operator=(const ShaderModule&) = delete;

    VkDevice device;
    VkShaderModule handle = VK_NULL_HANDLE;
};

} // namespace

GraphicsPipeline::GraphicsPipeline(VkDevice device, VkFormat colorFormat,
                                   std::span<const std::uint32_t> vertexCode,
                                   std::span<const std::uint32_t> fragmentCode,
                                   std::span<const VkVertexInputBindingDescription> bindings,
                                   std::span<const VkVertexInputAttributeDescription> attributes,
                                   std::span<const VkPushConstantRange> pushConstantRanges,
                                   std::span<const VkDescriptorSetLayout> setLayouts, VkFormat depthFormat, SurfaceMode mode)
    : GraphicsPipeline(device, colorFormat == VK_FORMAT_UNDEFINED ? std::span<const VkFormat>{}
                       : std::span<const VkFormat>{&colorFormat, 1}, vertexCode, fragmentCode,
                       bindings, attributes, pushConstantRanges, setLayouts, depthFormat, mode) {
}

GraphicsPipeline::GraphicsPipeline(VkDevice device, std::span<const VkFormat> colorFormats,
                                   std::span<const std::uint32_t> vertexCode,
                                   std::span<const std::uint32_t> fragmentCode,
                                   std::span<const VkVertexInputBindingDescription> bindings,
                                   std::span<const VkVertexInputAttributeDescription> attributes,
                                   std::span<const VkPushConstantRange> pushConstantRanges,
                                   std::span<const VkDescriptorSetLayout> setLayouts, VkFormat depthFormat, SurfaceMode mode)
    : device_(device), colorFormat_(colorFormats.empty() ? VK_FORMAT_UNDEFINED : colorFormats.front()) {
    const ShaderModule vertexShader(device_, vertexCode);
    std::optional<ShaderModule> fragmentShader;
    if (!fragmentCode.empty()) fragmentShader.emplace(device_, fragmentCode);
    const VkPipelineShaderStageCreateInfo shaderStages[] = {
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vertexShader.handle,
            .pName = "main",
        },
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = fragmentShader ? fragmentShader->handle : VK_NULL_HANDLE,
            .pName = "main",
        },
    };

    // 顶点输入的 binding 指顶点缓冲槽位，location 对应着色器的输入位置。
    const VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        //bing从哪个顶点缓冲槽位取数据，以及相邻顶点之间隔多少字节。
        .vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size()),
        .pVertexBindingDescriptions = bindings.data(),
        //Attribute 描述指定从哪个 binding、哪个字节偏移读取什么格式的数据，
        // 再把值送给顶点着色器对应的in_location
        .vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size()),
        .pVertexAttributeDescriptions = attributes.data(),
    };
	//顶点输入的拓扑类型
    const VkPipelineInputAssemblyStateCreateInfo inputAssembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
	//视口和裁剪矩形的数量，实际值在命令缓冲中动态设置
    const VkPipelineViewportStateCreateInfo viewportState{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
	//光栅化状态，指定多边形模式、剔除模式、前向面定义、线宽等
    const VkPipelineRasterizationStateCreateInfo rasterization{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    //启用多采样
    const VkPipelineMultisampleStateCreateInfo multisampling{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
	//混合状态，颜色附件得混合规则
    const VkPipelineColorBlendAttachmentState colorAttachment{
        .blendEnable = mode == SurfaceMode::AlphaBlend,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                        | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
	//混合状态结构体
    const auto colorAttachmentCount = static_cast<std::uint32_t>(colorFormats.size());
    const std::vector<VkPipelineColorBlendAttachmentState> colorAttachments(colorAttachmentCount, colorAttachment);
    const VkPipelineColorBlendStateCreateInfo colorBlending{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = colorAttachmentCount,
        .pAttachments = colorAttachments.data(),
    };
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                           VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE};
    const VkPipelineDynamicStateCreateInfo dynamicState{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = std::size(dynamicStates),
        .pDynamicStates = dynamicStates,
    };
    const VkPipelineDepthStencilStateCreateInfo depth{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE, .depthWriteEnable = mode == SurfaceMode::Opaque, .depthCompareOp = VK_COMPARE_OP_LESS,
    };
    const VkPipelineRenderingCreateInfo rendering{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = colorAttachmentCount,
        // 数组下标对应片元着色器输出的 location。
        .pColorAttachmentFormats = colorFormats.data(),
        .depthAttachmentFormat = depthFormat,
    };
    const VkPipelineLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = static_cast<std::uint32_t>(setLayouts.size()),
        .pSetLayouts = setLayouts.data(),
        .pushConstantRangeCount = static_cast<std::uint32_t>(pushConstantRanges.size()),
        .pPushConstantRanges = pushConstantRanges.data(),
    };
    checkVkResult(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &layout_), "vkCreatePipelineLayout");

    const VkGraphicsPipelineCreateInfo pipelineInfo{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering,
        .stageCount = fragmentShader ? 2u : 1u,
        .pStages = shaderStages,
        .pVertexInputState = &vertexInput,
        .pInputAssemblyState = &inputAssembly,
        .pViewportState = &viewportState,
        .pRasterizationState = &rasterization,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = depthFormat == VK_FORMAT_UNDEFINED ? nullptr : &depth,
        .pColorBlendState = &colorBlending,
        .pDynamicState = &dynamicState,
        .layout = layout_,
    };
    const VkResult result = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline_);
    if (result != VK_SUCCESS) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
        vkDestroyPipelineLayout(device_, layout_, nullptr);
        checkVkResult(result, "vkCreateGraphicsPipelines");
    }
}

GraphicsPipeline::~GraphicsPipeline() {
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
}

VkPipeline GraphicsPipeline::handle() const noexcept {
    return pipeline_;
}

VkPipelineLayout GraphicsPipeline::layout() const noexcept {
    return layout_;
}

VkFormat GraphicsPipeline::colorFormat() const noexcept {
    return colorFormat_;
}

} // namespace dd_vulkan
