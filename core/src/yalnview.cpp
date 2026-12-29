#include "../include/yalnconfigvalidator.h"
#include "../include/yalnlog.h"
#include "../include/yalnview.h"
#include "../include/yalnframe.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>

YalnView::YalnView() = default;

YalnView::~YalnView()
{
    // 先让设备空闲并释放帧循环相关资源，再交给成员的逆序析构
    m_renderer->shutdown();
    m_device->waitIdle();
}

// ======================== 帧策略注入 ========================

bool YalnView::setFramePipeline(std::unique_ptr<IYalnFramePipeline> impl)
{
    if (impl == nullptr)
    {
        YalnLog::error() << "[YalnView] setFramePipeline 不能为空，已忽略" << std::endl;
        return false;
    }

    if (m_initialized)
    {
        if (m_renderer == nullptr)
        {
            return false;
        }
        return m_renderer->setFramePipeline(std::move(impl));
    }

    m_framePipeline = std::move(impl);
    return true;
}

IYalnFramePipeline* YalnView::framePipeline() const
{
    if (m_renderer != nullptr)
    {
        if (IYalnFramePipeline* pipeline = m_renderer->framePipeline())
        {
            return pipeline;
        }
    }
    return m_framePipeline.get();
}

YalnRenderResources* YalnView::resources() const
{
    return m_renderer != nullptr ? m_renderer->resources() : nullptr;
}

YalnPipelineLibrary* YalnView::pipelineLibrary() const
{
    YalnRenderResources* res = resources();
    return res != nullptr ? &res->psos() : nullptr;
}

YalnMaterialLibrary* YalnView::materialLibrary() const
{
    YalnRenderResources* res = resources();
    return res != nullptr ? &res->materials() : nullptr;
}

YalnMeshLibrary* YalnView::meshLibrary() const
{
    YalnRenderResources* res = resources();
    return res != nullptr ? &res->meshes() : nullptr;
}

YalnMeshHandle YalnView::createMesh(std::unique_ptr<YalnMesh> mesh) const
{
    YalnMeshLibrary* lib = meshLibrary();
    if (lib == nullptr)
    {
        YalnLog::error() << "[YalnView] createMesh: 渲染器不可用" << std::endl;
        return YALN_INVALID_MESH;
    }
    return lib->add(std::move(mesh));
}

YalnPipelineHandle YalnView::createPipeline(const YalnPipelineConfig& config,
                                            const std::string&        name)
{
    if (!m_initialized || m_renderer == nullptr)
    {
        YalnLog::error() << "[YalnView] createPipeline: 初始化完成后才能创建管线" << std::endl;
        return YALN_INVALID_PIPELINE;
    }
    if (m_shaderProgram == nullptr || !m_shaderProgram->isValid())
    {
        YalnLog::error() << "[YalnView] createPipeline: 当前着色器程序不可用" << std::endl;
        return YALN_INVALID_PIPELINE;
    }
    return m_renderer->resources()->createPso(
        *m_device, m_renderPass->handle(), config, *m_shaderProgram, name);
}

YalnPipelineHandle YalnView::createPipeline(const YalnPipelineConfig& config,
                                            const IYalnShaderProgram& shaderProgram,
                                            const std::string&        name)
{
    if (!m_initialized || m_renderer == nullptr)
    {
        YalnLog::error() << "[YalnView] createPipeline: 初始化完成后才能创建管线" << std::endl;
        return YALN_INVALID_PIPELINE;
    }
    if (!shaderProgram.isValid())
    {
        YalnLog::error() << "[YalnView] createPipeline: 提供的着色器程序不可用" << std::endl;
        return YALN_INVALID_PIPELINE;
    }
    return m_renderer->resources()->createPso(
        *m_device, m_renderPass->handle(), config, shaderProgram, name);
}

YalnMaterialHandle YalnView::createMaterial(const YalnMaterialDesc& desc)
{
    if (!m_initialized || m_renderer == nullptr)
    {
        YalnLog::error() << "[YalnView] createMaterial: 初始化完成后才能创建材质" << std::endl;
        return YALN_INVALID_MATERIAL;
    }
    return m_renderer->resources()->createMaterial(desc);
}

