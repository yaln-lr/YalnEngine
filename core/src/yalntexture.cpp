#include "../include/yalnlog.h"
#include "../include/yalntexture.h"
#include "../include/yalninterfaces.h"

#include <cstring>
#include <iostream>

// ============================================================================
//  YalnTexture —— 创建 + 上传
// ============================================================================

bool YalnTexture::create(const IYalnDevice&           device,
                         const vk::raii::CommandPool& commandPool,
                         const YalnTextureDesc&       desc)
{
    if (desc.width == 0 || desc.height == 0 ||
        desc.pixels == nullptr ||
        desc.pixelByteSize != static_cast<std::size_t>(desc.width) * desc.height * 4)
    {
        YalnLog::error() << "YalnTexture: invalid desc (w=" << desc.width << " h=" << desc.height
                  << " bytes=" << desc.pixelByteSize << ")" << std::endl;
        return false;
    }

    const vk::DeviceSize byteSize = static_cast<vk::DeviceSize>(desc.pixelByteSize);

    // 1) 暂存缓冲（CPU 可见）
    YalnBuffer staging;
    if (!staging.create(device, byteSize,
                        vk::BufferUsageFlagBits::eTransferSrc,
                        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent))
    {
        return false;
    }
    staging.write(desc.pixels, byteSize);

    // 2) 设备本地图像（传输目标 + 着色器采样）
    vk::ImageCreateInfo imageInfo;
    imageInfo.imageType     = vk::ImageType::e2D;
    imageInfo.format        = vk::Format::eR8G8B8A8Unorm;
    imageInfo.extent        = vk::Extent3D(desc.width, desc.height, 1);
    imageInfo.mipLevels     = 1;   // mipLevels（v2 加 mipmap 链）
    imageInfo.arrayLayers   = 1;
    imageInfo.samples       = vk::SampleCountFlagBits::e1;
    imageInfo.tiling        = vk::ImageTiling::eOptimal;
    imageInfo.usage         = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled;
    imageInfo.sharingMode   = vk::SharingMode::eExclusive;
    imageInfo.initialLayout = vk::ImageLayout::eUndefined;

    m_image = vk::raii::Image(device.device(), imageInfo);

    const auto memRequirements = m_image.getMemoryRequirements();
    const vk::MemoryAllocateInfo allocInfo(
        memRequirements.size,
        device.findMemoryType(memRequirements.memoryTypeBits,
                              vk::MemoryPropertyFlagBits::eDeviceLocal));
    m_memory = vk::raii::DeviceMemory(device.device(), allocInfo);
    m_image.bindMemory(*m_memory, 0);

    // 3) 一次性命令：布局转移 → 拷贝 → 布局转移
    vk::CommandBufferAllocateInfo cmdAllocInfo(
        *commandPool, vk::CommandBufferLevel::ePrimary, 1);
    auto commandBuffer = std::move(device.device().allocateCommandBuffers(cmdAllocInfo)[0]);

    commandBuffer.begin(vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit));

    // Undefined → TransferDst
    const vk::ImageMemoryBarrier toTransfer(
        vk::AccessFlags{},
        vk::AccessFlagBits::eTransferWrite,
        vk::ImageLayout::eUndefined,
        vk::ImageLayout::eTransferDstOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        *m_image,
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                                  vk::PipelineStageFlagBits::eTransfer,
                                  {}, nullptr, nullptr, toTransfer);

    const vk::BufferImageCopy region(
        0,
        0,                      // bufferRowLength = 0 表示紧密排布
        0,                      // bufferImageHeight
        vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, 0, 0, 1),
        vk::Offset3D(0, 0, 0),
        vk::Extent3D(desc.width, desc.height, 1));
    commandBuffer.copyBufferToImage(staging.handle(), *m_image,
                                    vk::ImageLayout::eTransferDstOptimal, region);

    // TransferDst → ShaderReadOnly
    const vk::ImageMemoryBarrier toShader(
        vk::AccessFlagBits::eTransferWrite,
        vk::AccessFlagBits::eShaderRead,
        vk::ImageLayout::eTransferDstOptimal,
        vk::ImageLayout::eShaderReadOnlyOptimal,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        *m_image,
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
    commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                  vk::PipelineStageFlagBits::eFragmentShader,
                                  {}, nullptr, nullptr, toShader);

    commandBuffer.end();
    const vk::SubmitInfo submitInfo(0, nullptr, nullptr, 1, &*commandBuffer);
    device.graphicsQueue().submit(submitInfo);
    device.graphicsQueue().waitIdle();

    // 4) 视图 + 采样器
    const vk::ImageViewCreateInfo viewInfo(
        {}, *m_image, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
        vk::ComponentMapping(),
        vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
    m_view = vk::raii::ImageView(device.device(), viewInfo);

    vk::SamplerCreateInfo samplerInfo;
    samplerInfo.magFilter             = desc.filter;
    samplerInfo.minFilter             = desc.filter;
    samplerInfo.mipmapMode            = vk::SamplerMipmapMode::eNearest;
    samplerInfo.addressModeU          = desc.addressMode;
    samplerInfo.addressModeV          = desc.addressMode;
    samplerInfo.addressModeW          = desc.addressMode;
    samplerInfo.mipLodBias            = 0.0f;
    samplerInfo.anisotropyEnable      = VK_FALSE;   // v2 按设备特性开启
    samplerInfo.maxAnisotropy         = 1.0f;
    samplerInfo.compareEnable         = VK_FALSE;
    samplerInfo.compareOp             = vk::CompareOp::eNever;
    samplerInfo.minLod                = 0.0f;
    samplerInfo.maxLod                = 0.0f;       // 无 mipmap 固定 0
    samplerInfo.borderColor           = vk::BorderColor::eFloatOpaqueWhite;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    m_sampler = vk::raii::Sampler(device.device(), samplerInfo);

    m_width  = desc.width;
    m_height = desc.height;
    return true;
}

