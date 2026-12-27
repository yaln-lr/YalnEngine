#include "../include/yalnlog.h"
#include "../include/yalnrenderer.h"
#include "../include/yalndevice.h"
#include "../include/yalnswapchain.h"
#include "../include/yalnrenderpass.h"
#include "../include/yalngraphicspipeline.h"
#include "../include/yalnscene.h"
#include "../include/yalnmesh.h"
#include "../include/yalnframe.h"
#include "../include/yalnforwardpipeline.h"
#include "../include/yalnshadow.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <utility>

YalnRenderer::~YalnRenderer() = default;

// ======================== 初始化 ========================

bool YalnRenderer::initialize(const IYalnDevice&        device,
                              const IYalnSwapChain&     swapChain,
                              const IYalnPipeline&      pipeline,
                              const YalnRendererConfig& config)
{
    m_device    = &device;
    m_swapChain = &swapChain;
    m_config    = config;

    // 同时飞行帧数不能超过交换链图像数量（防御性钳制，组合校验在 YalnView）
    m_maxFramesInFlight = std::clamp(config.maxFramesInFlight, 1u,
                                     static_cast<uint32_t>(swapChain.images().size()));

    if (!createCommandPool())                          return false;

    // 采样器总数（贴图槽 + 阴影贴图）vs 设备每阶段上限（超出时管线布局创建失败）
    const auto samplerLimit = device.physicalDevice().getProperties().limits
                                 .maxPerStageDescriptorSamplers;
    if (samplerLimit < YALN_MAX_TEXTURE_SLOTS + 1)
    {
        YalnLog::error() << "YalnRenderer: 设备 maxPerStageDescriptorSamplers=" << samplerLimit
                  << " < 所需采样器数 " << (YALN_MAX_TEXTURE_SLOTS + 1)
                  << "（贴图槽 + 阴影），管线可能创建失败" << std::endl;
    }

    // 槽 0 白色兜底纹理（描述符写入依赖它；须在 createDescriptorSets 之前就绪）
    if (!m_resources.textures().ensureWhiteFallback(device, m_commandPool))
    {
        return false;
    }

    // 帧级策略先初始化：它持有的阴影贴图需被描述符集引用（createDescriptorSets 查询）
    if (m_framePipeline == nullptr)
    {
        m_framePipeline = std::make_unique<YalnForwardFramePipeline>();
    }
    m_framePipeline->setShadowConfig(config.shadow);
    if (!m_framePipeline->initialize(device, swapChain))
    {
        return false;
    }

    if (!createUniformBuffers(swapChain))              return false;
    if (!createDescriptorPool(swapChain))              return false;
    if (!createDescriptorSets(swapChain, pipeline))    return false;
    if (!createCommandBuffers(swapChain))              return false;
    if (!createSyncObjects(swapChain))                 return false;

    // 默认 PSO 句柄 0：登记 YalnView 持有的默认管线（不接管所有权）
    m_resources.psos().clear();
    const YalnPipelineHandle defaultPipeline =
        m_resources.registerExternalPso(pipeline, "Default");

    // 默认材质句柄 0：白色乘色 + 默认管线 + 参与全部 Pass
    m_resources.materials().clear();
    m_resources.ensureDefaultMaterial(defaultPipeline);

    m_currentFrame = 0;
    m_initialized  = true;
    return true;
}

bool YalnRenderer::recreate(const IYalnSwapChain& swapChain, const IYalnPipeline& pipeline)
{
    if (!m_initialized)
    {
        return false;
    }

    m_swapChain = &swapChain;

    m_device->waitIdle();
    destroyFrameResources();

    if (!createUniformBuffers(swapChain))           return false;
    if (!createDescriptorPool(swapChain))           return false;
    if (!createDescriptorSets(swapChain, pipeline)) return false;
    if (!createCommandBuffers(swapChain))           return false;
    if (!createSyncObjects(swapChain))              return false;

    // 默认管线可能已被替换：库为空时补登记
    if (m_resources.psos().size() == 0)
    {
        const YalnPipelineHandle defaultPipeline =
            m_resources.registerExternalPso(pipeline, "Default");
        m_resources.ensureDefaultMaterial(defaultPipeline);
    }

    if (m_framePipeline != nullptr && !m_framePipeline->recreate(swapChain))
    {
        return false;
    }

    m_currentFrame = 0;
    return true;
}

