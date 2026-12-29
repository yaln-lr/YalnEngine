#ifndef YALN_PICK_H
#define YALN_PICK_H

// ============================================================================
//  YalnPick —— 核心层拾取系统（不依赖 Qt / Vulkan 渲染上下文）
//
//  分层模式（与相机/网格一致）：
//      IYalnPicker      纯虚接口：给定一次拾取查询，返回命中集合
//          ▲
//      YalnPickerBase   配置 + 公共能力基类
//          ▲
//      YalnPointPicker / YalnRegionPicker（Rect / Polygon）
//      YalnPickerRegistry  拾取器注册表（新增拾取器 = 派生 + registerPicker）
//
//  两个正交维度：
//    1. 拾取器形状（Shape）：点 / 矩形 / 多边形 —— 屏幕空间的"选择区域"
//    2. 拾取数据元素（Element）：点（顶点）/ 线（边）/ 面（三角面）/
//       体（绘制实例包围体）/ 节点（场景树节点包围体）—— 可被同时启用，按优先级排序
//
//  坐标约定：屏幕像素，左上角为原点，y 向下；与 QtViewer::rayFromScreen 一致。
//  YalnPickQuery::scene 必须已调用 update()，以便 instances() 与 worldMatrix() 有效。
// ============================================================================

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "global_type.h"
#include "yalncamera.h"
#include "yalndrawable.h"
#include "yalninterfaces.h"
#include "yalnmesh.h"
#include "yalnnode.h"

// ---- 拾取器形状 ----
enum class YalnPickShape : std::uint8_t
{
    Point,       // 单点 / 射线
    Rectangle,   // 矩形框选
    Polygon,     // 任意多边形框选
};

inline const char* pickShapeName(YalnPickShape shape)
{
    switch (shape)
    {
        case YalnPickShape::Point:     return "点拾取";
        case YalnPickShape::Rectangle: return "矩形拾取";
        case YalnPickShape::Polygon:   return "多边形拾取";
    }
    return "未知";
}

// ---- 可拾取的数据元素（位掩码，可组合）----
enum class YalnPickElement : std::uint32_t
{
    None   = 0,
    Vertex = 1u << 0,     // 点：网格顶点
    Edge   = 1u << 1,     // 线：网格边
    Face   = 1u << 2,     // 面：三角面片
    Volume = 1u << 3,     // 体：绘制实例包围体
    Node   = 1u << 4,     // 节点：场景树节点子树包围体（含组节点）
    All    = Vertex | Edge | Face | Volume | Node,
};

inline YalnPickElement operator|(YalnPickElement a, YalnPickElement b)
{
    return static_cast<YalnPickElement>(static_cast<std::uint32_t>(a) |
                                        static_cast<std::uint32_t>(b));
}
inline YalnPickElement operator&(YalnPickElement a, YalnPickElement b)
{
    return static_cast<YalnPickElement>(static_cast<std::uint32_t>(a) &
                                        static_cast<std::uint32_t>(b));
}
inline bool hasPickElement(YalnPickElement mask, YalnPickElement e)
{
    return (static_cast<std::uint32_t>(mask) & static_cast<std::uint32_t>(e)) != 0;
}

inline const char* pickElementName(YalnPickElement e)
{
    switch (e)
    {
        case YalnPickElement::Vertex: return "点";
        case YalnPickElement::Edge:   return "线";
        case YalnPickElement::Face:   return "面";
        case YalnPickElement::Volume: return "体";
        case YalnPickElement::Node:   return "节点";
        default:                      return "无";
    }
}

// ---- 拾取区域（屏幕像素坐标）----
struct YALN_CORE_EXPORT YalnPickRegion
{
    YalnPickShape          shape = YalnPickShape::Point;
    glm::vec2              point{ 0.0f };            // Point：光标位置
    glm::vec4              rect{ 0.0f };             // Rectangle：(x0, y0, x1, y1)
    std::vector<glm::vec2> polygon;                  // Polygon：顶点序列（闭合隐含）
    float                  pointTolerancePx = 8.0f;  // 点/线拾取容差
    bool                   depthTest = true;         // 点/线是否被更近的面遮挡

    static YalnPickRegion makePoint(float x, float y, float tolerancePx = 8.0f)
    {
        YalnPickRegion r;
        r.shape = YalnPickShape::Point;
        r.point = { x, y };
        r.pointTolerancePx = tolerancePx;
        return r;
    }
    static YalnPickRegion makeRect(float x0, float y0, float x1, float y1)
    {
        YalnPickRegion r;
        r.shape = YalnPickShape::Rectangle;
        r.rect = { x0, y0, x1, y1 };
        return r;
    }
    static YalnPickRegion makePolygon(std::vector<glm::vec2> points)
    {
        YalnPickRegion r;
        r.shape = YalnPickShape::Polygon;
        r.polygon = std::move(points);
        return r;
    }
};

// ---- 单次命中：包含几何信息 + 场景图归属，可直接驱动编辑工具 ----
struct YALN_CORE_EXPORT YalnPickHit
{
    YalnPickElement              element = YalnPickElement::None;
    std::shared_ptr<YalnNode>    node;                    // 拥有该绘制项的节点 / 命中的节点
    std::shared_ptr<YalnDrawable> drawable;
    YalnMesh*                    mesh = nullptr;
    glm::mat4                    world{ 1.0f };           // 绘制实例世界矩阵
    std::size_t                  instanceIndex = 0;       // scene()->instances() 下标
    std::uint32_t                primitiveIndex = 0;      // 面/边/点序号
    std::array<std::uint32_t, 3> vertexIndices{ 0, 0, 0 };// 面/边/点对应的顶点下标
    glm::vec3                    position{ 0.0f };        // 世界空间命中点
    glm::vec3                    localPosition{ 0.0f };   // 网格局部空间命中点
    glm::vec3                    normal{ 0.0f, 0.0f, 1.0f };// 世界空间法线
    float                        distance = std::numeric_limits<float>::infinity(); // 距相机距离
    float                        screenDistancePx = std::numeric_limits<float>::infinity();
    float                        volume = 0.0f;   // 体/节点包围体体积（同优先级时优先小体积）