// ============================================================================
//  YalnTextureLibrary —— 槽位 = 句柄下标
// ============================================================================

YalnTextureHandle YalnTextureLibrary::createTexture(const IYalnDevice&           device,
                                                    const vk::raii::CommandPool& commandPool,
                                                    const YalnTextureDesc&       desc)
{
    if (m_textures.size() >= YALN_MAX_TEXTURE_SLOTS)
    {
        YalnLog::error() << "YalnTextureLibrary: 纹理槽位已满 (" << YALN_MAX_TEXTURE_SLOTS
                  << ")，创建失败" << std::endl;
        return YALN_INVALID_TEXTURE;
    }

    auto texture = std::make_unique<YalnTexture>();
    if (!texture->create(device, commandPool, desc))
    {
        return YALN_INVALID_TEXTURE;
    }

    m_textures.push_back(std::move(texture));
    return YalnTextureHandle(static_cast<std::uint32_t>(m_textures.size() - 1));
}

bool YalnTextureLibrary::ensureWhiteFallback(const IYalnDevice&           device,
                                             const vk::raii::CommandPool& commandPool)
{
    if (!m_textures.empty())
    {
        return true;   // 幂等：槽 0 已存在
    }

    // 1×1 白色兜底纹理：无贴图材质统一走槽 0
    const std::array<std::uint8_t, 4> white = { 255, 255, 255, 255 };
    YalnTextureDesc desc;
    desc.width         = 1;
    desc.height        = 1;
    desc.pixels        = white.data();
    desc.pixelByteSize = white.size();

    auto texture = std::make_unique<YalnTexture>();
    if (!texture->create(device, commandPool, desc))
    {
        YalnLog::error() << "YalnTextureLibrary: 白色兜底纹理创建失败" << std::endl;
        return false;
    }
    m_textures.push_back(std::move(texture));
    return true;
}

const YalnTexture* YalnTextureLibrary::get(YalnTextureHandle handle) const noexcept
{
    if (!handle.valid() || handle.value() >= m_textures.size())
    {
        return nullptr;
    }
    return m_textures[handle.value()].get();
}

const YalnTexture* YalnTextureLibrary::textureForSlot(std::uint32_t slot) const noexcept
{
    // 兜底纹理（槽 0）尚未创建时返回 nullptr（描述符写入方负责跳过）
    if (m_textures.empty())
    {
        return nullptr;
    }
    const std::uint32_t index = (slot < m_textures.size()) ? slot : 0u;
    return m_textures[index].get();
}

std::uint32_t YalnTextureLibrary::slotCount() const noexcept
{
    return static_cast<std::uint32_t>(m_textures.size());
}