void YalnRenderer::shutdown()
{
    if (m_device != nullptr)
    {
        m_device->waitIdle();
    }

    if (m_framePipeline != nullptr)
    {
        m_framePipeline->shutdown();
        m_framePipeline.reset();
    }

    destroyFrameResources();
    m_resources.clear();
    m_commandPool = nullptr;
    m_swapChain = nullptr;
    m_initialized = false;
}

bool YalnRenderer::setFramePipeline(std::unique_ptr<IYalnFramePipeline>&& pipeline)
{
    if (pipeline == nullptr)
    {
        return false;
    }

    // 初始化后热替换：先确认新策略可初始化，再切换并关闭旧策略
    if (m_initialized && m_device != nullptr && m_swapChain != nullptr)
    {
        m_device->waitIdle();
        if (!pipeline->initialize(*m_device, *m_swapChain))
        {
            return false;
        }
        if (m_framePipeline != nullptr)
        {
            m_framePipeline->shutdown();
        }
        m_framePipeline = std::move(pipeline);
        writeShadowBinding();
        return true;
    }

    // 初始化前注入：保存，initialize() 时统一初始化
    if (m_framePipeline != nullptr)
    {
        m_framePipeline->shutdown();
    }
    m_framePipeline = std::move(pipeline);
    return true;
}

IYalnFramePipeline* YalnRenderer::framePipeline() const
{
    return m_framePipeline.get();
}

bool YalnRenderer::createCommandPool()
{
    const vk::CommandPoolCreateInfo poolInfo(
        vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
        m_device->queueFamilies().graphicsFamily.value());

    m_commandPool = vk::raii::CommandPool(m_device->device(), poolInfo);
    return m_commandPool != nullptr;
}

bool YalnRenderer::createUniformBuffers(const IYalnSwapChain& swapChain)
{
    const vk::DeviceSize bufferSize = sizeof(YalnFrameUniform);

    m_uniformBuffers.clear();
    m_uniformBuffers.resize(swapChain.images().size());

    for (auto& uniformBuffer : m_uniformBuffers)
    {
        if (!uniformBuffer.create(*m_device, bufferSize,
                                  vk::BufferUsageFlagBits::eUniformBuffer,
                                  vk::MemoryPropertyFlagBits::eHostVisible |
                                  vk::MemoryPropertyFlagBits::eHostCoherent))
        {
            return false;
        }
    }

    return true;
}

bool YalnRenderer::createDescriptorPool(const IYalnSwapChain& swapChain)
{
    const uint32_t imageCount = static_cast<uint32_t>(swapChain.images().size());

    const std::array<vk::DescriptorPoolSize, 2> poolSizes = {{
        { vk::DescriptorType::eUniformBuffer, imageCount },
        // 贴图采样器数组（YALN_MAX_TEXTURE_SLOTS 槽）+ 阴影贴图（1 槽）
        { vk::DescriptorType::eCombinedImageSampler,
          imageCount * (YALN_MAX_TEXTURE_SLOTS + 1) }
    }};

    const vk::DescriptorPoolCreateInfo poolInfo(
        vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
        imageCount,
        static_cast<uint32_t>(poolSizes.size()),
        poolSizes.data());

    m_descriptorPool = vk::raii::DescriptorPool(m_device->device(), poolInfo);
    return m_descriptorPool != nullptr;
}