    std::string label() const;   // 人类可读描述（UI 状态栏/选择列表）
};

// ---- 拾取查询 ----
struct YALN_CORE_EXPORT YalnPickQuery
{
    YalnPickRegion   region;
    YalnPickElement  targetMask = YalnPickElement::All;
    YalnCamera*      camera = nullptr;    // 非拥有；用 getMatrix() 与 getPosition()
    glm::ivec2       viewport{ 0, 0 };    // 屏幕宽高（像素）
    IYalnScene*      scene = nullptr;     // 非拥有；需已 update()
    std::size_t      maxHits = 0;         // 0 = 不限

    bool valid() const
    {
        return camera != nullptr && scene != nullptr &&
               viewport.x > 0 && viewport.y > 0 && targetMask != YalnPickElement::None;
    }
};

// ---- 拾取结果 ----
struct YALN_CORE_EXPORT YalnPickResult
{
    std::vector<YalnPickHit> hits;

    bool empty() const { return hits.empty(); }
    std::size_t size() const { return hits.size(); }
    const YalnPickHit* first() const { return hits.empty() ? nullptr : &hits.front(); }
    YalnPickResult filtered(YalnPickElement element) const;
    void sortByPriority();
};

// ============================================================================
//  IYalnPicker —— 拾取器扩展接口
// ============================================================================
class YALN_CORE_EXPORT IYalnPicker
{
public:
    virtual ~IYalnPicker() = default;
    virtual std::string id() const = 0;
    virtual std::string name() const = 0;
    virtual YalnPickShape shape() const = 0;
    virtual YalnPickResult pick(const YalnPickQuery& query) const = 0;
};

// ---- 拾取器配置（配置扩展；默认启用全部元素）----
struct YALN_CORE_EXPORT YalnPickerConfig
{
    float       pointTolerancePx = 8.0f;
    bool        depthTest        = true;
    bool        pickVertices     = true;
    bool        pickEdges        = true;
    bool        pickFaces        = true;
    bool        pickVolumes      = true;
    bool        pickNodes        = true;
    std::size_t maxHits          = 0;

    YalnPickElement enabledTargets() const;
};

class YALN_CORE_EXPORT YalnPickerBase : public IYalnPicker
{
public:
    explicit YalnPickerBase(YalnPickerConfig config = {}) : m_config(std::move(config)) {}
    const YalnPickerConfig& config() const { return m_config; }
    void setConfig(const YalnPickerConfig& config) { m_config = config; }

protected:
    YalnPickElement effectiveMask(const YalnPickQuery& query) const;
    std::size_t     effectiveMaxHits(const YalnPickQuery& query) const;
    YalnPickerConfig m_config;
};

// ---- 点拾取器（屏幕点 → 射线；顶点/边/面/体/节点）----
class YALN_CORE_EXPORT YalnPointPicker : public YalnPickerBase
{
public:
    using YalnPickerBase::YalnPickerBase;
    std::string id() const override { return "point"; }
    std::string name() const override { return "点拾取"; }
    YalnPickShape shape() const override { return YalnPickShape::Point; }
    YalnPickResult pick(const YalnPickQuery& query) const override;
};

// ---- 区域拾取器基类：矩形/多边形共享 2D 几何相交算法 ----
class YALN_CORE_EXPORT YalnRegionPicker : public YalnPickerBase
{
public:
    using YalnPickerBase::YalnPickerBase;
    YalnPickResult pick(const YalnPickQuery& query) const override;

protected:
    // 返回屏幕空间闭合区域顶点序列（至少 3 点）
    virtual std::vector<glm::vec2> regionPolygon(const YalnPickRegion& region) const = 0;
};

class YALN_CORE_EXPORT YalnRectPicker : public YalnRegionPicker
{
public:
    using YalnRegionPicker::YalnRegionPicker;
    std::string id() const override { return "rect"; }
    std::string name() const override { return "矩形拾取"; }
    YalnPickShape shape() const override { return YalnPickShape::Rectangle; }

protected:
    std::vector<glm::vec2> regionPolygon(const YalnPickRegion& region) const override;
};

class YALN_CORE_EXPORT YalnPolygonPicker : public YalnRegionPicker
{
public:
    using YalnRegionPicker::YalnRegionPicker;
    std::string id() const override { return "polygon"; }
    std::string name() const override { return "多边形拾取"; }
    YalnPickShape shape() const override { return YalnPickShape::Polygon; }

protected:
    std::vector<glm::vec2> regionPolygon(const YalnPickRegion& region) const override;
};

// ---- 拾取器注册表：新增拾取器只需派生 IYalnPicker 后 registerPicker ----
class YALN_CORE_EXPORT YalnPickerRegistry
{
public:
    YalnPickerRegistry();   // 默认注册 点 / 矩形 / 多边形
    bool registerPicker(std::unique_ptr<IYalnPicker> picker);
    IYalnPicker* picker(YalnPickShape shape) const;
    IYalnPicker* pickerById(const std::string& id) const;
    const std::vector<std::unique_ptr<IYalnPicker>>& pickers() const { return m_pickers; }
    YalnPickResult pick(const YalnPickQuery& query) const;

private:
    std::vector<std::unique_ptr<IYalnPicker>> m_pickers;
};

#endif // YALN_PICK_H
