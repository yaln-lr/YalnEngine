#include "../include/yalnlog.h"
#include "../include/yalnforwardpipeline.h"
#include "../include/yalnforwardpass.h"
#include "../include/yalninterfaces.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <utility>

YalnForwardFramePipeline::YalnForwardFramePipeline()
{
    // 方案 A：主渲染 Pass + 叠加材质 Pass（Outline）。
    // 叠加 Pass 常驻但无开关：没有叠加材质时它不录制任何命令。
    addPass(std::make_unique<YalnForwardOpaquePass>());
    addPass(std::make_unique<YalnMaterialOverlayPass>(YalnPassKind::Outline));
}

bool YalnForwardFramePipeline::initialize(const IYalnDevice& device,
                                          const IYalnSwapChain& swapChain)
{
    m_device = &device;
    m_swapChain = &swapChain;

    for (const auto& pass : m_passes)
    {
        if (pass != nullptr && !pass->initialize(device, swapChain))
        {
            YalnLog::error() << "[YalnForwardFramePipeline] Pass 初始化失败: "
                      << pass->name() << std::endl;
            return false;
        }
    }
    return true;
}

void YalnForwardFramePipeline::shutdown()
{
    for (const auto& pass : m_passes)
    {
        if (pass != nullptr)
        {
            pass->shutdown();
        }
    }
    m_device = nullptr;
    m_swapChain = nullptr;
}

bool YalnForwardFramePipeline::recreate(const IYalnSwapChain& swapChain)
{
    m_swapChain = &swapChain;

    for (const auto& pass : m_passes)
    {
        if (pass != nullptr && !pass->recreate(swapChain))
        {
            YalnLog::error() << "[YalnForwardFramePipeline] Pass 重建失败: "
                      << pass->name() << std::endl;
            return false;
        }
    }
    return true;
}

void YalnForwardFramePipeline::record(const YalnFrameContext& context)
{
    if (context.commandBuffer == VK_NULL_HANDLE ||
        context.swapChain == nullptr ||
        context.renderPass == nullptr ||
        context.rendererConfig == nullptr)
    {
        return;
    }

    const auto& framebuffers = context.renderPass->framebuffers();
    if (context.imageIndex >= framebuffers.size())
    {
        return;
    }

    // 默认 Forward 拥有主渲染通道：清屏 + 深度，随后按顺序执行 Pass。
    const vk::Extent2D extent = context.swapChain->extent();
    const vk::ClearColorValue clearColor(context.rendererConfig->clearColor);

    std::array<vk::ClearValue, 2> clearValues = {
        vk::ClearValue(clearColor),
        vk::ClearValue(vk::ClearDepthStencilValue(1.0f, 0))
    };
    const uint32_t clearCount = context.renderPass->hasDepth() ? 2u : 1u;

    const vk::RenderPassBeginInfo renderPassInfo(
        *context.renderPass->handle(),
        *framebuffers[context.imageIndex],
        { { 0, 0 }, extent },
        clearCount,
        clearValues.data());

    context.commandBuffer.beginRenderPass(renderPassInfo, vk::SubpassContents::eInline);

    const vk::Viewport viewport(0.0f, 0.0f,
                                static_cast<float>(extent.width),
                                static_cast<float>(extent.height),
                                0.0f, 1.0f);
    context.commandBuffer.setViewport(0, viewport);

    const auto recordPasses = [&](const YalnMaterialOverride* override)
    {
        // 构造局部上下文副本：drawItems / pipelines 等指针共享，只替换材质覆盖
        YalnFrameContext passContext = context;
        passContext.materialOverride = override;
        for (const auto& pass : m_passes)
        {
            if (pass != nullptr)
            {
                pass->record(passContext);
            }
        }
    };

    if (m_split.has_value() && m_split->enabled && extent.width > 1)
    {
        // 两遍共享同一个 viewport；只用 scissor 限制写入范围。
        // 左遍绘制时右半深度保持 clear 值，右遍绘制不会读到左遍的深度。
        const float clampedX = std::clamp(m_split->splitX, 0.0f, 1.0f);
        const uint32_t splitPixel = std::max<uint32_t>(
            1, std::min<uint32_t>(extent.width - 1,
                                  static_cast<uint32_t>(clampedX * extent.width)));

        // 左半 [0, splitPixel)
        const vk::Rect2D leftScissor({ 0, 0 }, { splitPixel, extent.height });
        context.commandBuffer.setScissor(0, leftScissor);
        recordPasses(&m_split->left);

        // 右半 [splitPixel, width)
        const vk::Rect2D rightScissor({ static_cast<int32_t>(splitPixel), 0 },
                                      { extent.width - splitPixel, extent.height });
        context.commandBuffer.setScissor(0, rightScissor);
        recordPasses(&m_split->right);
    }
    else
    {
        context.commandBuffer.setScissor(0, vk::Rect2D({ 0, 0 }, extent));
        recordPasses(nullptr);
    }

    context.commandBuffer.endRenderPass();
}

void YalnForwardFramePipeline::addPass(std::unique_ptr<IYalnFramePass> pass)
{
    if (pass == nullptr)
    {
        return;
    }

    // 已初始化时立即初始化新 Pass，支持运行期追加无资源/可延迟资源的 Pass。
    if (m_device != nullptr && m_swapChain != nullptr)
    {
        if (!pass->initialize(*m_device, *m_swapChain))
        {
            YalnLog::error() << "[YalnForwardFramePipeline] 新增 Pass 初始化失败，已忽略: "
                      << pass->name() << std::endl;
            return;
        }
    }

    m_passes.push_back(std::move(pass));
}