bool YalnRenderer::createDescriptorSets(const IYalnSwapChain& swapChain, const IYalnPipeline& pipeline)
{
    m_descriptorSets.clear();

    // 管线未定义描述符布局：跳过描述符创建（录制时也不再绑定）
    if (!pipeline.hasDescriptorSets())
    {
        return true;
    }

    const size_t imageCount = swapChain.images().size();
    if (m_uniformBuffers.size() != imageCount)
    {
        return false;
    }

    const std::vector<vk::DescriptorSetLayout> layouts(imageCount, *pipeline.descriptorSetLayout());

    const vk::DescriptorSetAllocateInfo allocInfo(
        *m_descriptorPool,
        static_cast<uint32_t>(layouts.size()),
        layouts.data());

    m_descriptorSets = m_device->device().allocateDescriptorSets(allocInfo);

    for (size_t i = 0; i < m_descriptorSets.size(); i++)
    {
        const vk::DescriptorBufferInfo bufferInfo(
            m_uniformBuffers[i].handle(),
            0,
            sizeof(YalnFrameUniform));

        const std::array<vk::WriteDescriptorSet, 1> descriptorWrites = {
            vk::WriteDescriptorSet(
                *m_descriptorSets[i],
                m_config.uniformBinding, 0, 1,
                vk::DescriptorType::eUniformBuffer,
                nullptr,
                &bufferInfo,
                nullptr)
        };

        m_device->device().updateDescriptorSets(descriptorWrites, {});
    }

    // 贴图采样器数组（binding = samplerArrayBinding）：所有槽位写入有效纹理
    writeSamplerSlots();
    // 阴影深度贴图（binding = shadowMapBinding）
    writeShadowBinding();

    return true;
}

void YalnRenderer::writeShadowBinding()
{
    if (m_descriptorSets.empty() || m_framePipeline == nullptr)
    {
        return;
    }
    const YalnShadowMap* shadowMap = m_framePipeline->shadowMap();
    if (shadowMap == nullptr || !shadowMap->isValid())
    {
        return;
    }

    const vk::DescriptorImageInfo imageInfo(
        *shadowMap->sampler(),
        *shadowMap->view(),
        vk::ImageLayout::eShaderReadOnlyOptimal);

    std::vector<vk::WriteDescriptorSet> writes;
    writes.reserve(m_descriptorSets.size());
    for (auto& set : m_descriptorSets)
    {
        writes.push_back(vk::WriteDescriptorSet(
            *set,
            m_config.shadowMapBinding, 0, 1,
            vk::DescriptorType::eCombinedImageSampler,
            &imageInfo,
            nullptr,
            nullptr));
    }

    m_device->device().updateDescriptorSets(writes, {});
}

void YalnRenderer::setShadowConfig(const YalnShadowConfig& cfg)
{
    m_config.shadow = cfg;
    if (m_framePipeline != nullptr)
    {
        if (m_device != nullptr)
        {
            m_device->waitIdle();
        }
        m_framePipeline->setShadowConfig(cfg);
        // 分辨率可能触发阴影贴图重建，重新写入描述符集
        writeShadowBinding();
    }
}

void YalnRenderer::writeSamplerSlots()
{
    if (m_descriptorSets.empty() || m_resources.textures().empty())
    {
        return;
    }

    // 每槽位一个 DescriptorImageInfo（空槽 → 槽 0 白色兜底纹理）
    std::vector<vk::DescriptorImageInfo> imageInfos;
    imageInfos.reserve(YALN_MAX_TEXTURE_SLOTS);
    for (uint32_t slot = 0; slot < YALN_MAX_TEXTURE_SLOTS; slot++)
    {
        const YalnTexture* texture = m_resources.textures().textureForSlot(slot);
        if (texture == nullptr)
        {
            return;   // 兜底纹理未就绪（不应发生，initialize 已保证）
        }
        imageInfos.push_back(vk::DescriptorImageInfo(
            *texture->sampler(),
            *texture->view(),
            vk::ImageLayout::eShaderReadOnlyOptimal));
    }

    std::vector<vk::WriteDescriptorSet> writes;
    writes.reserve(m_descriptorSets.size());
    for (auto& set : m_descriptorSets)
    {
        writes.push_back(vk::WriteDescriptorSet(
            *set,
            m_config.samplerArrayBinding, 0,
            static_cast<uint32_t>(imageInfos.size()),
            vk::DescriptorType::eCombinedImageSampler,
            imageInfos.data(),
            nullptr,
            nullptr));
    }

    m_device->device().updateDescriptorSets(writes, {});
}

