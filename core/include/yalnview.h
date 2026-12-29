#ifndef YALN_VIEW_H
#define YALN_VIEW_H

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "global_type.h"

#include "yalncamera.h"
#include "yalnmesh.h"
#include "yalninterfaces.h"
#include "yalnshaderprogram.h"
#include "yalnmateriallibrary.h"
#include "yalnpipelinelibrary.h"

class IYalnFramePipeline;

// 组合的各个子系统：接口 + 默认实现（默认实现可整体替换）
#include "yalnrenderworld.h"
#include "yalnvulkaninstance.h"
#include "yalnsurface.h"
#include "yalndevice.h"
#include "yalnswapchain.h"
#include "yalnrenderpass.h"
#include "yalngraphicspipeline.h"
#include "yalnscene.h"
#include "yalnrenderer.h"

// ============================================================================
//  YalnView
//  职责：仅做「编排 + 对外门面」。
//    - 按顺序驱动各子系统初始化（不变的流程）；
//    - 各子系统行为通过 XxxConfig 结构体定制（配置扩展）；
//    - 帧策略通过 setFramePipeline() 注入（唯一的实现替换入口）；
//    - 初始化前由 YalnConfigValidator 做组合合理性校验。
//
//  设计说明：子系统实现注入（setInstance/setDevice/...）已移除。
//  这些接口在项目内零调用，且每条 setXxx 都会让门面多知道一个子系统细节；
//  需要替换后端时，直接在派生类里重写 createXxx/初始化流程即可。
// ============================================================================
class YALN_CORE_EXPORT YalnView
{
public:
    YalnView();
    virtual ~YalnView();

    YalnView(const YalnView&)            = delete;
    YalnView& operator=(const YalnView&) = delete;

    // 按顺序初始化全部 Vulkan 子系统（失败时查看 lastError()）
    bool initVulkan(std::string_view appName);

    // ==================== 帧策略注入（唯一的实现替换入口）====================
    // 初始化前保存，初始化时转交渲染器；初始化后直接热替换。
    bool setFramePipeline(std::unique_ptr<IYalnFramePipeline> pipeline);

    // ==================== 配置注入（配置扩展）====================
    void setRenderPassConfig(const YalnRenderPassConfig& config) { m_renderPassConfig = config; }
    void setPipelineConfig(const YalnPipelineConfig&    config) { m_pipelineConfig  = config; }
    void setRendererConfig(const YalnRendererConfig&    config) { m_rendererConfig  = config; }
    // 运行期热更新角落坐标轴指示器（初始化后亦可调用）
    void setAxisGizmo(const YalnAxisGizmoConfig& config);
    // 运行期热更新方向光阴影配置（初始化后亦可调用；分辨率变更会重建阴影贴图）
    void setShadowConfig(const YalnShadowConfig& config);
    // 运行期热更新渲染诊断视图（初始化后亦可调用，下一帧生效）
    void setDebugView(YalnDebugView view);
    // 远距跳过渲染：相机到视点距离超过阈值时只清屏、不提交场景绘制项
    // threshold <= 0 表示自动阈值（场景包围球半径 × 20，且不小于 100）
    void setFarRenderEnabled(bool enabled) { m_farRenderEnabled = enabled; }
    bool isFarRenderEnabled() const { return m_farRenderEnabled; }
    void setFarRenderDistance(float distance) { m_farRenderDistance = std::max(0.0f, distance); }
    float farRenderDistance() const { return m_farRenderDistance; }
    bool isFarRenderSkipped() const { return m_farRenderSkipped; }

    // 着色器路径（写进管线配置；默认为运行目录下的 ../shaders/*.spv）
    void setShaderPaths(const std::string& vertPath, const std::string& fragPath)
    {
        m_pipelineConfig.vertShaderPath = vertPath;
        m_pipelineConfig.fragShaderPath = fragPath;
    }

    // 相机
    void          setCamera(YalnCameraPtr camera);
    YalnCameraPtr camera() const { return m_camera_ptr; }

    // 清空场景（等待设备空闲后重置整个场景树，绘制项/GPU 缓冲一并释放）
    void clearScene();

    // 只清空模型场景子根（保留主 root 上的太阳灯等常驻节点），
    // 并同步释放模型绘制项的 GPU 缓冲；切换模型时用此方法而非 clearScene。
    void clearModelScene();

    // 手动重建场景 GPU 缓冲（直接操作场景树后调用）
    bool rebuildScene();

    // ==================== 子系统访问 ====================
    // 默认实现特有方法（如 YalnVulkanInstance::validationLayerEnabled）
    // 可通过具体类型访问：static_cast<const YalnVulkanInstance&>(vulkanInstance())
    const IYalnInstance&  vulkanInstance() const { return *m_instance; }
    IYalnSurface&         surface()        const { return *m_surface; }
    const IYalnDevice&    device()         const { return *m_device; }
    const IYalnSwapChain& swapChain()      const { return *m_swapChain; }
    const IYalnRenderPass& renderPass()    const { return *m_renderPass; }
    const IYalnPipeline&  pipeline()       const { return *m_pipeline; }
    IYalnRenderer&        renderer()       const { return *m_renderer; }
    std::shared_ptr<IYalnScene> scene()     const { return m_scene; }   // 共享场景对象
    IYalnScene&           sceneRef()       const { return *m_scene; }   // 引用别名
    std::shared_ptr<IYalnScene> scenePtr() const { return m_scene; }   // 兼容别名

