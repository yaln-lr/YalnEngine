#ifndef YALN_SHADOW_H
#define YALN_SHADOW_H

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include <cstdint>

#include "global_type.h"
#include "yalninterfaces.h"

// ============================================================================
//  YalnShadowMap —— 单张方向光阴影贴图的全部 GPU 资源
//
//  架构定位：
//    - 阴影是独立渲染目标（深度贴图），在主 RenderPass 之前以独立
//      RenderPass 完成，并通过管线屏障把深度附件转为 ShaderReadOnlyOptimal；
//    - 本类只负责「GPU 资源 + 布局转换」，不持有帧循环状态，
//      由 IYalnFramePipeline 持有并在 record() 中驱动；
//    - YalnRenderer 通过 IYalnFramePipeline::shadowMap() 查询该资源，把
//      深度视图 + 比较采样器写入主渲染管线的描述符集；
//    - 光照计算（PCF 采样）留在片段着色器，CPU 侧只经 UBO 提供光空间矩阵
//      与阴影参数，与现有「参数下沉到 UBO、计算下沉到着色器」的分层一致。
//
//  资源：深度图像 + 显存 + 视图 + 硬件比较采样器 + 专用 RenderPass + Framebuffer
//  生命周期与交换链无关（单张固定尺寸图像），只随设备/分辨率变化重建。
// ============================================================================
class YALN_CORE_EXPORT YalnShadowMap
{
public:
    YalnShadowMap() = default;
    ~YalnShadowMap() { destroy(); }

    YalnShadowMap(const YalnShadowMap&)            = delete;
    YalnShadowMap& operator=(const YalnShadowMap&) = delete;

    // 自建一次性命令池完成初始布局转换（Undefined -> ShaderReadOnlyOptimal），
    // 不依赖调用方命令池；交换链无关，仅随设备/分辨率重建。
    bool create(const IYalnDevice& device, uint32_t mapSize);
    void destroy();

    [[nodiscard]] bool isValid() const { return m_framebuffer != nullptr; }
    [[nodiscard]] uint32_t mapSize() const { return m_mapSize; }
    [[nodiscard]] vk::Extent2D extent() const { return vk::Extent2D(m_mapSize, m_mapSize); }
    [[nodiscard]] vk::SampleCountFlagBits samples() const { return vk::SampleCountFlagBits::e1; }

    [[nodiscard]] const vk::raii::RenderPass&   renderPass() const { return m_renderPass; }
    [[nodiscard]] const vk::raii::Framebuffer&  framebuffer() const { return m_framebuffer; }
    [[nodiscard]] const vk::raii::ImageView&    view() const { return m_depthView; }
    [[nodiscard]] const vk::raii::Sampler&      sampler() const { return m_sampler; }
    [[nodiscard]] vk::Image                     image() const { return *m_depthImage; }

private:
    static vk::Format findDepthFormat(const IYalnDevice& device);

    uint32_t m_mapSize = 0;
    vk::Format m_depthFormat = vk::Format::eUndefined;

    vk::raii::Image        m_depthImage{ nullptr };
    vk::raii::DeviceMemory m_depthMemory{ nullptr };
    vk::raii::ImageView    m_depthView{ nullptr };
    vk::raii::Sampler      m_sampler{ nullptr };
    vk::raii::RenderPass   m_renderPass{ nullptr };
    vk::raii::Framebuffer  m_framebuffer{ nullptr };
};

#endif // YALN_SHADOW_H