YalnTextureHandle YalnRenderer::createTexture(const YalnTextureDesc& desc)
{
    if (!m_initialized)
    {
        return YALN_INVALID_TEXTURE;
    }

    const YalnTextureHandle handle =
        m_resources.createTexture(*m_device, m_commandPool, desc);
    if (handle.valid())
    {
        // 已存在的描述符集立即更新该槽位（下一帧即可采样）
        writeSamplerSlots();
    }
    return handle;
}

bool YalnRenderer::createCommandBuffers(const IYalnSwapChain& swapChain)
{
    m_commandBuffers.clear();

    const vk::CommandBufferAllocateInfo allocInfo(
        *m_commandPool,
        vk::CommandBufferLevel::ePrimary,
        static_cast<uint32_t>(swapChain.images().size()));

    m_commandBuffers = m_device->device().allocateCommandBuffers(allocInfo);
    return !m_commandBuffers.empty();
}

bool YalnRenderer::createSyncObjects(const IYalnSwapChain& swapChain)
{
    const size_t imageCount = swapChain.images().size();

    m_imageAvailableSemaphores.clear();
    m_renderFinishedSemaphores.clear();
    m_inFlightFences.clear();
    m_imagesInFlight.assign(imageCount, VK_NULL_HANDLE);

    const vk::SemaphoreCreateInfo semaphoreInfo{};
    const vk::FenceCreateInfo     fenceInfo(vk::FenceCreateFlagBits::eSignaled);

    // 每个交换链图像一对信号量，避免复用冲突
    for (size_t i = 0; i < imageCount; i++)
    {
        m_imageAvailableSemaphores.emplace_back(m_device->device(), semaphoreInfo);
        m_renderFinishedSemaphores.emplace_back(m_device->device(), semaphoreInfo);
    }

    // 栅栏只需要同时飞行的帧数
    for (size_t i = 0; i < m_maxFramesInFlight; i++)
    {
        m_inFlightFences.emplace_back(m_device->device(), fenceInfo);
    }

    return true;
}

void YalnRenderer::destroyFrameResources()
{
    m_descriptorSets.clear();
    m_commandBuffers.clear();
    m_uniformBuffers.clear();

    m_descriptorPool = nullptr;

    m_imageAvailableSemaphores.clear();
    m_renderFinishedSemaphores.clear();
    m_inFlightFences.clear();
    m_imagesInFlight.clear();
}

// ======================== 帧循环 ========================