    IYalnShaderProgram* shaderProgram() const { return m_shaderProgram.get(); }
    IYalnFramePipeline* framePipeline() const;

    // 视锥剔除统计（上一帧）：可见绘制项数 / 被剔除数 / 实例总数
    struct DrawStats
    {
        std::size_t visible;
        std::size_t culled;
        std::size_t instances;
    };
    DrawStats drawStats() const
    {
        return { m_renderWorld.lastVisibleCount(),
                 m_renderWorld.lastCulledCount(),
                 m_renderWorld.lastInstanceCount() };
    }
    void setFrustumCullingEnabled(bool enabled)
    {
        m_renderWorld.setFrustumCullingEnabled(enabled);
    }
    bool isFrustumCullingEnabled() const
    {
        return m_renderWorld.isFrustumCullingEnabled();
    }

    // 应用级资源（初始化后可用）：PSO / 材质 / 纹理 / 网格的统一入口
    YalnRenderResources*       resources() const;
    YalnPipelineLibrary*       pipelineLibrary() const;
    YalnMaterialLibrary*       materialLibrary() const;
    YalnMeshLibrary*           meshLibrary() const;

    // 注册网格（接管所有权，返回句柄）；网格是纯 CPU 资源，无需等待初始化。
    YalnMeshHandle createMesh(std::unique_ptr<YalnMesh> mesh) const;

    // 便捷扩展：使用当前着色器程序创建一条新 PSO 并登记。
    // 需要不同着色器时，自行创建 IYalnPipeline 后调用 pipelineLibrary()->addPipeline()。
    YalnPipelineHandle createPipeline(const YalnPipelineConfig& config,
                                      const std::string&        name = {});

    // 使用调用方提供的着色器程序创建管线（例如白膜/线框等需要不同 shader 的 PSO）。
    // shaderProgram 必须已 load()；管线只引用它，不接管所有权。
    YalnPipelineHandle createPipeline(const YalnPipelineConfig& config,
                                      const IYalnShaderProgram& shaderProgram,
                                      const std::string&        name = {});

    // 便捷扩展：创建材质（句柄用于 YalnDrawable::setMaterial）
    YalnMaterialHandle createMaterial(const YalnMaterialDesc& desc);

    // 便捷扩展：创建 GPU 纹理（RGBA8 内存 → 槽位句柄，用于材质 albedoTexture）。
    // 纹理随渲染器生命周期管理；槽位已满返回无效句柄。
    YalnTextureHandle createTexture(const YalnTextureDesc& desc);

    vk::Extent2D swapChainExtent() const { return m_swapChain->extent(); }

    bool isInitialized() const { return m_initialized; }

    // 初始化失败时的人类可读错误（组合校验结果 / 底层异常信息）
    const std::string& lastError() const { return m_lastError; }

protected:
    virtual bool init() { return true; }

    // 由平台层实现：使用自己的窗口句柄创建表面并写入 surface()
    virtual bool createSurface() = 0;

    // 实例级扩展（默认含 surface 扩展与校验层调试扩展）
    virtual std::vector<const char*> getRequiredInstanceExtensions();

    // 帧循环与交换链重建（由平台层在定时器/尺寸变化时驱动）
    virtual bool recreateSwapChain();
    void         drawFrame();

private:
    bool createVulkanInstance(std::string_view appName);

    // ------------------------------------------------------------------
    // 成员声明顺序 = 创建顺序；析构逆序，保证 instance 最后销毁。
    // 接口指针默认指向默认实现，可在 initVulkan 前整体替换。
    // ------------------------------------------------------------------
    std::unique_ptr<IYalnInstance>   m_instance    = std::make_unique<YalnVulkanInstance>();
    std::unique_ptr<IYalnSurface>    m_surface     = std::make_unique<YalnSurface>();
    std::unique_ptr<IYalnDevice>     m_device      = std::make_unique<YalnDevice>();
    std::unique_ptr<IYalnSwapChain>  m_swapChain   = std::make_unique<YalnSwapChain>();
    std::unique_ptr<IYalnRenderPass> m_renderPass  = std::make_unique<YalnRenderPass>();

    // 可选着色器程序：nullptr 时管线按 m_pipelineConfig 的路径内建
    std::unique_ptr<IYalnShaderProgram> m_shaderProgram;

    std::unique_ptr<IYalnPipeline>   m_pipeline    = std::make_unique<YalnGraphicsPipeline>();
    std::unique_ptr<IYalnFramePipeline> m_framePipeline;
    std::unique_ptr<IYalnRenderer>   m_renderer    = std::make_unique<YalnRenderer>();
    std::shared_ptr<IYalnScene>      m_scene       = std::make_shared<YalnScene>();

    // 场景的 GPU 驻留视图（与场景图分离；rebuildScene 时全量同步）
    YalnRenderWorld m_renderWorld;

    // 可插拔配置（默认值与原行为完全一致）
    YalnRenderPassConfig m_renderPassConfig = YalnRenderPassConfig::makeDefault();
    YalnPipelineConfig   m_pipelineConfig   = YalnPipelineConfig::makeDefault();
    YalnRendererConfig   m_rendererConfig   = YalnRendererConfig::makeDefault();

    YalnCameraPtr m_camera_ptr = nullptr;
    bool          m_initialized = false;

    // 远距跳过渲染（缩放拉远到阈值外时省去场景绘制）
    bool  m_farRenderEnabled  = false;
    float m_farRenderDistance = 0.0f;
    bool  m_farRenderSkipped  = false;

    std::string m_lastError;
};

#endif // YALN_VIEW_H
