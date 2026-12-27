#ifndef YALN_INTERFACES_H
#define YALN_INTERFACES_H

// ============================================================================
//  YalnEngine 核心接口契约
//
//  分层模式（与相机/网格一致）：
//      IYalnXxx    纯虚接口（零状态零实现）——上层只依赖它
//          ▲
//      YalnXxx     默认实现（Vulkan 后端）——可整体替换
//
//  扩展方式（二选一或组合）：
//      1. 继承扩展：实现 IYalnXxx（或派生默认实现重写个别方法），
//         通过 YalnView::setXxx() 注入；
//      2. 配置扩展：保持默认实现，通过 YalnXxxConfig 结构体定制行为。
//
//  封装边界：
//      接口方法签名只暴露「值类型」（vk::Format / vk::Extent2D / 句柄）
//      与配置结构体；创建逻辑、依赖顺序、资源生命周期全部封装在实现内部。
// ============================================================================

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "global_type.h"
#include "yalncamera.h"
#include "yalnbuffer.h"   // YalnGpuMesh 需要缓冲类型
#include "yalnlight.h"    // 场景级光源
#include "yalntexture.h"  // 纹理扩展点（YalnTextureDesc / 槽位常量）
#include "yalnrendertypes.h"
#include "yalnvertex.h"   // YalnVertexLayout（顶点输入配置）

class IYalnDevice;
class IYalnSwapChain;
class YalnMesh;

// 帧级策略与资源库（定义在各自头文件；接口层只前向声明）
class IYalnFramePipeline;
class YalnShadowMap;
class YalnPipelineLibrary;
class YalnMaterialLibrary;
class YalnRenderResources;

// ============================================================================
//  共享值类型
// ============================================================================

// 队列族索引（原 YalnDevice 内嵌结构，提升为共享类型供接口使用）
struct YALN_CORE_EXPORT YalnQueueFamilyIndices {
    std::optional<uint32_t> graphicsFamily;
    std::optional<uint32_t> presentFamily;
    bool isComplete() const {
        return graphicsFamily.has_value() && presentFamily.has_value();
    }
};

// 交换链支持详情
struct YALN_CORE_EXPORT YalnSwapChainSupportDetails {
    vk::SurfaceCapabilitiesKHR        capabilities;
    std::vector<vk::SurfaceFormatKHR> formats;
    std::vector<vk::PresentModeKHR>   presentModes;
};

// 帧循环结果（原 YalnRenderer::FrameResult，兼容别名见 yalnrenderer.h）
enum class YalnFrameResult {
    Rendered,            // 正常出帧
    SwapChainOutOfDate,  // 需要重建交换链
    NotReady,            // 场景尚未就绪，跳过
    Failed               // 提交/获取失败
};

// ============================================================================
//  配置契约（配置扩展的载体；默认值 = 默认实现的原始行为）
// ============================================================================

// ---- 渲染通道配置 ----
struct YALN_CORE_EXPORT YalnRenderPassConfig {
    bool enableDepth = false;  // 深度附件随帧缓冲自动分配/重建
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;

    vk::AttachmentLoadOp  colorLoadOp      = vk::AttachmentLoadOp::eClear;
    vk::AttachmentStoreOp colorStoreOp     = vk::AttachmentStoreOp::eStore;
    vk::ImageLayout       colorFinalLayout = vk::ImageLayout::ePresentSrcKHR;

    vk::AttachmentLoadOp  depthLoadOp      = vk::AttachmentLoadOp::eClear;
    vk::AttachmentStoreOp depthStoreOp     = vk::AttachmentStoreOp::eDontCare;

    static YalnRenderPassConfig makeDefault() { return {}; }
};

// ---- 图形管线配置 ----
// 约束：depthTest/depthWrite 要求渲染通道启用深度附件；samples 须与渲染通道一致
struct YALN_CORE_EXPORT YalnPipelineConfig {
    std::string vertShaderPath;
    std::string fragShaderPath;

