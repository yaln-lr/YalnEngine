#include "../include/yalnconfigvalidator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <set>
#include <string>
#include <utility>

#include "../include/yalninterfaces.h"

// ======================== 组合合理性校验 ========================
// 只覆盖"错误组合会导致运行期崩溃/校验层报错"的常见项，
// 并一次性报告所有问题，方便调用方一次改完。
bool YalnConfigValidator::validate(const IYalnDevice&           device,
                                       const IYalnSwapChain&        swapChain,
                                       const YalnRenderPassConfig&  renderPassConfig,
                                       const YalnPipelineConfig&    pipelineConfig,
                                       const YalnRendererConfig&    rendererConfig,
                                       std::vector<std::string>&    issues)
{
    const vk::PhysicalDeviceProperties properties = device.physicalDevice().getProperties();
    const vk::PhysicalDeviceLimits&    limits     = properties.limits;
    const vk::PhysicalDeviceFeatures&  features   = device.physicalDevice().getFeatures();

    // ---- 1. 着色器文件存在、非空、按 4 字节对齐（SPIR-V 要求）----
    const std::string shaderPaths[2] = { pipelineConfig.vertShaderPath, pipelineConfig.fragShaderPath };
    for (size_t i = 0; i < 2; i++)
    {
        std::ifstream file(shaderPaths[i], std::ios::ate | std::ios::binary);
        if (!file.is_open())
        {
            issues.push_back("着色器文件不可读: " + shaderPaths[i]);
            continue;
        }
        const std::streamoff size = file.tellg();
        if (size <= 0)
        {
            issues.push_back("着色器文件为空: " + shaderPaths[i]);
        }
        else if (size % 4 != 0)
        {
            issues.push_back("着色器文件大小不是 4 字节倍数（非法 SPIR-V）: " + shaderPaths[i]);
        }
    }

    // ---- 2. 推常量 ----
    const vk::PushConstantRange& pushConstant = pipelineConfig.pushConstant;
    if (pushConstant.size > 0)
    {
        if (!bool(pushConstant.stageFlags))
        {
            issues.push_back("管线配置：推常量 size>0 但 stageFlags 为空");
        }
        if (pushConstant.size % 4 != 0)
        {
            issues.push_back("管线配置：推常量大小必须是 4 字节倍数 (当前 " + std::to_string(pushConstant.size) + ")");
        }
        if (pushConstant.size > limits.maxPushConstantsSize)
        {
            issues.push_back("管线配置：推常量大小超过设备上限 " + std::to_string(limits.maxPushConstantsSize)
                             + " (当前 " + std::to_string(pushConstant.size) + ")");
        }
    }

    // ---- 3. 描述符绑定：同一绑定位+类型不得重复 ----
    std::set<std::pair<uint32_t, vk::DescriptorType>> seenBindings;
    bool uniformBindingFound = false;
    for (const vk::DescriptorSetLayoutBinding& binding : pipelineConfig.descriptorBindings)
    {
        const auto key = std::make_pair(binding.binding, binding.descriptorType);
        if (!seenBindings.insert(key).second)
        {
            issues.push_back("管线配置：描述符绑定位重复 (binding=" + std::to_string(binding.binding)
                             + ", type=" + vk::to_string(binding.descriptorType) + ")");
        }
        if (binding.binding == rendererConfig.uniformBinding
            && binding.descriptorType == vk::DescriptorType::eUniformBuffer)
        {
            uniformBindingFound = true;
        }
    }

    // ---- 4. 渲染器的 UBO 绑定位必须存在于管线描述符绑定中 ----
    if (!pipelineConfig.descriptorBindings.empty() && !uniformBindingFound)
    {
        issues.push_back("渲染器配置：uniformBinding=" + std::to_string(rendererConfig.uniformBinding)
                         + " 在管线描述符绑定中不存在（或类型不是 eUniformBuffer）");
    }

    // ---- 5. 采样数：渲染通道附件与管线一致，且被设备支持 ----
    if (!(limits.framebufferColorSampleCounts & renderPassConfig.samples))
    {
        issues.push_back("渲染通道配置：采样数不被设备 framebufferColorSampleCounts 支持");
    }
    if (pipelineConfig.samples != renderPassConfig.samples)
    {
        issues.push_back("组合错误：管线采样数必须与渲染通道附件采样数一致 (管线 "
                         + std::to_string(uint32_t(pipelineConfig.samples)) + " vs 渲染通道 "
                         + std::to_string(uint32_t(renderPassConfig.samples)) + ")");
    }

    // ---- 6. 深度：渲染通道与管线必须一致，且设备支持深度格式 ----
    if (renderPassConfig.enableDepth)
    {
        bool depthFormatSupported = false;
        const vk::Format depthCandidates[3] = {
            vk::Format::eD32Sfloat, vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint
        };
        for (const vk::Format format : depthCandidates)
        {
            const vk::FormatProperties props = device.physicalDevice().getFormatProperties(format);
            if (props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment)
            {
                depthFormatSupported = true;
                break;
            }
        }
        if (!depthFormatSupported)
        {
            issues.push_back("渲染通道配置：enableDepth=true 但设备不支持任何常用深度格式");
        }
    }
    if ((pipelineConfig.depthTest || pipelineConfig.depthWrite) && !renderPassConfig.enableDepth)
    {
        issues.push_back("组合错误：管线启用深度测试/写入，但渲染通道未启用深度附件");
    }

    // ---- 6.5 顶点布局：若设置则必须合法 ----
    if (pipelineConfig.vertexLayout.has_value())
    {
        std::string vertexReason;
        if (!pipelineConfig.vertexLayout->validate(&vertexReason))
        {
            issues.push_back("管线配置：顶点布局非法 - " + vertexReason);
        }
    }

    // ---- 7. 同时飞行帧数 ∈ [1, 交换链图像数量] ----
    const uint32_t imageCount = static_cast<uint32_t>(swapChain.images().size());
    if (rendererConfig.maxFramesInFlight < 1)
    {
        issues.push_back("渲染器配置：maxFramesInFlight 必须 ≥ 1");
    }
    if (rendererConfig.maxFramesInFlight > imageCount)
    {
        issues.push_back("渲染器配置：maxFramesInFlight (" + std::to_string(rendererConfig.maxFramesInFlight)
                         + ") 超过交换链图像数量 (" + std::to_string(imageCount) + ")");
    }

    // ---- 8. 设备特性 ----
    if (pipelineConfig.polygonMode != vk::PolygonMode::eFill && !features.fillModeNonSolid)
    {
        issues.push_back("管线配置：polygonMode 非 Fill 需要 fillModeNonSolid 特性，当前设备不支持");
    }
    if (pipelineConfig.lineWidth > 1.0f && !features.wideLines)
    {
        issues.push_back("管线配置：lineWidth>1 需要 wideLines 特性，当前设备不支持");
    }

    // ---- 9. 清除色：非有限值视为配置错误 ----
    for (const float channel : rendererConfig.clearColor)
    {
        if (!std::isfinite(channel))
        {
            issues.push_back("渲染器配置：清除色包含非有限值");
            break;
        }
    }

    return issues.empty();
}
