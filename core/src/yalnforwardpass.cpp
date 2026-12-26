#include "../include/yalnforwardpass.h"
#include "../include/yalnlog.h"
#include "../include/yalnframe.h"
#include "../include/yalninterfaces.h"
#include "../include/yalnmateriallibrary.h"
#include "../include/yalnpipelinelibrary.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

namespace
{
struct ResolvedItem
{
    const YalnDrawItem* item = nullptr;
    const YalnMaterial* material = nullptr;
    YalnMaterialHandle materialHandle = YALN_INVALID_MATERIAL;
    const IYalnPipeline* pipeline = nullptr;
    YalnPipelineHandle pipelineHandle = YALN_DEFAULT_PIPELINE;
};

enum class MaterialSource
{
    Primary,   // item.material
    Overlay    // item.overlayMaterials[]
};

// OpaquePass 与 MaterialOverlayPass 共用的批处理实现。
// 两者在 Vulkan 层共享同一个 RenderPass，只是数据来源和 passMask 不同。
void recordMaterialPass(const YalnFrameContext& context,
                        YalnPassKind           pass,
                        MaterialSource         source)
{
    if (context.commandBuffer == VK_NULL_HANDLE || context.drawItems == nullptr)
    {
        return;
    }

    // 复用缓冲：录制是单线程的，thread_local 避免每帧重新分配
    static thread_local std::vector<ResolvedItem> resolved;
    resolved.clear();

    auto resolve = [&](const YalnDrawItem& item, YalnMaterialHandle handle)
    {
        if (item.gpuMesh == nullptr || !item.passMask.contains(pass))
        {
            return;
        }

        const YalnMaterial* material = nullptr;
        YalnMaterialHandle materialHandle = handle;
        if (context.materials != nullptr)
        {
            material = context.materials->get(handle);
            if (material == nullptr)
            {
                if (source == MaterialSource::Overlay)
                {
                    // 无效叠加材质：直接跳过，不回退默认材质（否则会意外重画一遍）
                    return;
                }
                material = context.materials->get(YALN_DEFAULT_MATERIAL);
                materialHandle = YALN_DEFAULT_MATERIAL;
            }
        }

        // 材质自身的 passMask 同样必须包含当前 Pass 位
        if (material != nullptr && !material->passMask().contains(pass))
        {
            return;
        }

        // pipelineOverride 仅主材质路径 honor；叠加材质完全由材质自身决定。
        YalnPipelineHandle pipelineHandle = YALN_INVALID_PIPELINE;
        if (source == MaterialSource::Primary)
        {
            pipelineHandle = item.pipelineOverride;
        }
        if (pipelineHandle == YALN_INVALID_PIPELINE)
        {
            pipelineHandle = material != nullptr
                ? material->pipelineForPass(pass)
                : YALN_DEFAULT_PIPELINE;
        }

        const IYalnPipeline* pipeline = context.pipelines != nullptr
            ? context.pipelines->get(pipelineHandle)
            : nullptr;
        YalnPipelineHandle resolvedHandle = pipelineHandle;

        if (pipeline == nullptr && context.pipelines != nullptr)
        {
            pipeline = context.pipelines->get(YALN_DEFAULT_PIPELINE);
            resolvedHandle = YALN_DEFAULT_PIPELINE;
        }

        if (pipeline == nullptr || !pipeline->isValid())
        {
            return;
        }

        ResolvedItem entry;
        entry.item           = &item;
        entry.material       = material;
        entry.materialHandle = materialHandle;
        entry.pipeline       = pipeline;
        entry.pipelineHandle = resolvedHandle;
        resolved.push_back(entry);
    };

    // 材质覆盖：分屏时同一份 drawItems 渲染两遍，每遍用不同模式材质。
    // 覆盖只在录制时替换解析结果，不修改场景树 / 绘制项本身。
    const YalnMaterialOverride* override = context.materialOverride;
    const bool usePrimaryOverride = override != nullptr && override->primary.valid();
    const bool useOverlayOverride = override != nullptr && override->overlayCount > 0;

    for (const YalnDrawItem& item : *context.drawItems)
    {
        if (source == MaterialSource::Primary)
        {
            resolve(item, usePrimaryOverride ? override->primary : item.material);
        }
        else if (useOverlayOverride)
        {
            for (std::uint8_t i = 0; i < override->overlayCount; ++i)
            {
                resolve(item, override->overlays[i]);
            }
        }
        else
        {
            for (std::uint8_t i = 0; i < item.overlayCount; ++i)
            {
                resolve(item, item.overlayMaterials[i]);
            }
        }
    }

    if (resolved.empty())
    {
        return;
    }

    // 批处理：pipeline → material → mesh
    std::sort(resolved.begin(), resolved.end(),
              [](const ResolvedItem& a, const ResolvedItem& b)
              {
                  if (a.pipelineHandle != b.pipelineHandle)
                  {
                      return a.pipelineHandle < b.pipelineHandle;
                  }
                  if (a.materialHandle != b.materialHandle)
                  {
                      return a.materialHandle < b.materialHandle;
                  }
                  return std::less<const YalnGpuMesh*>()(a.item->gpuMesh, b.item->gpuMesh);
              });

    // 按批绘制（渲染通道已由 FramePipeline 开始）
    const IYalnPipeline* boundPipeline = nullptr;
    const YalnGpuMesh*   boundMesh     = nullptr;

    for (const ResolvedItem& entry : resolved)
    {
        const YalnDrawItem& item = *entry.item;
        const IYalnPipeline& pipeline = *entry.pipeline;

        if (&pipeline != boundPipeline)
        {
            context.commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics,
                                               *pipeline.handle());

            if (context.frameDescriptorSet != VK_NULL_HANDLE && pipeline.hasDescriptorSets())
            {
                context.commandBuffer.bindDescriptorSets(
                    vk::PipelineBindPoint::eGraphics,
                    *pipeline.layout(),
                    0,
                    context.frameDescriptorSet,
                    {});
            }

            boundPipeline = &pipeline;
            boundMesh     = nullptr;
        }

        if (item.gpuMesh != boundMesh)
        {
            context.commandBuffer.bindVertexBuffers(
                0, { item.gpuMesh->vertexBuffer.handle() }, { 0 });
            context.commandBuffer.bindIndexBuffer(
                item.gpuMesh->indexBuffer.handle(), 0, vk::IndexType::eUint32);
            boundMesh = item.gpuMesh;
        }

        if (pipeline.hasPushConstants())
        {
            YalnMaterialPushConstants constants;
            constants.world = item.world;
            constants.baseColor = entry.material != nullptr
                ? entry.material->baseColor()
                : glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);

            // 材质表面参数：贴图槽位（无效 → 槽 0 白色兜底）+ 高光 + UV 缩放
            if (entry.material != nullptr)
            {
                const YalnMaterialDesc& desc = entry.material->desc();
                const YalnTextureHandle tex = desc.albedoTexture;
                constants.params = glm::vec4(
                    tex.valid() ? static_cast<float>(tex.value()) : 0.0f,
                    desc.specularStrength,
                    desc.shininess,
                    desc.uvScale);
            }

            const vk::PushConstantRange range = pipeline.config().pushConstant;
            const uint32_t bytes = std::min<uint32_t>(range.size,
                                                      sizeof(YalnMaterialPushConstants));
            if (range.offset == 0 && bytes >= sizeof(glm::mat4))
            {
                context.commandBuffer.pushConstants(
                    *pipeline.layout(),
                    range.stageFlags,
                    range.offset,
                    vk::ArrayProxy<const std::byte>(
                        bytes, asBytes(constants)));
            }
        }

