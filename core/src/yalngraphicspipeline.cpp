#include "../include/yalnlog.h"
#include "../include/yalngraphicspipeline.h"
#include "../include/yalnshaderprogram.h"
#include "../include/yalninterfaces.h"
#include "../include/yalnvertex.h"
#include "../include/yalntexture.h"

#include <array>
#include <iostream>

// 默认配置：与既有 shader.vert/frag 匹配
// UBO（binding 0）：顶点阶段用投影视图矩阵，片段阶段用相机位置 + 灯光 → 两个阶段都可见
// 采样器数组（binding 1）：片段阶段贴图采样，槽位经推常量 params.x 索引
// （数组大小 YALN_MAX_TEXTURE_SLOTS 必须与 shader.frag 的 u_albedo[N] 一致）
YalnPipelineConfig YalnPipelineConfig::makeDefault()
{
    YalnPipelineConfig config;
    config.vertShaderPath = "../shaders/shader.vert.spv";
    config.fragShaderPath = "../shaders/shader.frag.spv";
    config.descriptorBindings.push_back(vk::DescriptorSetLayoutBinding(
        0,
        vk::DescriptorType::eUniformBuffer,
        1,
        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment,
        nullptr));
    config.descriptorBindings.push_back(vk::DescriptorSetLayoutBinding(
        1,
        vk::DescriptorType::eCombinedImageSampler,
        YALN_MAX_TEXTURE_SLOTS,
        vk::ShaderStageFlagBits::eFragment,
        nullptr));
    // 阴影深度贴图（sampler2DShadow）：片段阶段采样，硬件比较 PCF
    config.descriptorBindings.push_back(vk::DescriptorSetLayoutBinding(
        2,
        vk::DescriptorType::eCombinedImageSampler,
        1,
        vk::ShaderStageFlagBits::eFragment,
        nullptr));
    return config;
}

