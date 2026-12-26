#include "../include/yalnlog.h"
#include "../include/yalnforwardpipeline.h"
#include "../include/yalnforwardpass.h"
#include "../include/yalninterfaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <utility>

#include <glm/gtc/constants.hpp>

namespace
{
// 与 gizmo.vert 的 push_constant 块严格对应
// （std140：mat3 48B + vec4 corner 16B + vec4 width 16B + vec4 sun 16B + vec4 sunTint 16B = 112B）
struct GizmoPush
{
    float rot[12];     // 3 列 vec4（每列 xyz = 旋转矩阵列，w 填 0）
    float corner[4];   // xy = 中心 NDC，zw = 轴长 NDC（x/y 分别）
    float width[4];    // xy = 半宽 NDC（x/y 分别），zw 保留
    float sun[4];      // xy = 太阳图标中心 NDC，zw = 图标半径 NDC（x/y 分别）
    float sunTint[4];  // rgb = 太阳色调×亮度，w 保留
};
static_assert(sizeof(GizmoPush) == 112, "GizmoPush 必须与 shader 的 push_constant 一致");

// 顶点数：坐标轴 6 矩形条 × 6 = 36；太阳图标 = 圆盘 12 三角形(36) + 8 光芒矩形(48) = 84
constexpr uint32_t kGizmoAxisVertices = 36;
constexpr uint32_t kGizmoSunVertices  = 84;

// 每顶点 9 float：aAxis(3) + aColor(3) + aParam(2) + aKind(1)
std::vector<float> makeGizmoVertices()
{
    const std::array<glm::vec3, 3> axes = {
        glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, 0, 1)
    };
    // Z-up：X 红、Y 绿、Z 蓝；负半轴较暗
    const std::array<glm::vec3, 3> colors = {
        glm::vec3(1.00f, 0.25f, 0.25f),
        glm::vec3(0.25f, 0.95f, 0.35f),
        glm::vec3(0.25f, 0.55f, 1.00f),
    };
    // 单位矩形的 6 个顶点 (t, side)
    const float quad[6][2] = {
        { 0.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f,  1.0f },
        { 0.0f, -1.0f }, { 1.0f,  1.0f }, { 0.0f,  1.0f },
    };
    std::vector<float> v;
    v.reserve((kGizmoAxisVertices + kGizmoSunVertices) * 9);
    const auto pushVertex = [&](const glm::vec3& axis, const glm::vec3& col,
                                float p0, float p1, float kind)
    {
        v.push_back(axis.x); v.push_back(axis.y); v.push_back(axis.z);
        v.push_back(col.r);  v.push_back(col.g);  v.push_back(col.b);
        v.push_back(p0);     v.push_back(p1);     v.push_back(kind);
    };

    // ---- 坐标轴矩形条（aKind = 0）----
    for (int a = 0; a < 3; ++a)
    {
        for (int sign : { 1, -1 })
        {
            const glm::vec3 dir = axes[a] * static_cast<float>(sign);
            const glm::vec3 col = colors[a] * (sign > 0 ? 1.0f : 0.45f);
            for (const auto& q : quad)
            {
                pushVertex(dir, col, q[0], q[1], 0.0f);
            }
        }
    }

    // ---- 太阳图标（aKind = 1）：单位圆空间，由 uSun 缩放到屏幕 ----
    const glm::vec3 zeroAxis(0.0f);
    const glm::vec3 discCol(1.00f, 0.98f, 0.90f);   // 圆盘：近白，乘色调后为暖黄
    const glm::vec3 rayCol (1.00f, 0.88f, 0.55f);   // 光芒：略偏橙
    constexpr int kDiscSegments = 12;
    const float discR = 0.44f;
    for (int i = 0; i < kDiscSegments; ++i)
    {
        const float a0 = 2.0f * glm::pi<float>() * i / kDiscSegments;
        const float a1 = 2.0f * glm::pi<float>() * (i + 1) / kDiscSegments;
        pushVertex(zeroAxis, discCol, 0.0f, 0.0f, 1.0f);
        pushVertex(zeroAxis, discCol, discR * std::cos(a0), discR * std::sin(a0), 1.0f);
        pushVertex(zeroAxis, discCol, discR * std::cos(a1), discR * std::sin(a1), 1.0f);
    }
    constexpr int kRayCount = 8;
    const float rayInner = 0.64f, rayOuter = 1.00f, rayHalfW = 0.085f;
    for (int i = 0; i < kRayCount; ++i)
    {
        const float th = glm::half_pi<float>() * i * 0.5f;   // 每 45° 一条
        const glm::vec2 d(std::cos(th), std::sin(th));
        const glm::vec2 perp(-d.y, d.x);
        const glm::vec2 q[4] = {
            d * rayInner - perp * rayHalfW,
            d * rayOuter - perp * rayHalfW,
            d * rayOuter + perp * rayHalfW,
            d * rayInner + perp * rayHalfW,
        };
        const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k : idx)
        {
            pushVertex(zeroAxis, rayCol, q[k].x, q[k].y, 1.0f);
        }
    }
    return v;
}
}  // namespace