    vk::PrimitiveTopology topology    = vk::PrimitiveTopology::eTriangleList;
    vk::PolygonMode       polygonMode = vk::PolygonMode::eFill;
    vk::CullModeFlags     cullMode    = vk::CullModeFlagBits::eBack;
    vk::FrontFace         frontFace   = vk::FrontFace::eCounterClockwise;
    float                 lineWidth   = 1.0f;

    bool          depthTest      = false;
    bool          depthWrite     = false;
    vk::CompareOp depthCompareOp = vk::CompareOp::eLessOrEqual;

    // 深度偏移（Depth Bias）：线框叠加到实体表面时避免 z-fighting。
    // 负值让片元深度更靠近相机，从而画在实体之上。
    bool  depthBiasEnable        = false;
    float depthBiasConstantFactor = 0.0f;
    float depthBiasClamp          = 0.0f;
    float depthBiasSlopeFactor    = 0.0f;

    // 渲染通道颜色附件数：主前向通道为 1；纯深度通道（阴影贴图）为 0。
    // Vulkan 要求管线颜色混合状态 attachmentCount 与 renderPass 一致。
    uint32_t colorAttachmentCount = 1;

    bool blendEnable = false;
    vk::BlendFactor blendSrcColorFactor = vk::BlendFactor::eSrcAlpha;
    vk::BlendFactor blendDstColorFactor = vk::BlendFactor::eOneMinusSrcAlpha;
    vk::BlendFactor blendSrcAlphaFactor = vk::BlendFactor::eOne;
    vk::BlendFactor blendDstAlphaFactor = vk::BlendFactor::eZero;

    std::vector<vk::DescriptorSetLayoutBinding> descriptorBindings;  // 空 = 无描述符

    // 语义化顶点布局（推荐）。设置后优先使用，自动转为 Vulkan 描述。
    // 未设置时回退到下面的兼容字段，两者都未设置时取 defaultForwardVertexLayout()。
    std::optional<YalnVertexLayout> vertexLayout;

    // 兼容字段：直接填 Vulkan 描述。vertexLayout 优先于它们。
    std::vector<vk::VertexInputBindingDescription>   vertexBindings;
    std::vector<vk::VertexInputAttributeDescription> vertexAttributes;

    // 默认与 shader.vert/frag 的 push_constant 块一致（world + baseColor）
    vk::PushConstantRange pushConstant =
        vk::PushConstantRange(vk::ShaderStageFlagBits::eVertex |
                              vk::ShaderStageFlagBits::eFragment,
                              0, sizeof(YalnMaterialPushConstants));

    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;

    static YalnPipelineConfig makeDefault();
};

// 视图角落的 XYZ 坐标轴方向指示器配置
enum class YalnAxisGizmoCorner {
    None,        // 隐藏
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};

struct YALN_CORE_EXPORT YalnAxisGizmoConfig {
    YalnAxisGizmoCorner corner = YalnAxisGizmoCorner::TopRight;
    float               sizePx = 96.0f;   // 角落方块尺寸（像素）
    float               axisLenNdc = 0.55f; // 轴长（相对角落半宽）
    bool                showSun = true;   // 坐标轴外围是否显示当前太阳位置图标
};

// ---- 阴影配置（方向光阴影贴图；独立渲染目标，由帧级策略驱动）----
// 参数集中在此，运行期可热更新（mapSize 变更触发阴影贴图重建）。
// 静态工具方法在 yalnshadow.cpp 实现，供帧策略挑选光源并计算光空间矩阵。
struct YALN_CORE_EXPORT YalnShadowConfig
{
    bool     enabled = false;   // 默认关闭，保证既有应用行为不变（Viewer 层按需开启）
    uint32_t mapSize = 2048;    // 阴影贴图分辨率（正方形，建议 1024/2048/4096）

    float     orthoExtent = 30.0f;                 // 光空间正交半宽（覆盖场景投影）
    glm::vec3 focusCenter{ 0.0f, 0.0f, 1.0f };     // 正交相机注视中心