        context.commandBuffer.drawIndexed(item.gpuMesh->indexCount, 1, 0, 0, 0);
    }
}
}  // namespace

void YalnForwardOpaquePass::record(const YalnFrameContext& context)
{
    // 主材质阶段：只画 item.material，honor pipelineOverride（兼容保留）
    recordMaterialPass(context, YalnPassKind::Opaque, MaterialSource::Primary);
}

void YalnMaterialOverlayPass::record(const YalnFrameContext& context)
{
    // 叠加材质阶段：画 item.overlayMaterials[]，完全由材质决定管线
    recordMaterialPass(context, m_pass, MaterialSource::Overlay);
}

// ======================== 方向光阴影 Pass ========================

YalnForwardShadowPass::YalnForwardShadowPass() = default;
YalnForwardShadowPass::~YalnForwardShadowPass() { shutdown(); }

bool YalnForwardShadowPass::createPipeline(const IYalnDevice& device)
{
    destroyPipeline();

    m_shader = std::make_unique<YalnSpirvShaderProgram>(
        "../shaders/shadow.vert.spv", "../shaders/shadow.frag.spv");
    if (!m_shader->load(device))
    {
        YalnLog::error() << "[Forward.Shadow] 阴影着色器加载失败" << std::endl;
        m_shader.reset();
        return false;
    }

    // 描述符布局与主前向管线一致（共享 frameDescriptorSet / UBO）；
    // 纯深度通道：colorAttachmentCount=0，深度测试/写入开启并施加斜率偏移。
    YalnPipelineConfig cfg = YalnPipelineConfig::makeDefault();
    cfg.colorAttachmentCount   = 0;
    cfg.depthTest              = true;
    cfg.depthWrite             = true;
    cfg.depthCompareOp         = vk::CompareOp::eLessOrEqual;
    cfg.depthBiasEnable        = true;
    cfg.depthBiasConstantFactor = m_config.depthBiasConstant;
    cfg.depthBiasSlopeFactor   = m_config.depthBiasSlope;
    cfg.cullMode               = vk::CullModeFlagBits::eNone;
    cfg.samples                = m_shadow.samples();
    // 阴影顶点着色器只消费位置属性，但 stride 与主 PCUv 顶点缓冲保持一致（8 floats）
    cfg.vertexBindings = {
        vk::VertexInputBindingDescription(0, 8 * sizeof(float), vk::VertexInputRate::eVertex)
    };
    cfg.vertexAttributes = {
        vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32B32Sfloat, 0)
    };

    m_pipeline = std::make_unique<YalnGraphicsPipeline>();
    if (!m_pipeline->create(device, m_shadow.renderPass(), cfg, *m_shader))
    {
        YalnLog::error() << "[Forward.Shadow] 阴影管线创建失败" << std::endl;
        m_pipeline.reset();
        m_shader.reset();
        return false;
    }
    return true;
}

