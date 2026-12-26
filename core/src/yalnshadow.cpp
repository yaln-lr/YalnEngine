#include "../include/yalnshadow.h"
#include "../include/yalnlog.h"

#include <array>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace
{
// 深度格式候选：既能作深度附件，又能作比较采样器读取（D32_SFLOAT 优先）
constexpr std::array<vk::Format, 4> kShadowDepthFormats = {
    vk::Format::eD32Sfloat,
    vk::Format::eD24UnormS8Uint,
    vk::Format::eD16Unorm,
    vk::Format::eD32SfloatS8Uint
};

constexpr float kLightDistanceFactor = 2.5f;  // 光源到注视中心的距离 = orthoExtent * 系数
}

const YalnGPULight* YalnShadowConfig::findShadowLight(const YalnLightFrameData& lights)
{
    for (const auto& gpu : lights.dynamicLights)
    {
        if (static_cast<int>(gpu.params.w + 0.5f) ==
            static_cast<int>(YalnLightType::Directional))
        {
            return &gpu;
        }
    }
    return nullptr;
}

glm::mat4 YalnShadowConfig::computeLightSpaceMatrix(const YalnGPULight& light,
                                                    const YalnShadowConfig& config)
{
    // 光线传播方向（从光源指向场景）；零向量兜底为 -Z
    glm::vec3 dir = glm::vec3(light.direction);
    const float len = glm::length(dir);
    dir = len > 1e-6f ? dir / len : glm::vec3(0.0f, 0.0f, -1.0f);

    const float extent = std::max(1.0f, config.orthoExtent);
    const float distance = extent * kLightDistanceFactor;
    const glm::vec3 center = config.focusCenter;
    const glm::vec3 eye = center - dir * distance;

    // 世界 Z-up；光线几乎与 Z 平行时换用 Y 作 up，避免 lookAt 退化
    glm::vec3 up = (std::abs(glm::dot(dir, glm::vec3(0.0f, 0.0f, 1.0f))) < 0.95f)
        ? glm::vec3(0.0f, 0.0f, 1.0f)
        : glm::vec3(0.0f, 1.0f, 0.0f);

    const glm::mat4 view = glm::lookAt(eye, center, up);

    // 手写正交投影（不依赖 GLM_FORCE_DEPTH_ZERO_TO_ONE）：
    //   - 深度 z ∈ [0,1]（Vulkan 原生范围，view 空间 z_view ∈ [-near, -far]）
    //   - Y 翻转，与主相机一致（Vulkan NDC y 向下），使投影后 xy*0.5+0.5 直接是 UV
    const float nearPlane = 0.1f;
    const float farPlane  = distance + extent * 2.0f;
    glm::mat4 proj(0.0f);
    // GLM 为列主序 m[col][row]：z 平移位于第 3 列第 2 行 proj[3][2]，
    // 若写到 proj[2][3] 会污染 w 分量，使透视除法扭曲 xy 与深度。
    proj[0][0] = 1.0f / extent;
    proj[1][1] = -1.0f / extent;
    proj[2][2] = -1.0f / (farPlane - nearPlane);
    proj[3][2] = -nearPlane / (farPlane - nearPlane);
    proj[3][3] = 1.0f;

    return proj * view;
}

void YalnShadowConfig::fitToBounds(const glm::vec3& minB, const glm::vec3& maxB,
                                   YalnShadowConfig& config, float margin)
{
    // 用包围球半径作正交半宽：无论方向光从哪个角度照来，整个场景的投影
    // 都不会超出 [-extent, extent]，从而完整落在阴影贴图 UV [0,1] 内。
    const glm::vec3 center = (minB + maxB) * 0.5f;
    const float radius = glm::length(maxB - minB) * 0.5f;
    config.focusCenter = center;
    config.orthoExtent = std::max(1.0f, radius * std::max(1.0f, margin));

    // 正交深度范围 far = distance + 2*extent = 4.5*extent，随尺度线性增长；
    // 采样侧常量深度偏置按同样比例缩放，避免大场景下出现 shadow acne。
    const float scale = config.orthoExtent / 30.0f;
    config.normalBias = 0.02f * scale;
}

vk::Format YalnShadowMap::findDepthFormat(const IYalnDevice& device)
{
    for (const vk::Format format : kShadowDepthFormats)
    {
        const vk::FormatProperties props = device.physicalDevice().getFormatProperties(format);
        const vk::FormatFeatureFlags required =
            vk::FormatFeatureFlagBits::eDepthStencilAttachment |
            vk::FormatFeatureFlagBits::eSampledImage;
        if ((props.optimalTilingFeatures & required) == required)
        {
            return format;
        }
    }
    return vk::Format::eUndefined;
}

