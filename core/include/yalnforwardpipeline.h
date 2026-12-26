#ifndef YALN_FORWARD_PIPELINE_H
#define YALN_FORWARD_PIPELINE_H

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "global_type.h"
#include "yalnframe.h"
#include "yalnforwardpass.h"
#include "yalngraphicspipeline.h"
#include "yalnshaderprogram.h"
#include "yalnshadow.h"

// ============================================================================
//  YalnSplitConfig —— 分屏对比渲染配置
//
//  启用后，同一个 RenderPass 内按 scissor 分两遍绘制同一份 drawItems：
//    左遍：scissor = [0, splitX)，材质按 leftOverride 替换
//    右遍：scissor = [splitX, width)，材质按 rightOverride 替换
//
//  为什么不用两张离屏纹理：scissor 已经把颜色/深度写入限制在各自半屏，
//  右半区的深度在左遍绘制期间保持 clear 值，互不干扰；一遍清屏即可。
//  代价是顶点/光栅化跑两遍（片元只落在各自半屏），对中等场景完全可接受。
// ============================================================================
struct YALN_CORE_EXPORT YalnSplitConfig
{
    bool  enabled = false;
    float splitX  = 0.5f;   // 竖线位置，归一化 [0,1]

    YalnMaterialOverride left;
    YalnMaterialOverride right;
};

// ============================================================================
//  YalnForwardFramePipeline —— 默认 Forward 整帧策略
//
//  默认包含两个逻辑 Pass：
//    - YalnForwardOpaquePass              主材质（item.material）
//    - YalnMaterialOverlayPass(Outline)   叠加材质（item.overlayMaterials[]）
//  FramePipeline 负责主渲染通道的 begin/end、清屏与 viewport/scissor。
//  可通过 addPass() 追加更多阶段的叠加 Pass（例如 Transparent），
//  或整体替换为自定义策略；需要独立渲染目标的 Pass（如 Shadow）应使用
//  自定义 IYalnFramePipeline。
// ============================================================================
class YALN_CORE_EXPORT YalnForwardFramePipeline : public IYalnFramePipeline
{
public:
    YalnForwardFramePipeline();
    ~YalnForwardFramePipeline() override = default;

    std::string_view name() const override { return "Forward"; }

    bool initialize(const IYalnDevice& device, const IYalnSwapChain& swapChain) override;
    void shutdown() override;
    bool recreate(const IYalnSwapChain& swapChain) override;

    void record(const YalnFrameContext& context) override;

    // 追加逻辑 Pass（接管所有权）；nullptr 被忽略。
    void addPass(std::unique_ptr<IYalnFramePass> pass);

    const std::vector<std::unique_ptr<IYalnFramePass>>& passes() const { return m_passes; }

    // 分屏对比：设置/关闭。配置按值拷贝，调用方可随时更新。
    void setSplit(const YalnSplitConfig& config) { m_split = config; }
    void clearSplit() { m_split.reset(); }
    const YalnSplitConfig* splitConfig() const { return m_split.has_value() ? &*m_split : nullptr; }

    // ---- 阴影扩展点实现 ----
    const YalnShadowMap* shadowMap() const override;
    void setShadowConfig(const YalnShadowConfig& config) override;

private:
    // 角落坐标轴 gizmo 的 Vulkan 资源（懒初始化：首次绘制时按 renderPass 创建）
    struct GizmoResources {
        std::unique_ptr<YalnSpirvShaderProgram> shader;
        std::unique_ptr<YalnGraphicsPipeline>   pipeline;
        vk::raii::Buffer   vertexBuffer{ nullptr };
        vk::raii::DeviceMemory vertexMemory{ nullptr };
        bool ready = false;
        bool init(const IYalnDevice& device,
                  const vk::raii::RenderPass& renderPass,
                  vk::SampleCountFlagBits samples);
        void destroy();
        ~GizmoResources() { destroy(); }
    };
    bool recordGizmo(const YalnFrameContext& context);

    std::vector<std::unique_ptr<IYalnFramePass>> m_passes;
    const IYalnDevice*    m_device = nullptr;
    const IYalnSwapChain* m_swapChain = nullptr;

    std::optional<YalnSplitConfig> m_split;
    GizmoResources m_gizmo;

    // 阴影 Pass：独立深度渲染目标，在主 RenderPass 之前录制
    std::unique_ptr<YalnForwardShadowPass> m_shadowPass;
    YalnShadowConfig m_shadowConfig;
};

#endif // YALN_FORWARD_PIPELINE_H