void YalnForwardShadowPass::destroyPipeline()
{
    m_pipeline.reset();
    m_shader.reset();
}

bool YalnForwardShadowPass::initialize(const IYalnDevice& device,
                                       const IYalnSwapChain& /*swapChain*/)
{
    m_device = &device;
    if (!m_shadow.create(device, m_config.mapSize))
    {
        return false;
    }
    return createPipeline(device);
}

void YalnForwardShadowPass::shutdown()
{
    destroyPipeline();
    m_shadow.destroy();
    m_device = nullptr;
}

bool YalnForwardShadowPass::recreate(const IYalnSwapChain& /*swapChain*/)
{
    // 阴影贴图与交换链无关：尺寸或管线配置变动由 setConfig 负责重建
    return m_shadow.isValid() && m_pipeline != nullptr && m_pipeline->isValid();
}

void YalnForwardShadowPass::setConfig(const YalnShadowConfig& config)
{
    const bool sizeChanged   = config.mapSize != m_config.mapSize;
    const bool biasChanged   = config.depthBiasConstant != m_config.depthBiasConstant ||
                               config.depthBiasSlope != m_config.depthBiasSlope;
    m_config = config;

    if (m_device == nullptr)
    {
        return;   // 初始化前仅保存配置
    }
    if (!sizeChanged && !biasChanged)
    {
        return;
    }

    m_device->waitIdle();
    if (sizeChanged)
    {
        destroyPipeline();
        m_shadow.create(*m_device, m_config.mapSize);
    }
    if (m_shadow.isValid())
    {
        createPipeline(*m_device);
    }
}