    // 深度偏移：抑制 shadow acne，过大会导致 peter-panning（阴影脱离物体）
    float depthBiasConstant = 1.25f;  // 阴影 Pass 光栅化常量偏移
    float depthBiasSlope    = 2.50f;  // 阴影 Pass 光栅化斜率偏移
    float normalBias        = 0.02f;  // 采样侧沿法线的深度偏移
    float pcfSpread         = 1.0f;   // PCF 采样半径（texel 倍数）

    // 从灯光集合中挑选投射阴影的方向光；返回 nullptr 表示无可用光源
    static const YalnGPULight* findShadowLight(const YalnLightFrameData& lights);

    // 由方向光与配置计算光空间 VP 矩阵（世界坐标 -> 阴影贴图 NDC [0,1]）。
    // 深度 [0,1] 为 Vulkan 原生范围，Y 方向与主相机一致向下，
    // 因此 lightSpaceMatrix * worldPos 的 xy*0.5+0.5 可直接作贴图 UV。
    static glm::mat4 computeLightSpaceMatrix(const YalnGPULight& light,
                                             const YalnShadowConfig& config);

    // 根据场景世界包围盒自适应 focusCenter 与 orthoExtent：
    // 用包围球半径（乘 margin 留余量）作为正交半宽，保证任意光线方向下
    // 整个场景都落在阴影贴图覆盖范围内，避免大尺度模型影子丢失。
    static void fitToBounds(const glm::vec3& minB, const glm::vec3& maxB,
                            YalnShadowConfig& config, float margin = 1.15f);
};

// ---- 渲染诊断视图（学习/调试开关；运行期热切换，只改片段输出）----
//  数据通路：YalnRendererConfig::debugView → YalnRenderer → YalnFrameUniform::debugParams.x
//            → shader.frag 的 debugViewOutput()，不新增渲染 Pass 或描述符资源。
//  扩展步骤（新增一种诊断视图只需 3 处）：
//    1. 在此枚举 Count 之前追加一项（数值须与 shader.frag 的 kDebug* 常量一致）；
//    2. 在 kYalnDebugViewInfos 登记名称/说明/快捷键（Viewer 菜单与按钮自动生成）；
//    3. 在 shader.frag 的 debugViewOutput() / main() 增加对应分支与采样参数。
enum class YalnDebugView : uint32_t
{
    None = 0,              // 正常 Blinn-Phong + 3x3 PCF 阴影
    ShadowVisibility,      // 阴影可见性灰度（白=受光，黑=投影；调试阶段使用的灰度输出）
    ShadowCoverage,        // 光空间覆盖（绿=贴图内，红=越界；复现 orthoExtent 过小）
    ShadowNoBias,          // 关闭 normalBias、常量偏置与光栅化深度偏置（观察 shadow acne）
    ShadowHard,            // 关闭 PCF 单次采样（对比硬边与 3x3 PCF 柔化）
    WorldNormal,           // 世界空间平面法线（理解 normalBias 与 Vulkan Y 翻转）
    DirectOnly,            // 去掉环境光底色（突出直射光与阴影对比）
    Count
};

struct YALN_CORE_EXPORT YalnDebugViewInfo
{
    YalnDebugView    view;
    std::string_view label;
    std::string_view hint;
    const char*      shortcut = nullptr;   // nullptr = 无快捷键
    bool             requiresShadow = false;
};

// 诊断视图单一描述表：Viewer 的菜单与按钮面板由此自动生成，避免 UI 与枚举失步。
inline constexpr std::array<YalnDebugViewInfo, 7> kYalnDebugViewInfos = {{
    { YalnDebugView::None,           "正常渲染",       "Blinn-Phong 光照 + 3x3 PCF 阴影",                      "Alt+1", false },
    { YalnDebugView::ShadowVisibility, "阴影可见性灰度", "白=受光、黑=在阴影中；显示 3x3 PCF 的最终阴影因子",   "Alt+2", true  },
    { YalnDebugView::ShadowCoverage,   "光空间覆盖",     "绿=落在阴影贴图范围内，红=越界不受阴影（检验 orthoExtent）", "Alt+3", true },
    { YalnDebugView::ShadowNoBias,     "无偏置诊断",     "关闭 normalBias/常量/光栅化偏置，观察 shadow acne",  "Alt+4", true  },
    { YalnDebugView::ShadowHard,       "硬阴影对比",     "单次采样代替 3x3 PCF，对比阴影边缘柔化效果",        "Alt+5", true  },
    { YalnDebugView::WorldNormal,      "世界法线",       "RGB=世界空间面法线*0.5+0.5（解释 normalBias 方向）", "Alt+6", false },
    { YalnDebugView::DirectOnly,       "仅直射光",       "去掉环境光底色，直射光与投影对比更直观",            "Alt+7", false },
}};