YalnFrameResult YalnRenderer::drawFrame(const IYalnSwapChain&  swapChain,
                                        const IYalnRenderPass& renderPass,
                                        const YalnFrameInput&  input)
{
    if (!m_initialized || input.camera == nullptr || input.drawItems == nullptr)
    {
        return FrameResult::NotReady;
    }

    YalnCamera& camera = *input.camera;

    // 管线的选择已下沉到材质/管线库（见 YalnForwardPass）

    // 空场景也继续渲染：让 FramePipeline 执行 beginRenderPass(clearColor) 清屏，
    // drawItems 为空时自然跳过所有 draw call。这样未加载场景时背景显示
    // rendererConfig.clearColor，而不是窗口默认底色。
    if (renderPass.framebuffers().empty())
    {
        return FrameResult::NotReady;
    }

    const auto& device = m_device->device();

    // 等待本帧栅栏
    auto& fence = m_inFlightFences[m_currentFrame];
    const auto waitResult = device.waitForFences({ *fence }, VK_TRUE, std::numeric_limits<uint64_t>::max());
    if (waitResult != vk::Result::eSuccess)
    {
        YalnLog::error() << "waitForFences failed" << std::endl;
        return FrameResult::Failed;
    }

    // 获取交换链图像。
    // 超时必须有限：若交换链图像被占用殆尽（异常场景），UINT64_MAX 会让
    // acquire 永久阻塞、GUI 线程假死（VUID-vkAcquireNextImageKHR-surface-07783）。
    auto [acquireResult, imageIndex] = swapChain.handle().acquireNextImage(
        250'000'000u,   // 250ms：正常帧 <16ms，超时视为本帧跳过
        *m_imageAvailableSemaphores[m_currentFrame],
        VK_NULL_HANDLE);

    if (acquireResult == vk::Result::eErrorOutOfDateKHR)
    {
        // 未取得图像、信号量未置位——可安全跳过，由调用方重建交换链
        return FrameResult::SwapChainOutOfDate;
    }
    if (acquireResult == vk::Result::eTimeout)
    {
        // 图像暂时不可用（未取得图像、信号量未置位）——跳过本帧，下帧重试
        return FrameResult::NotReady;
    }

    // eSuboptimalKHR：图像已取得、信号量已置位——不能像 OutOfDate 那样跳过！
    // 跳过会泄漏图像与 signaled 信号量，防抖期间图像耗尽后 acquire 永久阻塞。
    // 正确做法：本帧照常渲染并 present 归还图像，返回值再报告给调用方重建。
    const bool suboptimal = (acquireResult == vk::Result::eSuboptimalKHR);

    // 更新 uniform：投影视图矩阵 + 相机位置 + 灯光打包
    YalnFrameUniform ubo{};
    ubo.proj_view_mat = camera.getMatrix();
    ubo.camera_pos    = glm::vec4(camera.getPosition(), 0.0f);

    // 环境光兜底：场景树没有环境光节点时给一点底色，避免全黑
    ubo.ambient = input.lights && input.lights->hasAmbient
        ? input.lights->ambient
        : glm::vec4(0.25f, 0.25f, 0.28f, 0.0f);

    uint32_t lightCount = 0;
    if (input.lights)
    {
        for (const auto& gpu : input.lights->dynamicLights)
        {
            if (lightCount >= YALN_MAX_LIGHTS)
            {
                YalnLog::error() << "YalnRenderer: 动态光源超过上限 " << YALN_MAX_LIGHTS
                          << "，多余的已被忽略" << std::endl;
                break;
            }
            ubo.lights[lightCount++] = gpu;
        }
    }
    ubo.counts = glm::ivec4(static_cast<int>(lightCount), -1, 0, 0);

    // 阴影：挑第一盏方向光计算光空间矩阵，并写入 UBO 与帧上下文
    //（阴影 Pass 与主光照计算共用同一矩阵，杜绝两侧不一致）
    YalnShadowFrameState shadowState;
    const YalnShadowConfig& shadowCfg = m_config.shadow;
    if (shadowCfg.enabled && input.lights)
    {
        const YalnGPULight* shadowLight = YalnShadowConfig::findShadowLight(*input.lights);
        if (shadowLight != nullptr)
        {
            // 记录该光源在打包后的 lights[] 中的索引，供片段着色器精确施加阴影
            for (uint32_t i = 0; i < lightCount; ++i)
            {
                if (ubo.lights[i].params.w == shadowLight->params.w &&
                    ubo.lights[i].direction == shadowLight->direction)
                {
                    ubo.counts.y = static_cast<int>(i);
                    break;
                }
            }
            shadowState.lightSpaceMatrix =
                YalnShadowConfig::computeLightSpaceMatrix(*shadowLight, shadowCfg);
            shadowState.enabled = true;
        }
    }
    ubo.shadowMatrix = shadowState.lightSpaceMatrix;
    ubo.shadowParams = glm::vec4(
        shadowState.enabled ? 1.0f : 0.0f,
        shadowCfg.normalBias,
        shadowCfg.pcfSpread,
        1.0f / static_cast<float>(std::max<uint32_t>(1, shadowCfg.mapSize)));
    ubo.debugParams = glm::vec4(static_cast<float>(m_config.debugView), 0.0f, 0.0f, 0.0f);

    m_uniformBuffers[imageIndex].write(&ubo, sizeof(ubo));

    // 录制
    recordCommandBuffer(*m_commandBuffers[imageIndex], imageIndex,
                        swapChain, renderPass, input, shadowState);

    // 该图像是否仍被旧帧使用
    if (m_imagesInFlight[imageIndex] != VK_NULL_HANDLE)
    {
        const std::array<vk::Fence, 1> fences = { m_imagesInFlight[imageIndex] };
        (void)device.waitForFences(fences, VK_TRUE, std::numeric_limits<uint64_t>::max());
    }
    m_imagesInFlight[imageIndex] = *fence;

    device.resetFences({ *fence });

    const std::array<vk::PipelineStageFlags, 1> waitStages = {
        vk::PipelineStageFlagBits::eColorAttachmentOutput
    };

    const vk::SubmitInfo submitInfo(
        1, &*m_imageAvailableSemaphores[m_currentFrame],
        waitStages.data(),
        1, &*m_commandBuffers[imageIndex],
        1, &*m_renderFinishedSemaphores[imageIndex]);

    m_device->graphicsQueue().submit(submitInfo, *fence);

    const std::array<vk::SwapchainKHR, 1> swapChains = { *swapChain.handle() };
    const vk::PresentInfoKHR presentInfo(
        1, &*m_renderFinishedSemaphores[imageIndex],
        static_cast<uint32_t>(swapChains.size()),
        swapChains.data(),
        &imageIndex);

    // present 的错误码可能以异常形式抛出（vulkan-hpp 行为），无论哪种形式，
    // 图像都已提交归还，只需报告调用方重建
    vk::Result presentResult = vk::Result::eSuccess;
    try
    {
        presentResult = m_device->presentQueue().presentKHR(presentInfo);
    }
    catch (const vk::OutOfDateKHRError&)
    {
        presentResult = vk::Result::eErrorOutOfDateKHR;
    }
    catch (const vk::SystemError& e)
    {
        YalnLog::error() << "[YalnRenderer] present exception: " << e.what() << std::endl;
        presentResult = vk::Result::eErrorOutOfDateKHR;
    }

    m_currentFrame = (m_currentFrame + 1) % m_maxFramesInFlight;

    if (suboptimal
        || presentResult == vk::Result::eErrorOutOfDateKHR
        || presentResult == vk::Result::eSuboptimalKHR)
    {
        return FrameResult::SwapChainOutOfDate;
    }

    return FrameResult::Rendered;
}