YalnTextureHandle YalnView::createTexture(const YalnTextureDesc& desc)
{
    if (!m_initialized || m_renderer == nullptr)
    {
        YalnLog::error() << "[YalnView] createTexture: 初始化完成后才能创建纹理" << std::endl;
        return YALN_INVALID_TEXTURE;
    }
    return m_renderer->createTexture(desc);
}

// ======================== 初始化编排 ========================
// 不变的流程：实例 → 表面 → 设备 → 交换链 → 组合校验 →
//            渲染通道 → 管线 → 帧缓冲 → 渲染器
// 可变部分：XxxConfig（配置）与 setFramePipeline（帧策略）。
bool YalnView::initVulkan(std::string_view appName)
{
    if (m_initialized)
    {
        return true;
    }

    try
    {
        // 1. 实例 + 调试信使
        if (!createVulkanInstance(appName))
        {
            m_lastError = "Failed to create Vulkan instance";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 2. 窗口表面（由平台层实现并注入）
        if (!createSurface())
        {
            m_lastError = "Failed to create surface";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 3. 物理设备 + 逻辑设备 + 队列
        if (!m_device->initialize(*m_instance, *m_surface))
        {
            m_lastError = "Failed to initialize device";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 4. 交换链 + 图像视图
        if (!m_swapChain->create(*m_device, *m_surface))
        {
            m_lastError = "Failed to create swap chain";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 5. 组合合理性校验（依赖设备能力与交换链信息）
        std::vector<std::string> issues;
        if (!YalnConfigValidator::validate(*m_device, *m_swapChain,
                                          m_renderPassConfig, m_pipelineConfig, m_rendererConfig,
                                          issues))
        {
            for (const std::string& issue : issues)
            {
                YalnLog::error() << "[YalnView] 配置校验失败: " << issue << std::endl;
            }
            m_lastError = issues.front();
            return false;
        }

        // 6. 渲染通道（应用配置）
        if (!m_renderPass->create(*m_device, m_swapChain->format(), m_renderPassConfig))
        {
            m_lastError = "Failed to create render pass";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 7. 管线（应用配置 + 着色器程序；未注入程序时按配置路径内建 SPIR-V 实现）
        if (m_shaderProgram == nullptr)
        {
            m_shaderProgram = std::make_unique<YalnSpirvShaderProgram>(
                m_pipelineConfig.vertShaderPath, m_pipelineConfig.fragShaderPath);
        }
        if (!m_shaderProgram->load(*m_device))
        {
            m_lastError = "Failed to load shader program";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }
        if (!m_pipeline->create(*m_device, m_renderPass->handle(), m_pipelineConfig, *m_shaderProgram))
        {
            m_lastError = "Failed to create graphics pipeline";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 8. 帧缓冲（依赖交换链图像视图 + 渲染通道；含可选深度缓冲）
        if (!m_renderPass->createFramebuffers(*m_device, *m_swapChain))
        {
            m_lastError = "Failed to create framebuffers";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        // 9. 帧级策略：在渲染器 initialize 之前注入，避免先创建默认策略再替换
        if (m_framePipeline != nullptr)
        {
            if (!m_renderer->setFramePipeline(std::move(m_framePipeline)))
            {
                m_lastError = "Failed to set frame pipeline";
                YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
                return false;
            }
        }

        // 10. 渲染器：命令池/命令缓冲/同步对象/UBO/描述符（应用配置）
        if (!m_renderer->initialize(*m_device, *m_swapChain, *m_pipeline, m_rendererConfig))
        {
            m_lastError = "Failed to initialize renderer";
            YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
            return false;
        }

        m_initialized = true;
        return true;
    }
    catch (const std::exception& e)
    {
        // 兜底：Vulkan 调用抛出的 vk::SystemError 等一律转为可读错误
        m_lastError = std::string("initVulkan exception: ") + e.what();
        YalnLog::error() << "[YalnView] " << m_lastError << std::endl;
        return false;
    }
}

bool YalnView::createVulkanInstance(std::string_view appName)
{
    return m_instance->create(appName, getRequiredInstanceExtensions());
}

std::vector<const char*> YalnView::getRequiredInstanceExtensions()
{
    std::vector<const char*> requiredExtensions = {
        VK_KHR_SURFACE_EXTENSION_NAME
    };

#ifdef _WIN32
    requiredExtensions.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#elif defined(__linux__)
    requiredExtensions.push_back(VK_KHR_XCB_SURFACE_EXTENSION_NAME);
#elif defined(__APPLE__)
    requiredExtensions.push_back(VK_MVK_MACOS_SURFACE_EXTENSION_NAME);
#endif

    if (YalnVulkanInstance::validationLayerEnabled())
    {
        requiredExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    return requiredExtensions;
}

// ======================== 交换链重建 ========================

bool YalnView::recreateSwapChain()
{
    if (!m_initialized)
    {
        return false;
    }

    // 零尺寸守卫：窗口最小化/拖出屏幕时表面尺寸为 0，交换链无法合法创建。
    // 跳过本次重建（旧状态保持原样），等窗口恢复尺寸后 acquire/present
    // 会再次报 OUT_OF_DATE，自然触发重建。
    try
    {
        const vk::SurfaceCapabilitiesKHR caps =
            m_device->physicalDevice().getSurfaceCapabilitiesKHR(*m_surface->handle());
        if (caps.currentExtent.width == 0 || caps.currentExtent.height == 0)
        {
            return false;
        }
    }
    catch (const std::exception&)
    {
        return false;
    }

    try
    {
        m_device->waitIdle();

        const size_t oldImageCount = m_swapChain->images().size();
        const vk::SwapchainKHR oldSwapchain =
            m_swapChain->isValid() ? *m_swapChain->handle() : nullptr;

        // 事务式重建：旧帧缓冲先销毁，避免引用旧图像视图；
        // 但旧交换链在 create 失败时仍保持有效，失败后重建旧帧缓冲即可回退。
        m_renderPass->destroyFramebuffers();

        if (!m_swapChain->create(*m_device, *m_surface, oldSwapchain))
        {
            // 0x0/拖拽瞬间属于正常情况，不打印错误；恢复旧帧缓冲等待重试。
            (void)m_renderPass->createFramebuffers(*m_device, *m_swapChain);
            return false;
        }

        if (!m_renderPass->createFramebuffers(*m_device, *m_swapChain))
        {
            YalnLog::error() << "[YalnView] Failed to recreate framebuffers" << std::endl;
            return false;
        }

        // 仅当图像数量变化时才重建渲染器帧资源（uniform/描述符/命令缓冲/同步对象）。
        // 纯尺寸变化不需要：命令缓冲每帧重录（framebuffer 按新索引取），其余与尺寸无关。
        // 拖拽缩放期间每帧都可能重建，轻量路径（交换链+帧缓冲）才能保持流畅。
        if (m_swapChain->images().size() != oldImageCount)
        {
            if (!m_renderer->recreate(*m_swapChain, *m_pipeline))
            {
                YalnLog::error() << "[YalnView] Failed to recreate renderer" << std::endl;
                return false;
            }
        }
        return true;
    }
    catch (const std::exception& e)
    {
        YalnLog::error() << "[YalnView] recreateSwapChain exception: " << e.what() << std::endl;
        return false;
    }
}

// ======================== 帧循环 ========================

void YalnView::drawFrame()
{
    if (!m_initialized)
    {
        return;
    }

    // 重建失败可能留下空帧缓冲（例如 createFramebuffers 失败）。
    // 这里主动恢复，避免一直停在 NotReady、窗口只剩背景。
    if (m_renderPass->framebuffers().empty())
    {
        if (!recreateSwapChain() || m_renderPass->framebuffers().empty())
        {
            return;
        }
    }

    // 每帧准备输入：场景重算世界矩阵 → 渲染世界生成绘制项（绑定 GPU 缓冲）
    YalnFrameInput input;
    if (m_camera_ptr == nullptr)
    {
        return;
    }

    // 远距跳过渲染：仍照常 acquire/present，但提交空绘制列表（只清屏）
    m_farRenderSkipped = false;
    std::vector<YalnDrawItem> emptyDrawItems;
    if (m_farRenderEnabled)
    {
        const float dist = glm::length(m_camera_ptr->getPosition() -
                                       m_camera_ptr->getTarget());
        float threshold = m_farRenderDistance;
        if (threshold <= 0.0f)
        {
            glm::vec3 bMin, bMax;
            if (m_scene->worldBounds(bMin, bMax))
            {
                threshold = std::max(100.0f, glm::length(bMax - bMin) * 10.0f);
            }
            else
            {
                threshold = 1000.0f;
            }
        }
        if (dist > threshold)
        {
            m_farRenderSkipped = true;
        }
    }
    if (!m_farRenderSkipped)
    {
        m_scene->update(m_camera_ptr->getPosition());
        m_renderWorld.buildFrame(*m_scene, m_camera_ptr.get());
    }
    input.drawItems = m_farRenderSkipped
        ? static_cast<const std::vector<YalnDrawItem>*>(&emptyDrawItems)
        : &m_renderWorld.drawItems();
    input.lights    = &m_scene->lights();
    input.camera    = m_camera_ptr.get();

    try
    {
        auto result = m_renderer->drawFrame(*m_swapChain, *m_renderPass, input);

        // 交换链过期：尝试重建并当场补一帧。
        // 只重试一次：拖拽期间窗口可能连续变化，多次重试会在同一帧里
        // 反复销毁/创建交换链，反而放大空窗期。
        if (result == YalnFrameResult::SwapChainOutOfDate)
        {
            if (recreateSwapChain() &&
                m_swapChain->isValid() &&
                !m_renderPass->framebuffers().empty())
            {
                (void)m_renderer->drawFrame(*m_swapChain, *m_renderPass, input);
            }
        }
    }
    catch (const std::exception& e)
    {
        // 帧循环异常不能让平台层崩溃：记录后跳过本帧
        YalnLog::error() << "[YalnView] drawFrame exception: " << e.what() << std::endl;
    }
}

// ======================== 场景 ========================

void YalnView::clearScene()
{
    if (!m_initialized)
    {
        return;
    }
    m_device->waitIdle();
    m_scene->clear();
    m_renderWorld.clear();
}

void YalnView::clearModelScene()
{
    if (!m_initialized)
    {
        return;
    }
    m_device->waitIdle();
    m_scene->clearModel();
    m_renderWorld.clear();
}

bool YalnView::rebuildScene()
{
    if (!m_initialized)
    {
        YalnLog::error() << "[YalnView] rebuildScene: Vulkan 尚未初始化" << std::endl;
        return false;
    }
    m_device->waitIdle();

    // 场景实例需要最新的世界矩阵（重建通常发生在改树之后）
    m_scene->update(m_camera_ptr != nullptr ? m_camera_ptr->getPosition() : glm::vec3(0.0f));
    return m_renderWorld.sync(*m_scene, *m_device, m_renderer->commandPool());
}

// ======================== 其它 ========================

void YalnView::setCamera(YalnCameraPtr camera)
{
    m_camera_ptr = std::move(camera);
}

void YalnView::setAxisGizmo(const YalnAxisGizmoConfig& config)
{
    m_rendererConfig.axisGizmo = config;
    if (m_initialized && m_renderer)
    {
        m_renderer->setAxisGizmo(config);
    }
}

void YalnView::setShadowConfig(const YalnShadowConfig& config)
{
    m_rendererConfig.shadow = config;
    if (m_initialized && m_renderer)
    {
        m_renderer->setShadowConfig(config);
    }
}

void YalnView::setDebugView(YalnDebugView view)
{
    m_rendererConfig.debugView = view;
    if (m_initialized && m_renderer)
    {
        m_renderer->setDebugView(view);
    }
}