// ---- 渲染器配置 ----
// 约束：maxFramesInFlight ∈ [1, 交换链图像数量]；uniformBinding 须存在于管线描述符绑定
struct YALN_CORE_EXPORT YalnRendererConfig {
    uint32_t maxFramesInFlight = 2;
    uint32_t uniformBinding    = 0;
    // 贴图采样器数组所在 binding（须与管线 descriptorBindings 中的采样器数组一致）
    uint32_t samplerArrayBinding = 1;
    // 阴影深度贴图所在 binding（须与管线 descriptorBindings 中的 sampler2DShadow 一致）
    uint32_t shadowMapBinding = 2;
    // 清除色（渲染窗口背景）：天空蓝——空场景与已加载场景共用同一片"天空"
    std::array<float, 4> clearColor = { 0.53f, 0.78f, 0.92f, 1.0f };
    // 角落坐标轴指示器（None 关闭；运行期可热更新）
    YalnAxisGizmoConfig axisGizmo;
    // 方向光阴影（运行期可热更新）
    YalnShadowConfig shadow;
    // 渲染诊断视图（运行期可热更新，默认正常渲染）
    YalnDebugView debugView = YalnDebugView::None;

    static YalnRendererConfig makeDefault() { return {}; }
};

// ---- 着色器程序配置（工厂参数）----
struct YALN_CORE_EXPORT YalnShaderProgramConfig {
    std::string vertPath;
    std::string fragPath;
    std::string entryPoint = "main";
};

// ============================================================================
//  单个网格的 GPU 资源（原 yalnscene.h 内定义，提升为共享类型）
// ============================================================================
struct YALN_CORE_EXPORT YalnGpuMesh {
    YalnBuffer vertexBuffer;
    YalnBuffer indexBuffer;
    uint32_t   indexCount = 0;
};

// 单个绘制项可携带的叠加材质上限（超出部分忽略并告警）。
// 用定长数组而非 vector：绘制项每帧重建（数百项），避免逐项堆分配。
inline constexpr std::uint32_t YALN_MAX_OVERLAY_MATERIALS = 4;

// 一次 draw call 的全部信息：GPU 缓冲 + 世界矩阵 + 材质/Pass 选择
// （同一网格多处实例共享同一份 GPU 缓冲；由 YalnRenderWorld 生成）
struct YALN_CORE_EXPORT YalnDrawItem {
    const YalnGpuMesh* gpuMesh = nullptr;
    glm::mat4          world{ 1.0f };

    // 材质句柄：默认 0；材质决定使用哪条管线、哪种材质参数
    YalnMaterialHandle material = YALN_DEFAULT_MATERIAL;

    // 额外叠加材质：由对应 passMask 的逻辑 Pass 在 Opaque 之后叠加绘制。
    // 每帧由 YalnRenderWorld 从 drawable 拷贝，属于每帧快照；定长存储无堆分配。
    std::array<YalnMaterialHandle, YALN_MAX_OVERLAY_MATERIALS> overlayMaterials{};
    std::uint8_t overlayCount = 0;

    // 该绘制项参与的 Pass 位掩码（默认全部 Pass）
    YalnPassMask passMask = YALN_PASS_ALL;

    // 可选：直接覆盖材质中的管线选择（调试/特殊对象用，默认无）
    YalnPipelineHandle pipelineOverride = YALN_INVALID_PIPELINE;