YalnForwardFramePipeline::YalnForwardFramePipeline()
{
    // 方案 A：主渲染 Pass + 叠加材质 Pass（Outline）。
    // 叠加 Pass 常驻但无开关：没有叠加材质时它不录制任何命令。
    addPass(std::make_unique<YalnForwardOpaquePass>());
    addPass(std::make_unique<YalnMaterialOverlayPass>(YalnPassKind::Outline));

    // 阴影独立成 Pass，但在主 RenderPass 之前录制（不在 m_passes 中）
    m_shadowPass = std::make_unique<YalnForwardShadowPass>();
}

bool YalnForwardFramePipeline::initialize(const IYalnDevice& device,
                                          const IYalnSwapChain& swapChain)
{
    m_device = &device;
    m_swapChain = &swapChain;

    if (m_shadowPass != nullptr)
    {
        m_shadowPass->setConfig(m_shadowConfig);
        if (!m_shadowPass->initialize(device, swapChain))
        {
            YalnLog::error() << "[YalnForwardFramePipeline] 阴影 Pass 初始化失败" << std::endl;
            return false;
        }
    }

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
    if (m_shadowPass != nullptr)
    {
        m_shadowPass->shutdown();
    }
    m_gizmo.destroy();
    m_device = nullptr;
    m_swapChain = nullptr;
}