void YalnForwardShadowPass::record(const YalnFrameContext& context)
{
    if (!context.shadow.enabled ||
        context.frameDescriptorSet == VK_NULL_HANDLE ||
        context.drawItems == nullptr ||
        !m_shadow.isValid() ||
        m_pipeline == nullptr || !m_pipeline->isValid())
    {
        return;
    }

    const vk::CommandBuffer cmd = context.commandBuffer;
    const vk::Extent2D extent   = m_shadow.extent();

    // 阴影 Pass 使用独立的纯深度 RenderPass（clear 深度为 1.0 = 最远）
    const vk::ClearValue clearValue(vk::ClearDepthStencilValue(1.0f, 0));
    const vk::RenderPassBeginInfo beginInfo(
        *m_shadow.renderPass(),
        *m_shadow.framebuffer(),
        { { 0, 0 }, extent },
        1, &clearValue);
    cmd.beginRenderPass(beginInfo, vk::SubpassContents::eInline);
    cmd.setViewport(0, vk::Viewport(0.0f, 0.0f,
                                    static_cast<float>(extent.width),
                                    static_cast<float>(extent.height),
                                    0.0f, 1.0f));
    cmd.setScissor(0, vk::Rect2D({ 0, 0 }, extent));

    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, *m_pipeline->handle());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,
                           *m_pipeline->layout(), 0,
                           context.frameDescriptorSet, {});

    const vk::PushConstantRange range = m_pipeline->config().pushConstant;
    const YalnPassKind shadowKind = YalnPassKind::Shadow;

    // 投射者筛选与批处理：按 mesh 排序减少顶点/索引缓冲切换
    // thread_local 避免每帧分配
    static thread_local std::vector<const YalnDrawItem*> casters;
    casters.clear();
    for (const YalnDrawItem& item : *context.drawItems)
    {
        if (item.gpuMesh == nullptr || !item.passMask.contains(shadowKind))
        {
            continue;
        }
        const YalnMaterial* material = context.materials != nullptr
            ? context.materials->get(item.material) : nullptr;
        if (material != nullptr && !material->passMask().contains(shadowKind))
        {
            continue;
        }
        casters.push_back(&item);
    }
    std::sort(casters.begin(), casters.end(),
              [](const YalnDrawItem* a, const YalnDrawItem* b)
              {
                  return std::less<const YalnGpuMesh*>()(a->gpuMesh, b->gpuMesh);
              });

    const YalnGpuMesh* boundMesh = nullptr;
    for (const YalnDrawItem* pItem : casters)
    {
        const YalnDrawItem& item = *pItem;
        if (item.gpuMesh != boundMesh)
        {
            cmd.bindVertexBuffers(0, { item.gpuMesh->vertexBuffer.handle() }, { 0 });
            cmd.bindIndexBuffer(item.gpuMesh->indexBuffer.handle(), 0,
                                vk::IndexType::eUint32);
            boundMesh = item.gpuMesh;
        }

        if (range.size >= sizeof(glm::mat4))
        {
            YalnMaterialPushConstants constants;
            constants.world = item.world;
            constants.baseColor = glm::vec4(1.0f);
            constants.params = glm::vec4(0.0f);
            const uint32_t bytes = std::min<uint32_t>(range.size,
                                                      sizeof(YalnMaterialPushConstants));
            cmd.pushConstants(*m_pipeline->layout(), range.stageFlags, range.offset,
                              vk::ArrayProxy<const std::byte>(bytes, asBytes(constants)));
        }

        cmd.drawIndexed(item.gpuMesh->indexCount, 1, 0, 0, 0);
    }

    cmd.endRenderPass();

    // 同步：深度附件写入 -> 主通道片段着色器读取采样。
    // RenderPass 结束布局已是 eShaderReadOnlyOptimal，此处只需执行/内存依赖，
    // 不做布局转换（oldLayout == newLayout）。
    const vk::ImageMemoryBarrier barrier(
        vk::AccessFlagBits::eDepthStencilAttachmentWrite,
        vk::AccessFlagBits::eShaderRead,
        vk::ImageLayout::eShaderReadOnlyOptimal,
        vk::ImageLayout::eShaderReadOnlyOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        m_shadow.image(),
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1));
    cmd.pipelineBarrier(
        vk::PipelineStageFlagBits::eLateFragmentTests,
        vk::PipelineStageFlagBits::eFragmentShader,
        {}, {}, {}, barrier);
}