    // 调试/剔除用：源网格与世界空间包围盒
    // boundsValid=false 表示网格不提供局部包围盒，视锥剔除时一律保留（保守）
    const YalnMesh* mesh = nullptr;
    glm::vec3       boundsMin{ 0.0f };
    glm::vec3       boundsMax{ 0.0f };
    bool            boundsValid = false;
};

// ============================================================================
//  IYalnInstance —— Vulkan 实例（创建顺序第 1 位）
// ============================================================================
class YALN_CORE_EXPORT IYalnInstance
{
public:
    virtual ~IYalnInstance() = default;

    virtual bool create(std::string_view applicationName,
                        const std::vector<const char*>& extensions) = 0;
    virtual void destroy() {}

    virtual const vk::raii::Context&  context() const = 0;
    virtual const vk::raii::Instance& handle()  const = 0;
    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnSurface —— 窗口表面（第 2 位；由平台层注入创建好的表面）
// ============================================================================
class YALN_CORE_EXPORT IYalnSurface
{
public:
    virtual ~IYalnSurface() = default;

    // 平台层创建表面后交接到此处接管生命周期
    virtual void set(vk::raii::SurfaceKHR&& surface) = 0;
    virtual void destroy() = 0;

    virtual const vk::raii::SurfaceKHR& handle() const = 0;
    // C API 查询（如 vkGetPhysicalDeviceSurfaceSupportKHR）使用裸句柄
    virtual VkSurfaceKHR rawHandle() const = 0;
    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnDevice —— 物理设备挑选 + 逻辑设备 + 队列（第 3 位）
// ============================================================================
class YALN_CORE_EXPORT IYalnDevice
{
public:
    virtual ~IYalnDevice() = default;

    virtual bool initialize(const IYalnInstance& instance, const IYalnSurface& surface) = 0;
    virtual void waitIdle() const = 0;

    virtual const vk::raii::PhysicalDevice& physicalDevice() const = 0;
    virtual const vk::raii::Device&         device()         const = 0;
    virtual const vk::raii::Queue&          graphicsQueue()  const = 0;
    virtual const vk::raii::Queue&          presentQueue()   const = 0;
    virtual const YalnQueueFamilyIndices&   queueFamilies()  const = 0;

    virtual YalnSwapChainSupportDetails
        querySwapChainSupport(const vk::raii::PhysicalDevice& physicalDevice) const = 0;

    virtual uint32_t findMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties) const = 0;

    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnSwapChain —— 交换链 + 图像 + 视图（第 4 位；重建时仅销毁重建自身）
// ============================================================================
class YALN_CORE_EXPORT IYalnSwapChain
{
public:
    virtual ~IYalnSwapChain() = default;

    virtual bool create(const IYalnDevice& device,
                        const IYalnSurface& surface,
                        vk::SwapchainKHR oldSwapchain = nullptr) = 0;
    virtual void destroy() = 0;

    virtual const vk::raii::SwapchainKHR&   handle()     const = 0;
    virtual const std::vector<vk::Image>&   images()     const = 0;
    virtual const std::vector<vk::raii::ImageView>& imageViews() const = 0;
    virtual vk::Format   format() const = 0;
    virtual vk::Extent2D extent() const = 0;
    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnRenderPass —— 渲染通道 + 帧缓冲（第 5 位；帧缓冲随交换链重建）
// ============================================================================
class YALN_CORE_EXPORT IYalnRenderPass
{
public:
    virtual ~IYalnRenderPass() = default;

    virtual bool create(const IYalnDevice&    device,
                        vk::Format            colorFormat,
                        const YalnRenderPassConfig& config = YalnRenderPassConfig::makeDefault()) = 0;
    virtual bool createFramebuffers(const IYalnDevice& device, const IYalnSwapChain& swapChain) = 0;

    virtual void destroyFramebuffers() = 0;
    virtual void destroy() = 0;