bool YalnShadowMap::create(const IYalnDevice& device, uint32_t mapSize)
{
    destroy();

    if (mapSize == 0)
    {
        return false;
    }
    m_depthFormat = findDepthFormat(device);
    if (m_depthFormat == vk::Format::eUndefined)
    {
        YalnLog::error() << "[YalnShadowMap] 设备不支持可用的阴影深度格式" << std::endl;
        return false;
    }
    m_mapSize = mapSize;

    // ---- 深度图像 ----
    const vk::ImageCreateInfo imageInfo(
        {},
        vk::ImageType::e2D,
        m_depthFormat,
        vk::Extent3D(mapSize, mapSize, 1),
        1, 1,
        vk::SampleCountFlagBits::e1,
        vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eDepthStencilAttachment |
        vk::ImageUsageFlagBits::eSampled,
        vk::SharingMode::eExclusive,
        {},
        vk::ImageLayout::eUndefined);

    m_depthImage = vk::raii::Image(device.device(), imageInfo);
    const vk::MemoryRequirements memReq = m_depthImage.getMemoryRequirements();
    const vk::MemoryAllocateInfo allocInfo(
        memReq.size,
        device.findMemoryType(memReq.memoryTypeBits,
                              vk::MemoryPropertyFlagBits::eDeviceLocal));
    m_depthMemory = vk::raii::DeviceMemory(device.device(), allocInfo);
    static_cast<vk::Device>(device.device()).bindImageMemory(
        *m_depthImage, *m_depthMemory, 0);

    const vk::ImageViewCreateInfo viewInfo(
        {},
        *m_depthImage,
        vk::ImageViewType::e2D,
        m_depthFormat,
        {},
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1));
    m_depthView = vk::raii::ImageView(device.device(), viewInfo);

    // ---- 硬件比较采样器（eLinear + compareEnable => 2x2 PCF）----
    const vk::SamplerCreateInfo samplerInfo(
        {},
        vk::Filter::eLinear, vk::Filter::eLinear,
        vk::SamplerMipmapMode::eNearest,
        vk::SamplerAddressMode::eClampToEdge,
        vk::SamplerAddressMode::eClampToEdge,
        vk::SamplerAddressMode::eClampToEdge,
        0.0f,
        VK_FALSE, 0.0f,
        VK_TRUE,   // compareEnable
        // Vulkan 深度比较采样：compareOp 作用于 (refDepth, sampledDepth)，
        // D_ref <= D_map 表示片段不比阴影图记录的遮挡物更远（受光）-> 1
        vk::CompareOp::eLessOrEqual,
        0.0f, 0.0f,
        vk::BorderColor::eFloatOpaqueWhite,
        VK_FALSE);
    m_sampler = vk::raii::Sampler(device.device(), samplerInfo);

    // ---- 仅深度附件的 RenderPass：clear -> store，末端转为 ShaderReadOnlyOptimal ----
    const vk::AttachmentDescription depthAttachment(
        {},
        m_depthFormat,
        vk::SampleCountFlagBits::e1,
        vk::AttachmentLoadOp::eClear,
        vk::AttachmentStoreOp::eStore,
        vk::AttachmentLoadOp::eDontCare,
        vk::AttachmentStoreOp::eDontCare,
        vk::ImageLayout::eUndefined,
        vk::ImageLayout::eShaderReadOnlyOptimal);

    const vk::AttachmentReference depthRef(0, vk::ImageLayout::eDepthStencilAttachmentOptimal);
    const vk::SubpassDescription subpass(
        {},
        vk::PipelineBindPoint::eGraphics,
        0, nullptr,
        0, nullptr,
        nullptr,
        &depthRef);

    const vk::SubpassDependency dependency(
        VK_SUBPASS_EXTERNAL, 0,
        vk::PipelineStageFlagBits::eEarlyFragmentTests |
        vk::PipelineStageFlagBits::eLateFragmentTests,
        vk::PipelineStageFlagBits::eEarlyFragmentTests |
        vk::PipelineStageFlagBits::eLateFragmentTests,
        {},
        vk::AccessFlagBits::eDepthStencilAttachmentWrite);

    const vk::RenderPassCreateInfo rpInfo({}, depthAttachment, subpass, dependency);
    m_renderPass = vk::raii::RenderPass(device.device(), rpInfo);

    // ---- Framebuffer ----
    const vk::FramebufferCreateInfo fbInfo(
        {},
        *m_renderPass,
        1, &*m_depthView,
        mapSize, mapSize, 1);
    m_framebuffer = vk::raii::Framebuffer(device.device(), fbInfo);

    // ---- 初始布局转换：Undefined -> ShaderReadOnlyOptimal ----
    // 保证阴影关闭（未执行阴影 Pass）时，描述符所引用的图像也处于合法采样布局，
    // 避免校验层报图像布局与描述符不一致。
    {
        const vk::CommandPoolCreateInfo poolInfo(
            vk::CommandPoolCreateFlagBits::eTransient,
            device.queueFamilies().graphicsFamily.value());
        vk::raii::CommandPool tempPool(device.device(), poolInfo);

        const vk::CommandBufferAllocateInfo allocInfo(
            *tempPool, vk::CommandBufferLevel::ePrimary, 1);
        vk::raii::CommandBuffers cmds(device.device(), allocInfo);
        vk::CommandBuffer cmd = *cmds.begin();

        const vk::CommandBufferBeginInfo beginInfo(
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit);
        cmd.begin(beginInfo);

        const vk::ImageMemoryBarrier barrier(
            {}, {},
            vk::ImageLayout::eUndefined,
            vk::ImageLayout::eShaderReadOnlyOptimal,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            *m_depthImage,
            vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1));
        cmd.pipelineBarrier(
            vk::PipelineStageFlagBits::eTopOfPipe,
            vk::PipelineStageFlagBits::eFragmentShader,
            {}, {}, {}, barrier);

        cmd.end();

        const vk::SubmitInfo submitInfo(0, nullptr, nullptr, 1, &cmd);
        device.graphicsQueue().submit(submitInfo, nullptr);
        device.waitIdle();
    }

    return true;
}

void YalnShadowMap::destroy()
{
    m_framebuffer = nullptr;
    m_renderPass  = nullptr;
    m_sampler     = nullptr;
    m_depthView   = nullptr;
    m_depthMemory = nullptr;
    m_depthImage  = nullptr;
    m_depthFormat = vk::Format::eUndefined;
    m_mapSize     = 0;
}
