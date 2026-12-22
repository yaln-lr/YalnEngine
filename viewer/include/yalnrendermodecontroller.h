#ifndef YALN_RENDER_MODE_CONTROLLER_H
#define YALN_RENDER_MODE_CONTROLLER_H

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "global_type.h"
#include "yalnrendertypes.h"
#include "yalnview.h"
#include "yalnmodematerial.h"

class YalnDrawable;
class YalnNode;

// ============================================================================
//  YalnRenderMode —— Viewer 的五种渲染模式
//
//    Normal       正常渲染（使用场景自身的材质颜色）
//    WhiteModel   白膜渲染（白膜材质 + 白膜 PSO，忽略顶点色）
//    Wireframe    网格渲染（线框材质 + 线框 PSO）
//    WhiteAndWire 白膜 + 网格叠加（白膜主材质 + 线框叠加材质）
//    NormalAndWire 正常渲染 + 网格叠加（原主材质 + 线框叠加材质）
//
//  切换只改 drawable 上的主材质句柄与叠加材质列表，不重建 GPU 资源，
//  不持有任何 Pass 指针或 enable 开关，下一帧生效。
// ============================================================================
enum class YalnRenderMode : uint8_t
{
    Normal,
    WhiteModel,
    Wireframe,
    WhiteAndWire,
    NormalAndWire
};

inline std::string_view toString(YalnRenderMode mode)
{
    switch (mode)
    {
        case YalnRenderMode::Normal:        return "正常渲染";
        case YalnRenderMode::WhiteModel:    return "白膜渲染";
        case YalnRenderMode::Wireframe:     return "网格渲染";
        case YalnRenderMode::WhiteAndWire:  return "白膜+网格";
        case YalnRenderMode::NormalAndWire: return "正常+网格";
    }
    return "未知";
}

// 渲染模式对应的材质解析结果（供分屏材质覆盖使用）。
// primary 无效 = 保留原主材质；overlayCount=0 = 保留原叠加材质。
struct YalnModeMaterialSet
{
    YalnMaterialHandle primary = YALN_INVALID_MATERIAL;
    YalnMaterialHandle overlays[4]{};
    std::uint8_t overlayCount = 0;
};

// 解析模式 → 材质句柄（不修改任何 drawable）。
// 首次用到白膜/线框时会懒加载对应 PSO/材质；初始化前或材质不可用时
// 返回 Normal（全无效），调用方应据此决定是否显示错误。
inline YalnModeMaterialSet materialsForMode(YalnRenderMode mode,
                                            YalnMaterialHandle white,
                                            YalnMaterialHandle wire)
{
    YalnModeMaterialSet set;
    switch (mode)
    {
        case YalnRenderMode::Normal:
            break;
        case YalnRenderMode::WhiteModel:
            set.primary = white;
            break;
        case YalnRenderMode::Wireframe:
            set.primary = wire;
            break;
        case YalnRenderMode::WhiteAndWire:
            set.primary = white;
            set.overlays[0] = wire;
            set.overlayCount = 1;
            break;
        case YalnRenderMode::NormalAndWire:
            set.overlays[0] = wire;
            set.overlayCount = 1;
            break;
    }
    return set;
}

// ============================================================================
//  YalnRenderModeController
//
//  持有 YalnView 引用，负责：
//    - 首次进入相应模式时创建白膜/线框 PSO 及引用它们的“模式材质”；
//    - 保存/恢复每个 drawable 的原始主材质与叠加材质列表；
//    - 按模式设置主材质与叠加材质。
//
//  场景重新加载后必须调用 refreshScene() 重新采集快照。
// ============================================================================
class YalnRenderModeController
{
public:
    explicit YalnRenderModeController(YalnView& view);
    ~YalnRenderModeController();

    YalnRenderMode mode() const { return m_mode; }
    std::string_view modeName() const { return toString(m_mode); }

    bool setMode(YalnRenderMode mode);

    // 查询某模式对应的材质句柄（懒加载 PSO/材质，但不修改 drawable）。
    // 分屏渲染用本方法取得左右两侧的模式材质，注入帧上下文的材质覆盖。
    YalnModeMaterialSet materialsFor(YalnRenderMode mode);

    // 场景重建后调用：重新收集 drawable 及其原始材质状态。
    void refreshScene();

private:
    struct DrawableState
    {
        std::shared_ptr<YalnDrawable> drawable;
        YalnMaterialHandle primary = YALN_INVALID_MATERIAL;
        std::vector<YalnMaterialHandle> overlays;
    };

    YalnModeMaterial* whiteMaterial();
    YalnModeMaterial* wireMaterial();
    void restoreDrawableStates();
    void setPrimaryAll(YalnMaterialHandle material);
    void addOverlayAll(YalnMaterialHandle material);
    static void collectDrawables(const std::shared_ptr<YalnNode>& node,
                                 std::vector<std::shared_ptr<YalnDrawable>>& out);

private:
    YalnView& m_view;
    YalnRenderMode m_mode = YalnRenderMode::Normal;

    // 特殊材质类：封装各自的 PSO / shader / 材质登记
    std::unique_ptr<YalnWhiteModelMaterial> m_whiteMaterial;
    std::unique_ptr<YalnWireframeMaterial>  m_wireMaterial;

    std::vector<DrawableState> m_originalStates;
};

#endif // YALN_RENDER_MODE_CONTROLLER_H