    virtual const vk::raii::RenderPass&               handle()       const = 0;
    virtual const std::vector<vk::raii::Framebuffer>& framebuffers() const = 0;
    virtual bool hasDepth() const = 0;
    virtual vk::SampleCountFlagBits samples() const = 0;
    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnShader —— 单个着色器的抽象
//
//  每个 YalnShader 实例封装「一个着色器阶段」：它是什么阶段、入口点叫什么、
//  从哪里加载、模块生命周期归谁管。想支持哪个阶段就派生/添加哪个阶段的实现。
//
//  注意：stageInfo() 返回的信息引用已加载的模块，
//        在管线 create 期间着色器对象必须保持存活。
// ============================================================================
enum class YalnShaderStage {
    Vertex, Fragment, TessControl, TessEvaluation, Geometry, Compute
};

inline vk::ShaderStageFlagBits toVulkanShaderStage(YalnShaderStage stage)
{
    switch (stage)
    {
        case YalnShaderStage::Vertex:         return vk::ShaderStageFlagBits::eVertex;
        case YalnShaderStage::Fragment:       return vk::ShaderStageFlagBits::eFragment;
        case YalnShaderStage::TessControl:    return vk::ShaderStageFlagBits::eTessellationControl;
        case YalnShaderStage::TessEvaluation: return vk::ShaderStageFlagBits::eTessellationEvaluation;
        case YalnShaderStage::Geometry:       return vk::ShaderStageFlagBits::eGeometry;
        case YalnShaderStage::Compute:        return vk::ShaderStageFlagBits::eCompute;
    }
    return vk::ShaderStageFlagBits::eVertex;
}

inline std::string toString(YalnShaderStage stage)
{
    switch (stage)
    {
        case YalnShaderStage::Vertex:         return "Vertex";
        case YalnShaderStage::Fragment:       return "Fragment";
        case YalnShaderStage::TessControl:    return "TessControl";
        case YalnShaderStage::TessEvaluation: return "TessEvaluation";
        case YalnShaderStage::Geometry:       return "Geometry";
        case YalnShaderStage::Compute:        return "Compute";
    }
    return "Unknown";
}

class YALN_CORE_EXPORT IYalnShader
{
public:
    virtual ~IYalnShader() = default;

    virtual YalnShaderStage stage() const = 0;
    virtual std::string entryPoint() const = 0;

    // 读源数据 + 创建 ShaderModule（幂等：重复调用先卸载）
    virtual bool load(const vk::raii::Device& device) = 0;
    virtual void unload() = 0;
    virtual bool isValid() const = 0;

    virtual vk::PipelineShaderStageCreateInfo stageInfo() const = 0;
};

// ============================================================================
//  IYalnShaderProgram —— 着色器程序（着色器集合 + 组合规则）
//
//  程序 = 一组 IYalnShader。实现哪些阶段由派生/调用方决定，
//  但必须满足以下规则（load() 时校验，违反则失败并给出原因）：
//
//    图形程序：
//      - 必须实现 Vertex 与 Fragment（引擎约定；
//        Vulkan 本身允许无片元的深度 pre-pass，出现该需求时再放宽）
//      - TessControl 与 TessEvaluation 必须成对出现
//      - TessControl/TessEvaluation 需要 tessellationShader 设备特性
//      - Geometry 需要 geometryShader 设备特性
//    计算程序：
//      - 必须实现 Compute，且不得混入图形阶段
//    通用：
//      - 同一阶段不得重复；空程序非法；阶段混入（图形+计算）非法
// ============================================================================
class YALN_CORE_EXPORT IYalnShaderProgram
{
public:
    // 程序类型（按包含的阶段推断，供管线判断能否使用）
    enum class Type { Empty, Graphics, Compute, Mixed };

    virtual ~IYalnShaderProgram() = default;

    // 添加一个着色器（接管所有权）。已加载状态下拒绝添加（需重新 load）。
    virtual bool addShader(std::unique_ptr<IYalnShader> shader) = 0;

    // 加载全部着色器 + 校验组合规则与设备特性（幂等：重复调用先卸载）
    virtual bool load(const IYalnDevice& device) = 0;
    virtual void unload() = 0;

    virtual bool isValid() const = 0;
    virtual Type  type()  const = 0;

