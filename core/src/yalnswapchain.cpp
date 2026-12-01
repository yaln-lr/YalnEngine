#include "../include/yalnswapchain.h"
#include "../include/yalnsurface.h"
#include "../include/yalndevice.h"

#include <array>
#include <limits>
#include <utility>

bool YalnSwapChain::create(const IYalnDevice& device,
                           const IYalnSurface& surface,
                           vk::SwapchainKHR oldSwapchain)
{
    m_device  = &device;
    m_surface = &surface;

    const auto support = device.querySwapChainSupport(device.physicalDevice());
    if (support.formats.empty() || support.presentModes.empty())
    {
        return false;
    }

    const vk::SurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(support.formats);
    const vk::PresentModeKHR   presentMode   = choosePresentMode(support.presentModes);
    const vk::Extent2D         extent        = chooseSwapExtent(support.capabilities);

    // 拖拽/最小化瞬间可能拿到 0x0；不要调用 vkCreateSwapchainKHR，
    // 否则 Intel 驱动会返回 VK_ERROR_OUT_OF_HOST_MEMORY。
    if (extent.width == 0 || extent.height == 0)
    {
        return false;
    }

    uint32_t imageCount = support.capabilities.minImageCount + 1;
    if (support.capabilities.maxImageCount > 0 && imageCount > support.capabilities.maxImageCount)
    {
        imageCount = support.capabilities.maxImageCount;
    }

    const auto indices = device.queueFamilies();
    const std::array<uint32_t, 2> queueFamilyIndices = {
        indices.graphicsFamily.value(),
        indices.presentFamily.value()
    };

    vk::SwapchainCreateInfoKHR createInfo(
        {},
        *m_surface->handle(),
        imageCount,
        surfaceFormat.format,
        surfaceFormat.colorSpace,
        extent,
        1,
        vk::ImageUsageFlagBits::eColorAttachment,
        vk::SharingMode::eExclusive,
        0, nullptr,
        support.capabilities.currentTransform,
        vk::CompositeAlphaFlagBitsKHR::eOpaque,
        presentMode,
        VK_TRUE,
        oldSwapchain);

    if (indices.graphicsFamily != indices.presentFamily)
    {
        createInfo.imageSharingMode      = vk::SharingMode::eConcurrent;
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices   = queueFamilyIndices.data();
    }

    // 先创建新交换链和新视图；失败时旧交换链/旧视图保持不变。
    vk::raii::SwapchainKHR newSwapChain(device.device(), createInfo);
    const std::vector<vk::Image> newImages = newSwapChain.getImages();

    std::vector<vk::raii::ImageView> newImageViews;
    newImageViews.reserve(newImages.size());
    for (const vk::Image image : newImages)
    {
        vk::ImageViewCreateInfo viewInfo(
            {},
            image,
            vk::ImageViewType::e2D,
            surfaceFormat.format,
            {},
            { vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1 });

        newImageViews.emplace_back(device.device(), viewInfo);
    }

    if (newImageViews.empty())
    {
        return false;
    }

    // 新交换链已就绪，再释放旧视图和旧交换链。
    m_imageViews.clear();
    m_swapChain = std::move(newSwapChain);
    m_images    = newImages;
    m_imageViews = std::move(newImageViews);
    m_format    = surfaceFormat.format;
    m_extent    = extent;

    return true;
}

void YalnSwapChain::destroy()
{
    m_imageViews.clear();
    m_images.clear();
    m_swapChain = nullptr;
    m_format    = vk::Format{};
    m_extent    = vk::Extent2D{};
}

vk::SurfaceFormatKHR YalnSwapChain::chooseSurfaceFormat(const std::vector<vk::SurfaceFormatKHR>& availableFormats)
{
    for (const auto& availableFormat : availableFormats)
    {
        if (availableFormat.format == vk::Format::eB8G8R8A8Srgb &&
            availableFormat.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear)
        {
            return availableFormat;
        }
    }
    return availableFormats[0];
}

vk::PresentModeKHR YalnSwapChain::choosePresentMode(const std::vector<vk::PresentModeKHR>& availablePresentModes)
{
    for (const auto& availablePresentMode : availablePresentModes)
    {
        if (availablePresentMode == vk::PresentModeKHR::eMailbox)
        {
            return availablePresentMode;
        }
    }
    return vk::PresentModeKHR::eFifo;
}

vk::Extent2D YalnSwapChain::chooseSwapExtent(const vk::SurfaceCapabilitiesKHR& capabilities) const
{
    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max())
    {
        return capabilities.currentExtent;
    }
    return capabilities.minImageExtent;
}