bool YalnGraphicsPipeline::create(const IYalnDevice&          device,
                                  const vk::raii::RenderPass& renderPass,
                                  const YalnPipelineConfig&   config,
                                  const IYalnShaderProgram&   shaderProgram)
{
    destroy();
    m_config = config;

    if (!shaderProgram.isValid())
    {
        YalnLog::error() << "[YalnGraphicsPipeline] 着色器程序尚未加载（请先调用 load）" << std::endl;
        return false;
    }

    // 图形管线要求图形程序（Vertex + Fragment 必须存在，规则详见 IYalnShaderProgram）
    if (shaderProgram.type() != IYalnShaderProgram::Type::Graphics)
    {
        YalnLog::error() << "[YalnGraphicsPipeline] 着色器程序类型不是 Graphics，无法用于图形管线"
                  << "（Compute 程序请使用计算管线）" << std::endl;
        return false;
    }

    // ---- 描述符集布局（可空）----
    if (!m_config.descriptorBindings.empty())
    {
        vk::DescriptorSetLayoutCreateInfo layoutInfo({}, m_config.descriptorBindings);
        m_descriptorSetLayout = vk::raii::DescriptorSetLayout(device.device(), layoutInfo);
    }

    // ---- 着色器阶段（由着色器程序提供，与加载来源解耦）----
    const std::vector<vk::PipelineShaderStageCreateInfo> shaderStages = shaderProgram.stageInfos();

    // 顶点输入优先级：vertexLayout（语义化） > vertexBindings/Attributes（兼容） > 默认 PCUv。
    // 转换后的 vector 保存在本函数内，足以覆盖管线创建调用期。
    std::vector<vk::VertexInputBindingDescription> layoutBindings;
    std::vector<vk::VertexInputAttributeDescription> layoutAttributes;

    const auto defaultBinding    = YalnVertexPCUv::getBindingDescription();
    const auto defaultAttributes = YalnVertexPCUv::getAttributeDescriptions();

    const vk::VertexInputBindingDescription* bindingDescription = &defaultBinding;
    std::uint32_t bindingCount = 1u;
    const vk::VertexInputAttributeDescription* attributeDescriptions = defaultAttributes.data();
    std::uint32_t attributeCount = static_cast<std::uint32_t>(defaultAttributes.size());

    if (m_config.vertexLayout.has_value() && !m_config.vertexLayout->empty())
    {
        layoutBindings   = m_config.vertexLayout->toVkBindings();
        layoutAttributes = m_config.vertexLayout->toVkAttributes();
        bindingDescription   = layoutBindings.data();
        bindingCount         = static_cast<std::uint32_t>(layoutBindings.size());
        attributeDescriptions = layoutAttributes.data();
        attributeCount       = static_cast<std::uint32_t>(layoutAttributes.size());
    }
    else if (!m_config.vertexBindings.empty() && !m_config.vertexAttributes.empty())
    {
        bindingDescription   = m_config.vertexBindings.data();
        bindingCount         = static_cast<std::uint32_t>(m_config.vertexBindings.size());
        attributeDescriptions = m_config.vertexAttributes.data();
        attributeCount       = static_cast<std::uint32_t>(m_config.vertexAttributes.size());
    }

    vk::PipelineVertexInputStateCreateInfo vertexInputInfo(
        {},
        bindingCount, bindingDescription,
        attributeCount, attributeDescriptions);

    vk::PipelineInputAssemblyStateCreateInfo inputAssembly(
        {},
        m_config.topology,
        VK_FALSE);

    // 动态视口 + 裁剪：窗口缩放时无需重建管线
    vk::PipelineDynamicStateCreateInfo dynamicStateInfo{};
    const std::array<vk::DynamicState, 2> dynamicStates = {
        vk::DynamicState::eViewport,
        vk::DynamicState::eScissor
    };
    dynamicStateInfo.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicStateInfo.pDynamicStates    = dynamicStates.data();

    vk::PipelineViewportStateCreateInfo viewportState({}, 1, nullptr, 1, nullptr);

    vk::PipelineRasterizationStateCreateInfo rasterizer(
        {},
        VK_FALSE,
        VK_FALSE,
        m_config.polygonMode,
        m_config.cullMode,
        m_config.frontFace,
        m_config.depthBiasEnable ? VK_TRUE : VK_FALSE,
        m_config.depthBiasConstantFactor,
        m_config.depthBiasClamp,
        m_config.depthBiasSlopeFactor,
        m_config.lineWidth);

    vk::PipelineMultisampleStateCreateInfo multisampling(
        {},
        m_config.samples,
        VK_FALSE,
        1.0f,
        nullptr,
        VK_FALSE,
        VK_FALSE);

    // ---- 颜色混合（单颜色附件）----
    vk::PipelineColorBlendAttachmentState colorBlendAttachment(
        m_config.blendEnable ? VK_TRUE : VK_FALSE,
        m_config.blendSrcColorFactor, m_config.blendDstColorFactor,
        vk::BlendOp::eAdd,
        m_config.blendSrcAlphaFactor, m_config.blendDstAlphaFactor,
        vk::BlendOp::eAdd,
        vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
        vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);

    // 纯深度通道（colorAttachmentCount=0）不提供颜色混合附件
    vk::PipelineColorBlendStateCreateInfo colorBlending(
        {},
        VK_FALSE,
        vk::LogicOp::eCopy,
        m_config.colorAttachmentCount,
        m_config.colorAttachmentCount > 0 ? &colorBlendAttachment : nullptr,
        { 0.0f, 0.0f, 0.0f, 0.0f });

    // ---- 深度模板状态（可选）----
    const vk::PipelineDepthStencilStateCreateInfo depthStencil(
        {},
        m_config.depthTest  ? VK_TRUE : VK_FALSE,
        m_config.depthWrite ? VK_TRUE : VK_FALSE,
        m_config.depthCompareOp,
        VK_FALSE, VK_FALSE,
        {}, {},
        0.0f, 1.0f);
    // 深度附件存在时即使不测试也要给出有效状态结构：renderPass 带深度附件
    // 时 Vulkan 要求 pDepthStencilState 非空（VUID-renderPass-09028）。
    // disabled 状态（test/write=false）对无深度附件的 renderPass 同样合法。

    // ---- 管线布局：描述符集（可空）+ 推常量（可空）----
    std::vector<vk::DescriptorSetLayout> setLayouts;
    if (m_descriptorSetLayout != nullptr)
    {
        setLayouts.push_back(*m_descriptorSetLayout);
    }

    std::vector<vk::PushConstantRange> pushConstantRanges;
    if (m_config.pushConstant.size > 0 && bool(m_config.pushConstant.stageFlags))
    {
        pushConstantRanges.push_back(m_config.pushConstant);
    }

    vk::PipelineLayoutCreateInfo pipelineLayoutInfo(
        {},
        setLayouts,
        pushConstantRanges);

    m_pipelineLayout = vk::raii::PipelineLayout(device.device(), pipelineLayoutInfo);

    vk::GraphicsPipelineCreateInfo pipelineInfo(
        {},
        shaderStages,
        &vertexInputInfo,
        &inputAssembly,
        nullptr,
        &viewportState,
        &rasterizer,
        &multisampling,
        &depthStencil,
        &colorBlending,
        &dynamicStateInfo,
        *m_pipelineLayout,
        renderPass,
        0,
        nullptr,
        -1);

    m_pipeline = vk::raii::Pipeline(device.device(), nullptr, pipelineInfo);
    return m_pipeline != nullptr;
}

bool YalnGraphicsPipeline::create(const IYalnDevice&          device,
                                  const vk::raii::RenderPass& renderPass,
                                  const YalnPipelineConfig&   config)
{
    // 便捷路径：按配置中的路径内建 SPIR-V 着色器程序
    YalnSpirvShaderProgram program(config.vertShaderPath, config.fragShaderPath);
    if (!program.load(device))
    {
        return false;
    }
    return create(device, renderPass, config, program);
}

void YalnGraphicsPipeline::destroy()
{
    m_pipeline            = nullptr;
    m_pipelineLayout      = nullptr;
    m_descriptorSetLayout = nullptr;
}
