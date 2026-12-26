#ifndef YALN_FORWARD_PASS_H
#define YALN_FORWARD_PASS_H

#include <memory>

#include "global_type.h"
#include "yalnframe.h"
#include "yalngraphicspipeline.h"
#include "yalnrendertypes.h"
#include "yalnshaderprogram.h"
#include "yalnshadow.h"

// ============================================================================
//  YalnForwardOpaquePass —— 默认前向不透明 Pass
//
//  完全通过公开数据工作：
//    drawItems → 主材质 → 材质引用管线 → PSO → drawIndexed
//  批处理顺序：pipeline → material → mesh（减少状态切换）。
//
//  渲染通道约定：默认 YalnForwardFramePipeline 负责 beginRenderPass /
//  viewport / endRenderPass；本 Pass 只在当前激活的通道内录制绘制命令。
// ============================================================================
class YALN_CORE_EXPORT YalnForwardOpaquePass : public IYalnFramePass
{
public:
    std::string_view name() const override { return "Forward.Opaque"; }
    YalnPassMask passMask() const override { return ::passMask(YalnPassKind::Opaque); }

    void record(const YalnFrameContext& context) override;
};

// ============================================================================
//  YalnMaterialOverlayPass —— 通用叠加材质 Pass（方案 A 的第二个逻辑 Pass）
//
//  与 OpaquePass 共享同一批处理实现，区别只在数据来源：
//    - OpaquePass       只画 item.material（主材质）
//    - OverlayPass      画 item.overlayMaterials[]（叠加材质）
//
//  Pass 由构造时指定的 YalnPassKind 决定自己在哪个阶段绘制（如 Outline）。
//  材质自身的 passMask 必须包含该 Pass 位才会被绘制；叠加材质无效时跳过，
//  不回退默认材质（避免意外重画一遍）。
//
//  Pass 常驻在 Forward 的 Pass 列表中，没有 enable 开关：没有任何 drawable
//  携带对应阶段的叠加材质时，它遍历到的批次为空，不录制任何绘制命令。
// ============================================================================
class YALN_CORE_EXPORT YalnMaterialOverlayPass : public IYalnFramePass
{
public:
    explicit YalnMaterialOverlayPass(YalnPassKind pass) : m_pass(pass) {}

    std::string_view name() const override { return "Forward.MaterialOverlay"; }
    YalnPassMask passMask() const override { return ::passMask(m_pass); }

    YalnPassKind pass() const { return m_pass; }
    void setPass(YalnPassKind pass) { m_pass = pass; }

    void record(const YalnFrameContext& context) override;

private:
    YalnPassKind m_pass;
};

// ============================================================================
//  YalnForwardShadowPass —— 方向光阴影贴图 Pass（独立深度渲染目标）
//
//  与主前向通道的区别：本 Pass 自己 begin/end 一张纯深度 RenderPass
//  （YalnShadowMap），绘制所有参与 YalnPassKind::Shadow 的投射者，
//  结束后用管线屏障把深度附件从写入态同步到着色器只读态，供主通道 PCF 采样。
//
//  设计要点：
//    - 阴影贴图与交换链无关，只在 initialize / setConfig(mapSize 变化) 时重建；
//    - 使用与主前向管线相同的描述符布局（共享 frameDescriptorSet / UBO），
//      光空间矩阵由渲染器统一计算，保证写入与采样两侧严格一致；
//    - 投射者筛选沿用 drawItem.passMask 与 material.passMask 的 Shadow 位。
// ============================================================================
class YALN_CORE_EXPORT YalnForwardShadowPass : public IYalnFramePass
{
public:
    YalnForwardShadowPass();
    ~YalnForwardShadowPass() override;

    std::string_view name() const override { return "Forward.Shadow"; }
    YalnPassMask passMask() const override { return ::passMask(YalnPassKind::Shadow); }

    bool initialize(const IYalnDevice& device, const IYalnSwapChain& swapChain) override;
    void shutdown() override;
    bool recreate(const IYalnSwapChain& swapChain) override;

    void record(const YalnFrameContext& context) override;

    // 运行期更新阴影配置；mapSize/偏移变更时重建阴影贴图与管线
    void setConfig(const YalnShadowConfig& config);
    const YalnShadowMap* shadowMap() const { return m_shadow.isValid() ? &m_shadow : nullptr; }

private:
    bool createPipeline(const IYalnDevice& device);
    void destroyPipeline();

    YalnShadowConfig m_config;
    const IYalnDevice* m_device = nullptr;

    YalnShadowMap m_shadow;
    std::unique_ptr<YalnSpirvShaderProgram> m_shader;
    std::unique_ptr<YalnGraphicsPipeline>   m_pipeline;
};

#endif // YALN_FORWARD_PASS_H