void YalnRenderer::recordCommandBuffer(vk::CommandBuffer       commandBuffer,
                                       uint32_t                imageIndex,
                                       const IYalnSwapChain&   swapChain,
                                       const IYalnRenderPass&  renderPass,
                                       const YalnFrameInput&   input,
                                       const YalnShadowFrameState& shadowState)
{
    commandBuffer.reset();

    const vk::CommandBufferBeginInfo beginInfo{};
    commandBuffer.begin(beginInfo);

    if (m_framePipeline != nullptr)
    {
        YalnFrameContext context;
        context.commandBuffer  = commandBuffer;
        context.imageIndex     = imageIndex;
        context.swapChain      = &swapChain;
        context.renderPass     = &renderPass;
        context.drawItems      = input.drawItems;
        context.camera         = input.camera;
        context.rendererConfig = &m_config;
        context.pipelines      = &m_resources.psos();
        context.materials      = &m_resources.materials();
        context.shadow         = shadowState;

        // 太阳图标方向独立于阴影开关：只要场景有平行光即可标识其位置
        if (input.lights != nullptr)
        {
            const YalnGPULight* sun = YalnShadowConfig::findShadowLight(*input.lights);
            if (sun != nullptr)
            {
                context.sunTowardLight = -glm::vec3(sun->direction);
                context.hasSun = true;
            }
        }

        if (!m_descriptorSets.empty() && imageIndex < m_descriptorSets.size())
        {
            context.frameDescriptorSet = *m_descriptorSets[imageIndex];
        }

        m_framePipeline->record(context);
    }

    commandBuffer.end();
}