    virtual const std::vector<std::unique_ptr<IYalnShader>>& shaders() const = 0;

    // 供管线组装 vk::PipelineShaderStageCreateInfo（顺序无关）
    virtual std::vector<vk::PipelineShaderStageCreateInfo> stageInfos() const = 0;
};

// ============================================================================
//  IYalnPipeline —— 管线布局 + 图形管线（第 6 位；依赖渲染通道与着色器程序）
// ============================================================================
class YALN_CORE_EXPORT IYalnPipeline
{
public:
    virtual ~IYalnPipeline() = default;

    virtual bool create(const IYalnDevice&          device,
                        const vk::raii::RenderPass&  renderPass,
                        const YalnPipelineConfig&    config,
                        const IYalnShaderProgram&    shaderProgram) = 0;
    virtual void destroy() = 0;

    virtual const vk::raii::DescriptorSetLayout& descriptorSetLayout() const = 0;
    virtual const vk::raii::PipelineLayout&      layout()             const = 0;
    virtual const vk::raii::Pipeline&            handle()             const = 0;
    virtual const YalnPipelineConfig&            config()             const = 0;

    // 供渲染器判断是否需要创建/绑定描述符集与推常量
    virtual bool hasDescriptorSets() const = 0;
    virtual bool hasPushConstants()  const = 0;

    virtual bool isValid() const = 0;
};

// ============================================================================
//  IYalnScene —— 场景容器（纯 CPU 场景树）
//
//  场景 = 一棵以 root 为根的节点树（YalnNode/YalnGroupNode/YalnLeafNode）。
//  update() 每帧自顶向下重算世界矩阵并收集可绘制实例（instances）；
//  GPU 驻留与绘制项生成由 YalnRenderWorld 负责，本接口不依赖 Vulkan。
// ============================================================================
class YalnNode;
struct YalnDrawableInstance;
struct YalnLightFrameData;

class YALN_CORE_EXPORT IYalnScene
{
public:
    virtual ~IYalnScene() = default;

    // ---- 场景树 ----
    // 替换根节点（共享所有权；最后一个持有者释放时销毁）
    virtual void setRoot(std::shared_ptr<YalnNode> root) = 0;
    virtual std::shared_ptr<YalnNode> root() = 0;

    // 模型场景子根：它是 root() 的子节点，承载具体模型/场景树。
    // 加载模型时只替换该子根，root() 上的常驻节点（如太阳灯）不受影响。
    // 默认实现退化为整树操作，保持既有 IYalnScene 实现兼容。
    virtual void setModelRoot(std::shared_ptr<YalnNode> root)
    {
        if (root) { setRoot(std::move(root)); }
    }
    virtual std::shared_ptr<YalnNode> modelRoot() { return root(); }
    virtual void clearModel() { clear(); }

    // 每帧调用：重算世界矩阵 + 收集可绘制实例。
    // cameraPosition 供公告板等行为节点使用。
    virtual void update(const glm::vec3& cameraPosition = glm::vec3(0.0f)) = 0;

    // update() 之后有效；YalnRenderWorld 据此生成绘制项
    virtual const std::vector<YalnDrawableInstance>& instances() const = 0;

    // 整棵场景树的世界空间包围盒（update() 后有效）；
    // 返回 false 表示场景没有可提供包围盒的网格。供阴影正交范围等自适应使用。
    virtual bool worldBounds(glm::vec3& /*minB*/, glm::vec3& /*maxB*/) const { return false; }

    // ---- 灯光 ----
    // 场景级光源（Ambient/Directional/Point/Spot），场景共享所有权；
    // 渲染器每帧打包进 YalnFrameUniform，动态光源上限 YALN_MAX_LIGHTS
    // 兼容入口：把一盏光源包装成 YalnLightNode 挂到根节点下（等价于
    // root()->addChild(make_shared<YalnLightNode>(light))）。
    virtual void addLight(std::shared_ptr<YalnLight> light) = 0;
    // 当前帧的灯光收集结果（update() 后有效，已应用场景树世界变换）
    virtual const YalnLightFrameData& lights() const = 0;

