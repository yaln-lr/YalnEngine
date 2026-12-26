#ifndef YALN_FRAME_H
#define YALN_FRAME_H

#include <vulkan/vulkan.hpp>

#include <array>
#include <cstdint>
#include <string_view>

#include "global_type.h"
#include "yalninterfaces.h"
#include "yalnpipelinelibrary.h"
#include "yalnmateriallibrary.h"

// ============================================================================
//  帧级渲染策略（Frame Pipeline / Frame Pass）
//
//  与 IYalnPipeline（Vulkan PSO）严格区分：
//    IYalnFramePipeline —— 整帧怎么组织（前向 / 延迟 / 后处理链）
//    IYalnFramePass     —— 整帧中的一个逻辑阶段（Shadow / Opaque / ...）
//    IYalnPipeline      —— 某个 Pass 内实际绑定的 Vulkan PSO
//
//  默认 Forward 策略只使用公开接口；自定义策略可实现 IYalnFramePipeline，
//  通过 YalnView::setFramePipeline() 注入，YalnRenderer 本身保持稳定。
// ============================================================================

// 材质覆盖（分屏对比渲染）：绘制 Pass 在解析 item.material /
// item.overlayMaterials 之前应用本覆盖。无效 primary 表示保留原主材质；
// overlayCount=0 表示保留原叠加材质，>0 表示用覆盖列表替换。
// 这是「同一份 drawItems 渲染两遍、每遍不同外观」的核心机制：
// 场景树与绘制项保持不动，只在录制时替换材质解析结果。
struct YALN_CORE_EXPORT YalnMaterialOverride
{
    YalnMaterialHandle primary = YALN_INVALID_MATERIAL;

    std::array<YalnMaterialHandle, 4> overlays{};
    std::uint8_t overlayCount = 0;
};

// 每帧阴影状态：由渲染器按当前光源与配置统一计算一次，
// 保证阴影 Pass 与主光照计算使用完全相同的光空间矩阵。
struct YALN_CORE_EXPORT YalnShadowFrameState
{
    bool      enabled = false;
    glm::mat4 lightSpaceMatrix{ 1.0f };
};

// 每帧录制时传给 FramePipeline / FramePass 的只读上下文。
// 所有指针在 record() 期间有效，实现不得保存。
struct YALN_CORE_EXPORT YalnFrameContext
{
    vk::CommandBuffer commandBuffer = VK_NULL_HANDLE;
    uint32_t          imageIndex = 0;

    // 非空时，绘制 Pass 按本覆盖替换材质（用于分屏左右不同模式）
    const YalnMaterialOverride* materialOverride = nullptr;

    const IYalnSwapChain*  swapChain  = nullptr;
    const IYalnRenderPass* renderPass = nullptr;
    const YalnCamera*      camera     = nullptr;

    // 本帧绘制项（由 YalnRenderWorld::buildFrame 生成，已绑定 GPU 缓冲）
    const std::vector<YalnDrawItem>* drawItems = nullptr;

    const YalnRendererConfig* rendererConfig = nullptr;
    const YalnPipelineLibrary* pipelines     = nullptr;
    const YalnMaterialLibrary* materials     = nullptr;

    // 渲染器为当前交换链图像分配好的 UBO 描述符集；无描述符布局时为空。
    vk::DescriptorSet frameDescriptorSet = VK_NULL_HANDLE;

    // 本帧阴影状态（光空间矩阵由渲染器统一计算并已写入 UBO）
    YalnShadowFrameState shadow;

    // 本帧太阳信息：指向太阳的世界方向（单位向量，= -方向光传播方向）；
    // hasSun=false 表示场景中没有平行光，叠加层据此隐藏太阳图标。
    // 独立阴影开关存在：即使关闭阴影，太阳图标仍能标识当前光源位置。
    glm::vec3 sunTowardLight{ 0.0f, 0.0f, 1.0f };
    bool      hasSun = false;
};

// 一个逻辑 Pass。默认 Forward 的 Opaque Pass 是它的一个实现。
// 默认 Forward 中由 FramePipeline 负责主渲染通道的 begin/end，
// 因此 Pass 只在当前激活的通道内录制绘制命令；自定义 FramePipeline
// 可以定义自己的渲染通道契约。
class YALN_CORE_EXPORT IYalnFramePass
{
public:
    virtual ~IYalnFramePass() = default;

    virtual std::string_view name() const = 0;
    virtual YalnPassMask     passMask() const = 0;

    // 交换链创建/重建时调用；无资源的 Pass 可保持默认实现。
    virtual bool initialize([[maybe_unused]] const IYalnDevice& device,
                            [[maybe_unused]] const IYalnSwapChain& swapChain)
    {
        return true;
    }

    virtual void shutdown() {}

    virtual bool recreate([[maybe_unused]] const IYalnSwapChain& swapChain)
    {
        return true;
    }

    // 录制本 Pass 的全部命令（是否 begin/end renderPass 由实现决定）
    virtual void record(const YalnFrameContext& context) = 0;
};

// 整帧策略。一个 View 一个 FramePipeline；内部可包含多个 FramePass。
class YALN_CORE_EXPORT IYalnFramePipeline
{
public:
    virtual ~IYalnFramePipeline() = default;

    virtual std::string_view name() const = 0;

    virtual bool initialize([[maybe_unused]] const IYalnDevice& device,
                            [[maybe_unused]] const IYalnSwapChain& swapChain)
    {
        return true;
    }

    virtual void shutdown() {}

    virtual bool recreate([[maybe_unused]] const IYalnSwapChain& swapChain)
    {
        return true;
    }

    virtual void record(const YalnFrameContext& context) = 0;

    // ---- 阴影扩展点 ----
    // 帧策略若持有阴影贴图资源，通过这里暴露给渲染器写入主管线描述符集。
    // 默认实现返回 nullptr（不支持阴影的策略保持兼容）。
    virtual const class YalnShadowMap* shadowMap() const { return nullptr; }

    // 运行期更新阴影配置（默认空实现；支持阴影的策略负责热重建资源）
    virtual void setShadowConfig([[maybe_unused]] const YalnShadowConfig& cfg) {}
};

#endif // YALN_FRAME_H