bool YalnForwardFramePipeline::recreate(const IYalnSwapChain& swapChain)
{
    m_swapChain = &swapChain;

    if (m_shadowPass != nullptr && !m_shadowPass->recreate(swapChain))
    {
        return false;
    }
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

const YalnShadowMap* YalnForwardFramePipeline::shadowMap() const
{
    return m_shadowPass != nullptr ? m_shadowPass->shadowMap() : nullptr;
}

void YalnForwardFramePipeline::setShadowConfig(const YalnShadowConfig& config)
{
    m_shadowConfig = config;
    if (m_shadowPass != nullptr)
    {
        m_shadowPass->setConfig(config);
    }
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

    // 阴影 Pass：在主 RenderPass 之前渲染独立的深度贴图（含写入->采样屏障）
    if (m_shadowPass != nullptr)
    {
        m_shadowPass->record(context);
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

    // 角落坐标轴 gizmo：绘制在场景之上，不受分屏 scissor 影响
    recordGizmo(context);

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

// ==================== 角落坐标轴 gizmo ====================

bool YalnForwardFramePipeline::GizmoResources::init(const IYalnDevice& device,
                                                    const vk::raii::RenderPass& renderPass,
                                                    vk::SampleCountFlagBits samples)
{
    if (ready)
    {
        return true;
    }

    // 1. 着色器
    shader = std::make_unique<YalnSpirvShaderProgram>(
        "../shaders/gizmo.vert.spv", "../shaders/gizmo.frag.spv");
    if (!shader->load(device))
    {
        YalnLog::error() << "[Forward] gizmo 着色器加载失败" << std::endl;
        shader.reset();
        return false;
    }

    // 2. 管线配置：三角形条（等宽、无深度测试，始终覆盖场景）、vertex push constant
    YalnPipelineConfig cfg;
    cfg.topology        = vk::PrimitiveTopology::eTriangleList;
    cfg.depthTest       = false;
    cfg.depthWrite      = false;
    cfg.cullMode        = vk::CullModeFlagBits::eNone;
    cfg.samples         = samples;
    cfg.pushConstant    = vk::PushConstantRange(
        vk::ShaderStageFlagBits::eVertex, 0, sizeof(GizmoPush));
    cfg.descriptorBindings.clear();

    cfg.vertexBindings = {
        vk::VertexInputBindingDescription(0, 9 * sizeof(float), vk::VertexInputRate::eVertex)
    };
    cfg.vertexAttributes = {
        vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32B32Sfloat, 0),
        vk::VertexInputAttributeDescription(1, 0, vk::Format::eR32G32B32Sfloat, 3 * sizeof(float)),
        vk::VertexInputAttributeDescription(2, 0, vk::Format::eR32G32Sfloat,    6 * sizeof(float)),
        vk::VertexInputAttributeDescription(3, 0, vk::Format::eR32Sfloat,       8 * sizeof(float)),
    };

    pipeline = std::make_unique<YalnGraphicsPipeline>();
    if (!pipeline->create(device, renderPass, cfg, *shader))
    {
        YalnLog::error() << "[Forward] gizmo 管线创建失败" << std::endl;
        pipeline.reset();
        shader.reset();
        return false;
    }

    // 3. 顶点缓冲
    const std::vector<float> verts = makeGizmoVertices();
    const vk::DeviceSize bytes = static_cast<vk::DeviceSize>(verts.size() * sizeof(float));
    const vk::BufferCreateInfo bufInfo({}, bytes,
                                       vk::BufferUsageFlagBits::eVertexBuffer,
                                       vk::SharingMode::eExclusive);
    vertexBuffer = vk::raii::Buffer(device.device(), bufInfo);
    const vk::MemoryRequirements memReq = vertexBuffer.getMemoryRequirements();
    const vk::MemoryAllocateInfo allocInfo(
        memReq.size, device.findMemoryType(memReq.memoryTypeBits,
                                           vk::MemoryPropertyFlagBits::eHostVisible |
                                           vk::MemoryPropertyFlagBits::eHostCoherent));
    vertexMemory = vk::raii::DeviceMemory(device.device(), allocInfo);
    void* mapped = vertexMemory.mapMemory(0, bytes);
    std::memcpy(mapped, verts.data(), static_cast<size_t>(bytes));
    vertexMemory.unmapMemory();
    vertexBuffer.bindMemory(*vertexMemory, 0);

    ready = true;
    return true;
}

void YalnForwardFramePipeline::GizmoResources::destroy()
{
    vertexBuffer = nullptr;
    vertexMemory = nullptr;
    pipeline.reset();
    shader.reset();
    ready = false;
}

bool YalnForwardFramePipeline::recordGizmo(const YalnFrameContext& context)
{
    if (context.rendererConfig == nullptr ||
        context.rendererConfig->axisGizmo.corner == YalnAxisGizmoCorner::None ||
        context.renderPass == nullptr || context.camera == nullptr ||
        m_device == nullptr || context.swapChain == nullptr)
    {
        return false;
    }

    if (!m_gizmo.ready &&
        !m_gizmo.init(*m_device, context.renderPass->handle(), context.renderPass->samples()))
    {
        return false;
    }

    const YalnAxisGizmoConfig& cfg = context.rendererConfig->axisGizmo;
    const vk::Extent2D extent = context.swapChain->extent();
    if (extent.width == 0 || extent.height == 0)
    {
        return false;
    }

    // 角落中心（像素坐标，Vulkan 原点在左上）
    const float size = cfg.sizePx;
    const float margin = 12.0f;
    float cx = 0.0f, cy = 0.0f;
    switch (cfg.corner)
    {
    case YalnAxisGizmoCorner::TopLeft:     cx = margin;                  cy = margin;                  break;
    case YalnAxisGizmoCorner::TopRight:    cx = extent.width - margin - size;  cy = margin;             break;
    case YalnAxisGizmoCorner::BottomLeft:  cx = margin;                  cy = extent.height - margin - size; break;
    case YalnAxisGizmoCorner::BottomRight: cx = extent.width - margin - size;  cy = extent.height - margin - size; break;
    default: return false;
    }
    cx += size * 0.5f;
    cy += size * 0.5f;

    // 像素 -> NDC（Vulkan NDC：x 右正、y 下正）；轴长按像素等比换算保证正圆
    const float centerNdcX = 2.0f * cx / extent.width - 1.0f;
    const float centerNdcY = 2.0f * cy / extent.height - 1.0f;
    const float axisPx = size * 0.34f;
    const float lenNdcX = 2.0f * axisPx / extent.width;
    const float lenNdcY = 2.0f * axisPx / extent.height;
    const float halfWidthPx = 1.5f;   // 矩形条半宽（像素），等宽清晰
    const float widthNdcX = 2.0f * halfWidthPx / extent.width;
    const float widthNdcY = 2.0f * halfWidthPx / extent.height;

    // 相机视图矩阵旋转部分（列主序）：填入 mat3 的 3 个 vec4 列
    // getViewMatrix() 是纯只读查询但接口未标 const（会扩散到投影矩阵重写），
    // 这里在渲染静默期查询，无状态修改，局部 const_cast
    const glm::mat4 view = const_cast<YalnCamera*>(context.camera)->getViewMatrix();
    const glm::mat3 viewRot(view);
    GizmoPush push{};
    for (int c = 0; c < 3; ++c)
    {
        push.rot[c * 4 + 0] = viewRot[c][0];
        push.rot[c * 4 + 1] = viewRot[c][1];
        push.rot[c * 4 + 2] = viewRot[c][2];
        push.rot[c * 4 + 3] = 0.0f;
    }
    push.corner[0] = centerNdcX;
    push.corner[1] = centerNdcY;
    push.corner[2] = lenNdcX;
    push.corner[3] = lenNdcY;
    push.width[0] = widthNdcX;
    push.width[1] = widthNdcY;

    uint32_t vertexCount = kGizmoAxisVertices;
    if (cfg.showSun && context.hasSun)
    {
        // 太阳方向（世界，指向光源）投影到相机屏幕平面，与轴条使用同一视图旋转与 y 翻转
        const glm::vec3 camSun = viewRot * context.sunTowardLight;
        glm::vec2 dirScreen(camSun.x, -camSun.y);
        const float dirLen = glm::length(dirScreen);
        // 太阳几乎与视线共线时投影方向不稳定，退化为正上方
        dirScreen = dirLen > 1e-3f ? dirScreen / dirLen : glm::vec2(0.0f, -1.0f);

        const float orbitPx = size * 0.46f;   // 轨道半径：位于轴端（0.34*size）之外
        const float iconPx  = size * 0.11f;   // 图标半径：与轴端留有间隙且不越出视口
        const float sunCx = cx + dirScreen.x * orbitPx;
        const float sunCy = cy + dirScreen.y * orbitPx;

        push.sun[0] = 2.0f * sunCx / extent.width - 1.0f;
        push.sun[1] = 2.0f * sunCy / extent.height - 1.0f;
        push.sun[2] = 2.0f * iconPx / extent.width;
        push.sun[3] = 2.0f * iconPx / extent.height;

        // 世界 Z-up：太阳在地平线以上偏暖黄，以下偏暗蓝（夜间仍能标识位置）
        const float elevation = context.sunTowardLight.z;
        const float day = glm::clamp((elevation + 0.12f) / 0.32f, 0.0f, 1.0f);
        const glm::vec3 nightTint(0.30f, 0.40f, 0.65f);
        const glm::vec3 dayTint  (1.00f, 0.84f, 0.34f);
        const glm::vec3 tint = glm::mix(nightTint, dayTint, day);
        push.sunTint[0] = tint.r;
        push.sunTint[1] = tint.g;
        push.sunTint[2] = tint.b;
        push.sunTint[3] = 1.0f;
        vertexCount += kGizmoSunVertices;
    }

    // 分屏时 scissor 可能停在半屏，恢复全屏以保证角落不被裁切
    context.commandBuffer.setScissor(0, vk::Rect2D({ 0, 0 }, extent));

    context.commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics,
                                       *m_gizmo.pipeline->handle());
    context.commandBuffer.pushConstants(
        *m_gizmo.pipeline->layout(),
        vk::ShaderStageFlagBits::eVertex, 0,
        vk::ArrayProxy<const std::byte>(sizeof(GizmoPush),
                                        reinterpret_cast<const std::byte*>(&push)));

    const vk::DeviceSize offsets[] = { 0 };
    context.commandBuffer.bindVertexBuffers(0, { *m_gizmo.vertexBuffer }, offsets);
    context.commandBuffer.draw(vertexCount, 1, 0, 0);
    return true;
}