    // 清空场景树与光源（GPU 驻留由调用方另行清理，见 YalnRenderWorld::clear）
    virtual void clear() = 0;

    virtual bool isEmpty() const = 0;   // 整棵树没有任何绘制项
};

// ============================================================================
//  YalnFrameInput —— 一帧的只读渲染输入
//
//  由 YalnView 在 drawFrame 前准备好（场景 update → 渲染世界 buildFrame），
//  渲染器与 Pass 只消费该结构，不再直接依赖 IYalnScene / 场景树。
//  指针在 drawFrame 期间有效，实现不得保存。
// ============================================================================
struct YALN_CORE_EXPORT YalnFrameInput
{
    const std::vector<YalnDrawItem>*                   drawItems = nullptr;
    const YalnLightFrameData*                          lights    = nullptr;
    YalnCamera*                                        camera    = nullptr;
};

// ============================================================================
//  IYalnRenderer —— 帧循环 GPU 侧状态 + drawFrame（第 7 位）
// ============================================================================
class YALN_CORE_EXPORT IYalnRenderer
{
public:
    virtual ~IYalnRenderer() = default;

    virtual bool initialize(const IYalnDevice&        device,
                            const IYalnSwapChain&     swapChain,
                            const IYalnPipeline&      pipeline,
                            const YalnRendererConfig& config = YalnRendererConfig::makeDefault()) = 0;

    // 交换链重建后调用：重建依赖交换链图像数量的资源
    virtual bool recreate(const IYalnSwapChain& swapChain, const IYalnPipeline& pipeline) = 0;
    virtual void shutdown() = 0;

    // 只消费已经准备好的帧输入（场景更新与绘制项生成由调用方完成）
    virtual YalnFrameResult drawFrame(const IYalnSwapChain&  swapChain,
                                      const IYalnRenderPass& renderPass,
                                      const YalnFrameInput&  input) = 0;

    // 供场景上传网格缓冲时复用
    virtual const vk::raii::CommandPool& commandPool() const = 0;

    virtual const YalnRendererConfig& config() const = 0;
    virtual bool isValid() const = 0;

    // 运行期更新角落坐标轴指示器配置（默认空实现，兼容不支持的实现）
    virtual void setAxisGizmo(const YalnAxisGizmoConfig& /*cfg*/) {}

    // 运行期更新阴影配置（默认空实现，兼容不支持的实现）
    virtual void setShadowConfig(const YalnShadowConfig& /*cfg*/) {}

    // 运行期更新渲染诊断视图（默认空实现，兼容不支持的实现）
    virtual void setDebugView(YalnDebugView /*view*/) {}

    // ---- 纹理扩展点：创建 GPU 纹理（槽位模型，详见 docs/纹理材质系统设计说明.md）----
    // 槽位已满或参数非法返回无效句柄；纹理随渲染器生命周期管理。
    virtual YalnTextureHandle createTexture([[maybe_unused]] const YalnTextureDesc& desc)
    {
        return YALN_INVALID_TEXTURE;
    }

    // ---- 帧级策略与资源库扩展点 ----
    // 默认实现返回 false/nullptr；自定义渲染器可不支持。
    virtual bool setFramePipeline(
        [[maybe_unused]] std::unique_ptr<IYalnFramePipeline>&& pipeline)
    {
        return false;
    }

    virtual IYalnFramePipeline* framePipeline() const { return nullptr; }

    // 应用级资源聚合（PSO / 材质 / 纹理）：自定义渲染器可返回 nullptr。
    virtual YalnRenderResources*       resources()       { return nullptr; }
    virtual const YalnRenderResources* resources() const { return nullptr; }

    virtual YalnPipelineLibrary*       pipelineLibrary()       { return nullptr; }
    virtual const YalnPipelineLibrary* pipelineLibrary() const { return nullptr; }

    virtual YalnMaterialLibrary*       materialLibrary()       { return nullptr; }
    virtual const YalnMaterialLibrary* materialLibrary() const { return nullptr; }
};

#endif // YALN_INTERFACES_H
