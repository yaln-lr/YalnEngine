// GPU 纹理资源：vk::Image + 显存 + imageView + sampler，以及纹理注册表。
//
//  设计要点（详见 docs/纹理材质系统设计说明.md）：
//    - core 保持 Qt-free：纹理以 RGBA8 内存（YalnTextureDesc）进入，图像解码/
//      程序生成由平台层负责；
//    - 上传路径与 YalnBuffer::uploadDeviceLocal 同构：
//      staging(HOST_VISIBLE) → copyBufferToImage → 布局转移 ShaderReadOnly；
//    - YalnTextureLibrary 采用"槽位 = 句柄下标"模型，配合默认管线的
//      sampler2D 数组 binding 与 push constant 索引，材质贴图零绑定切换；
//    - 槽 0 恒为 1×1 白色兜底纹理，无贴图材质统一走槽 0。
#ifndef YALN_TEXTURE_H
#define YALN_TEXTURE_H

#include <memory>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "global_type.h"
#include "yalnbuffer.h"
#include "yalnrendertypes.h"

// 默认管线的贴图槽位数（预留 4 槽给阴影贴图与未来扩展采样器）。
// 约束：必须与 shader/shaders/shader.frag 中 `u_albedo[N]` 的 N 一致，
//       且 YALN_MAX_TEXTURE_SLOTS + 阴影采样器 ≤ 设备 maxPerStageDescriptorSamplers
//       （Intel HD 630 = 64；初始化时校验并告警）。
inline constexpr std::uint32_t YALN_MAX_TEXTURE_SLOTS = 60u;

// ============================================================================
//  YalnTextureDesc —— 纹理创建参数（像素为 4 字节/像素的 RGBA，行主序）
// ============================================================================
struct YALN_CORE_EXPORT YalnTextureDesc
{
    std::uint32_t width  = 0;
    std::uint32_t height = 0;

    // RGBA8 像素数据，大小须为 width*height*4
    const void*     pixels        = nullptr;
    std::size_t     pixelByteSize = 0;

    vk::Filter             filter      = vk::Filter::eLinear;
    vk::SamplerAddressMode addressMode = vk::SamplerAddressMode::eRepeat;
};

// ============================================================================
//  YalnTexture —— 单张 GPU 纹理（图像 + 显存 + 视图 + 采样器）
// ============================================================================
class YALN_CORE_EXPORT YalnTexture
{
public:
    YalnTexture() = default;
    ~YalnTexture() = default;

    YalnTexture(const YalnTexture&)            = delete;
    YalnTexture& operator=(const YalnTexture&) = delete;
    YalnTexture(YalnTexture&&) noexcept        = default;
    YalnTexture& operator=(YalnTexture&&) noexcept = default;

    // 创建并上传像素（一次性命令缓冲 + 等待完成，与网格上传路径一致）
    bool create(const IYalnDevice&           device,
                const vk::raii::CommandPool& commandPool,
                const YalnTextureDesc&       desc);

    [[nodiscard]] bool                       isValid()  const { return m_image != nullptr; }
    [[nodiscard]] std::uint32_t              width()    const { return m_width; }
    [[nodiscard]] std::uint32_t              height()   const { return m_height; }
    [[nodiscard]] const vk::raii::ImageView& view()     const { return m_view; }
    [[nodiscard]] const vk::raii::Sampler&   sampler()  const { return m_sampler; }

private:
    std::uint32_t m_width  = 0;
    std::uint32_t m_height = 0;

    vk::raii::Image        m_image{ nullptr };
    vk::raii::DeviceMemory m_memory{ nullptr };
    vk::raii::ImageView    m_view{ nullptr };
    vk::raii::Sampler      m_sampler{ nullptr };
};

// ============================================================================
//  YalnTextureLibrary —— 纹理注册表（槽位 = 句柄下标）
//
//  - 槽 0 在 ensureWhiteFallback() 中创建 1×1 白色兜底纹理；
//  - viewForSlot(i)：槽位有效返回对应视图，否则返回兜底纹理视图——
//    保证描述符数组所有槽位始终有效（校验层要求）；
//  - 采样器随纹理各自持有（过滤/寻址模式可逐纹理定制，v1 默认 Linear/Repeat）。
// ============================================================================
class YALN_CORE_EXPORT YalnTextureLibrary
{
public:
    YalnTextureLibrary() = default;
    ~YalnTextureLibrary() = default;

    YalnTextureLibrary(const YalnTextureLibrary&)            = delete;
    YalnTextureLibrary& operator=(const YalnTextureLibrary&) = delete;

    // 创建纹理；槽位已满（≥ YALN_MAX_TEXTURE_SLOTS）或参数非法返回无效句柄
    [[nodiscard]] YalnTextureHandle createTexture(const IYalnDevice&           device,
                                                  const vk::raii::CommandPool& commandPool,
                                                  const YalnTextureDesc&       desc);

    // 确保槽 0 存在 1×1 白色兜底纹理（幂等；渲染器 initialize 时调用）
    bool ensureWhiteFallback(const IYalnDevice&           device,
                             const vk::raii::CommandPool& commandPool);

    [[nodiscard]] const YalnTexture* get(YalnTextureHandle handle) const noexcept;

    // 槽位纹理（越界/空槽 → 槽 0 白色兜底纹理；兜底纹理尚未创建返回 nullptr）。
    // 描述符写入方用它保证采样器数组所有槽位始终指向有效资源。
    [[nodiscard]] const YalnTexture* textureForSlot(std::uint32_t slot) const noexcept;

    [[nodiscard]] std::uint32_t slotCount() const noexcept;
    [[nodiscard]] std::size_t   size()      const noexcept { return m_textures.size(); }
    [[nodiscard]] bool          empty()     const noexcept { return m_textures.empty(); }

    // 释放全部纹理（含槽 0 兜底）；下一次 ensureWhiteFallback() 会重建。
    void clear() { m_textures.clear(); }

private:
    std::vector<std::unique_ptr<YalnTexture>> m_textures;
};

#endif // YALN_TEXTURE_H
