#ifndef YALN_EDIT_H
#define YALN_EDIT_H

// ============================================================================
//  YalnEdit —— 核心层模型编辑系统（不依赖 Qt / Vulkan）
//
//  分层模式（与拾取/相机一致）：
//      IYalnTool / IYalnEditCommand   纯虚接口（零状态零实现）
//          ▲
//      YalnToolBase + 默认工具集 / 具体命令
//          ▲
//      YalnToolManager / YalnEditCommandStack
//          ▲
//      YalnEditSystem  对外门面（拾取器注册表 + 工具注册表 + 选择集 + 撤销栈）
//
//  扩展方式：
//    1. 派生 IYalnPicker 并 registerPicker()  → 新增拾取方式（点/矩形/多边形之外）
//    2. 派生 IYalnTool 并 registerTool()      → 新增编辑工具，UI 自动发现
//    3. 派生 IYalnEditCommand 并 commands().execute() → 新增可撤销编辑操作
//
//  数据流：拾取结果 YalnPickResult → YalnSelection（含节点/绘制项/网格归属）
//          → IYalnTool 修改场景树/CPU 网格 → IYalnEditCommand 入栈（支持撤销重做）
//          → YalnEditContext::requestSceneRebuild(bool) 通知上层同步 GPU 资源。
//
//  约定：仅变换节点/显隐切换无需重建 GPU 缓冲（场景每帧 update() 会自动生效）；
//        增删节点、修改顶点坐标需要 gpuRebuild = true（YalnView::rebuildScene()）。
// ============================================================================

#include <glm/glm.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "global_type.h"
#include "yalnmath.h"
#include "yalnpick.h"

class IYalnScene;
class YalnCamera;
class YalnMesh;
class YalnMeshLibrary;
class YalnNode;
class YalnDrawable;

class YalnPickerRegistry;
class YalnSelection;
class YalnEditCommandStack;
class YalnEditSystem;

// ---- 拖拽时的轴向约束 ----
enum class YalnEditAxis : int
{
    None = -1,
    X = 0,
    Y = 1,
    Z = 2,
};

// ---- 一次编辑交互的输入快照 ----
struct YALN_CORE_EXPORT YalnEditInput
{
    YalnPickShape    shape = YalnPickShape::Point;
    glm::vec2        startPx{ 0.0f };
    glm::vec2        currentPx{ 0.0f };
    glm::vec2        deltaPx{ 0.0f };
    glm::vec4        rect{ 0.0f };                 // Rectangle  finalized region
    std::vector<glm::vec2> polygon;                // Polygon    finalized region
    YalnPickResult   regionPicks;                  // 区域完成时预计算的命中集合
    bool             regionComplete = false;
    glm::vec3        rayOrigin{ 0.0f };
    glm::vec3        rayDir{ 0.0f, 0.0f, -1.0f };
    YalnPickElement  targetMask = YalnPickElement::All;
    bool             shift = false;
    bool             ctrl = false;
    bool             alt = false;
    YalnEditAxis     axisConstraint = YalnEditAxis::None;
    float            snapStep = 0.0f;              // >0 时按该步长吸附
};

// ---- 工具执行上下文（上层注入，工具不直接依赖 Qt / Vulkan）----
struct YALN_CORE_EXPORT YalnEditContext
{
    std::shared_ptr<IYalnScene> scene;
    YalnCamera*                 camera = nullptr;
    YalnMeshLibrary*            meshLibrary = nullptr;
    YalnPickerRegistry*         pickers = nullptr;
    YalnEditCommandStack*       commands = nullptr;
    YalnSelection*              selection = nullptr;
    glm::ivec2                  viewport{ 0, 0 };

    // bool = 是否需要重建 GPU 缓冲（顶点/拓扑变化）
    std::function<void(bool)>        requestSceneRebuild;
    std::function<void()>            requestSelectionChanged;
    std::function<void(const std::string&)> reportMessage;

    void notify(bool gpuRebuild = false) const
    {
        if (requestSceneRebuild) requestSceneRebuild(gpuRebuild);
    }
    void notifySelection() const
    {
        if (requestSelectionChanged) requestSelectionChanged();
    }
    void message(const std::string& text) const
    {
        if (reportMessage) reportMessage(text);
    }
};

// ============================================================================
//  YalnSelection —— 当前选择集
// ============================================================================
class YALN_CORE_EXPORT YalnSelection
{
public:
    void set(YalnPickResult result);
    void clear();
    const YalnPickResult& result() const { return m_result; }
    const YalnPickHit* primary() const { return m_result.first(); }
    std::size_t count() const { return m_result.size(); }
    bool empty() const { return m_result.empty(); }

    std::vector<std::shared_ptr<YalnNode>> nodes() const;       // 去重后的所属节点
    std::vector<std::shared_ptr<YalnDrawable>> drawables() const; // 去重后的绘制项
    bool containsNode(const YalnNode* node) const;
    bool containsElement(YalnPickElement element) const;
    std::string describe() const;   // UI 摘要

private:
    YalnPickResult m_result;
};

// ============================================================================
//  IYalnEditCommand —— 可撤销编辑命令
// ============================================================================
class YALN_CORE_EXPORT IYalnEditCommand
{
public:
    virtual ~IYalnEditCommand() = default;
    virtual std::string label() const = 0;
    virtual bool execute(const YalnEditContext& ctx) = 0;
    virtual void undo(const YalnEditContext& ctx) = 0;
};

// 组合命令：一次拖拽涉及多个节点时作为一个整体撤销/重做
class YALN_CORE_EXPORT YalnCompoundCommand : public IYalnEditCommand
{
public:
    void add(std::unique_ptr<IYalnEditCommand> command);
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;
    bool empty() const { return m_commands.empty(); }

private:
    std::vector<std::unique_ptr<IYalnEditCommand>> m_commands;
};

class YALN_CORE_EXPORT YalnEditCommandStack
{
public:
    bool execute(std::unique_ptr<IYalnEditCommand> command, const YalnEditContext& ctx);
    bool undo(const YalnEditContext& ctx);
    bool redo(const YalnEditContext& ctx);
    void clear();

    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    std::string undoLabel() const;
    std::string redoLabel() const;
    std::size_t undoCount() const { return m_undo.size(); }
    std::size_t redoCount() const { return m_redo.size(); }
    void setMaxDepth(std::size_t depth) { m_maxDepth = std::max<std::size_t>(1, depth); }

private:
    std::vector<std::unique_ptr<IYalnEditCommand>> m_undo;
    std::vector<std::unique_ptr<IYalnEditCommand>> m_redo;
    std::size_t m_maxDepth = 100;
};

// ---- 内置命令 ----
class YALN_CORE_EXPORT YalnTransformNodeCommand : public IYalnEditCommand
{
public:
    // 自动以节点当前变换为 before（用于外部已施加的即时命令）
    explicit YalnTransformNodeCommand(std::shared_ptr<YalnNode> node);
    // 显式指定拖拽前的变换，after 取节点当前值（用于交互式拖拽工具）
    YalnTransformNodeCommand(std::shared_ptr<YalnNode> node,
                             const Eigen::Vector3f& beforePosition,
                             const Eigen::Quaternionf& beforeOrientation,
                             const Eigen::Vector3f& beforeScale);
    void captureAfter();
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;

private:
    void apply(const YalnEditContext& ctx, const Eigen::Vector3f& pos,
               const Eigen::Quaternionf& rot, const Eigen::Vector3f& scale) const;

    std::shared_ptr<YalnNode> m_node;
    Eigen::Vector3f m_beforePos{ Eigen::Vector3f::Zero() };
    Eigen::Quaternionf m_beforeRot{ Eigen::Quaternionf::Identity() };
    Eigen::Vector3f m_beforeScale{ Eigen::Vector3f::Ones() };
    Eigen::Vector3f m_afterPos{ Eigen::Vector3f::Zero() };
    Eigen::Quaternionf m_afterRot{ Eigen::Quaternionf::Identity() };
    Eigen::Vector3f m_afterScale{ Eigen::Vector3f::Ones() };
};

class YALN_CORE_EXPORT YalnCreateNodeCommand : public IYalnEditCommand
{
public:
    YalnCreateNodeCommand(std::shared_ptr<YalnNode> parent,
                          std::shared_ptr<YalnNode> child);
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;

private:
    std::shared_ptr<YalnNode> m_parent;
    std::shared_ptr<YalnNode> m_child;
};

class YALN_CORE_EXPORT YalnDeleteNodeCommand : public IYalnEditCommand
{
public:
    YalnDeleteNodeCommand(std::shared_ptr<YalnNode> parent,
                          std::shared_ptr<YalnNode> child);
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;

private:
    std::shared_ptr<YalnNode> m_parent;
    std::shared_ptr<YalnNode> m_child;
};

class YALN_CORE_EXPORT YalnVisibilityCommand : public IYalnEditCommand
{
public:
    YalnVisibilityCommand(std::shared_ptr<YalnDrawable> drawable,
                          bool before, bool after);
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;

private:
    void apply(const YalnEditContext& ctx, bool visible) const;
    std::shared_ptr<YalnDrawable> m_drawable;
    bool m_before;
    bool m_after;
};

class YALN_CORE_EXPORT YalnVertexMoveCommand : public IYalnEditCommand
{
public:
    YalnVertexMoveCommand(std::shared_ptr<YalnNode> owner,
                          YalnMesh* mesh, std::uint32_t vertexIndex,
                          const glm::vec3& before, const glm::vec3& after);
    std::string label() const override;
    bool execute(const YalnEditContext& ctx) override;
    void undo(const YalnEditContext& ctx) override;

private:
    void apply(const YalnEditContext& ctx, const glm::vec3& pos) const;
    std::shared_ptr<YalnNode> m_owner;   // 保持网格所在节点存活
    YalnMesh* m_mesh = nullptr;
    std::uint32_t m_vertexIndex = 0;
    glm::vec3 m_before{ 0.0f };
    glm::vec3 m_after{ 0.0f };
};

// ============================================================================
//  IYalnTool —— 编辑工具扩展接口
//  生命周期：begin（按下）→ drag（移动，可多次）→ end（释放）/ cancel（打断）
//  单点点击与区域选择均走 begin → end；区域命中的结果放在 input.regionPicks。
// ============================================================================
class YALN_CORE_EXPORT IYalnTool
{
public:
    virtual ~IYalnTool() = default;
    virtual std::string id() const = 0;
    virtual std::string name() const = 0;
    virtual std::string hint() const = 0;
    virtual YalnPickElement requiredTargets() const = 0;
    virtual bool allowsRegionDrag() const { return false; }
    virtual void begin(const YalnEditContext& ctx,
                       const YalnPickResult& initial,
                       const YalnEditInput& input) = 0;
    virtual void drag(const YalnEditContext& ctx, const YalnEditInput& input) = 0;
    virtual void end(const YalnEditContext& ctx, const YalnEditInput& input) = 0;
    virtual void cancel(const YalnEditContext& ctx) = 0;
    virtual bool isDragging() const = 0;
};

// 工具默认基类：只需覆写关心的阶段
class YALN_CORE_EXPORT YalnToolBase : public IYalnTool
{
public:
    bool isDragging() const override { return m_dragging; }
    void drag(const YalnEditContext& /*ctx*/, const YalnEditInput& /*input*/) override {}
    void cancel(const YalnEditContext& ctx) override;

protected:
    // 从命中的节点集合中提取可编辑节点（排除根节点）
    static std::vector<std::shared_ptr<YalnNode>>
        editableNodes(const YalnPickResult& picks, const YalnEditContext& ctx);
    // 屏幕像素位移 → 世界空间位移（沿相机右/上平面）
    glm::vec3 screenDeltaToWorld(const YalnEditContext& ctx,
                                 const glm::vec2& deltaPx,
                                 float depth) const;
    static glm::vec3 applyConstraints(const glm::vec3& delta,
                                      YalnEditAxis axis, float snapStep);

    bool m_dragging = false;
    YalnEditInput m_startInput;
    YalnPickResult m_initialPicks;
};

// ---- 内置工具集 ----
class YALN_CORE_EXPORT YalnSelectTool : public YalnToolBase
{
public:
    std::string id() const override { return "select"; }
    std::string name() const override { return "选择"; }
    std::string hint() const override { return "单击选中；拖拽框选；Ctrl 加选"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    bool allowsRegionDrag() const override { return true; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;

private:
    YalnPickResult m_selectionBefore;
};

class YALN_CORE_EXPORT YalnMoveTool : public YalnToolBase
{
public:
    std::string id() const override { return "move"; }
    std::string name() const override { return "移动"; }
    std::string hint() const override { return "拖拽移动所选节点；X/Y/Z 约束轴向"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;

private:
    struct NodeStart
    {
        std::shared_ptr<YalnNode> node;
        Eigen::Vector3f position;
    };
    std::vector<NodeStart> m_starts;
    float m_depth = 10.0f;
    glm::vec3 m_lastDelta{ 0.0f };
};

class YALN_CORE_EXPORT YalnRotateTool : public YalnToolBase
{
public:
    std::string id() const override { return "rotate"; }
    std::string name() const override { return "旋转"; }
    std::string hint() const override { return "水平拖拽绕世界 Z 旋转；竖直拖拽绕相机右轴旋转"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;

private:
    struct NodeStart
    {
        std::shared_ptr<YalnNode> node;
        Eigen::Quaternionf orientation;
    };
    std::vector<NodeStart> m_starts;
    glm::vec3 m_rightAxis{ 0.0f, 1.0f, 0.0f };
    glm::vec3 m_lastDelta{ 0.0f };
};

class YALN_CORE_EXPORT YalnScaleTool : public YalnToolBase
{
public:
    std::string id() const override { return "scale"; }
    std::string name() const override { return "缩放"; }
    std::string hint() const override { return "向右拖拽放大、向左缩小；X/Y/Z 约束轴向"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;

private:
    struct NodeStart
    {
        std::shared_ptr<YalnNode> node;
        Eigen::Vector3f scale;
    };
    std::vector<NodeStart> m_starts;
    Eigen::Vector3f m_lastFactor{ Eigen::Vector3f::Ones() };
};

class YALN_CORE_EXPORT YalnVertexTool : public YalnToolBase
{
public:
    std::string id() const override { return "vertex"; }
    std::string name() const override { return "顶点编辑"; }
    std::string hint() const override { return "点选顶点并拖拽修改局部网格；X/Y/Z 约束轴向"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::Vertex; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void cancel(const YalnEditContext& ctx) override;

private:
    std::shared_ptr<YalnNode> m_owner;
    YalnMesh* m_mesh = nullptr;
    std::uint32_t m_vertexIndex = 0;
    glm::vec3 m_before{ 0.0f };
    glm::vec3 m_current{ 0.0f };
    glm::mat4 m_world{ 1.0f };
    float m_depth = 10.0f;
    glm::vec3 m_lastDelta{ 0.0f };
};

class YALN_CORE_EXPORT YalnCreateTool : public YalnToolBase
{
public:
    enum class Primitive { Cube, Sphere, Pyramid };
    explicit YalnCreateTool(Primitive primitive = Primitive::Cube, float defaultSize = 1.0f);

    std::string id() const override;
    std::string name() const override;
    std::string hint() const override { return "点击模型表面或地面放置几何体；拖拽调整尺寸"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::Face | YalnPickElement::Volume; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void drag(const YalnEditContext& ctx, const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;

private:
    Primitive m_primitive;
    float m_defaultSize;
    glm::vec3 m_placePosition{ 0.0f };
    float m_size = 1.0f;
};

class YALN_CORE_EXPORT YalnDeleteTool : public YalnToolBase
{
public:
    std::string id() const override { return "delete"; }
    std::string name() const override { return "删除"; }
    std::string hint() const override { return "点击或框选删除所属节点；支持 Ctrl+Z 撤销"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    bool allowsRegionDrag() const override { return true; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;
};

class YALN_CORE_EXPORT YalnVisibilityTool : public YalnToolBase
{
public:
    std::string id() const override { return "visibility"; }
    std::string name() const override { return "显隐"; }
    std::string hint() const override { return "点击或框选切换绘制项显示/隐藏"; }
    YalnPickElement requiredTargets() const override { return YalnPickElement::All; }
    bool allowsRegionDrag() const override { return true; }
    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input) override;
    void end(const YalnEditContext& ctx, const YalnEditInput& input) override;
};

// ============================================================================
//  YalnToolManager —— 工具注册表 + 当前活动工具 + 交互状态机
// ============================================================================
class YALN_CORE_EXPORT YalnToolManager
{
public:
    YalnToolManager();   // 默认注册全部内置工具
    bool registerTool(std::unique_ptr<IYalnTool> tool);
    const std::vector<std::unique_ptr<IYalnTool>>& tools() const { return m_tools; }
    IYalnTool* tool(const std::string& id) const;
    IYalnTool* toolByIndex(std::size_t index) const;
    IYalnTool* activeTool() const;
    bool setActiveTool(const std::string& id, const YalnEditContext& ctx);

    void begin(const YalnEditContext& ctx, const YalnPickResult& initial,
               const YalnEditInput& input);
    void drag(const YalnEditContext& ctx, const YalnEditInput& input);
    void end(const YalnEditContext& ctx, const YalnEditInput& input);
    void cancel(const YalnEditContext& ctx);
    bool isEditing() const;

private:
    std::vector<std::unique_ptr<IYalnTool>> m_tools;
    std::string m_activeId = "select";
};

// ============================================================================
//  YalnEditSystem —— 编辑系统门面
// ============================================================================
class YALN_CORE_EXPORT YalnEditSystem
{
public:
    YalnEditSystem();

    // 绑定当前场景/相机/网格库与视口；上层回调用于同步 GPU 资源与 UI
    void bind(std::shared_ptr<IYalnScene> scene,
              YalnCamera* camera,
              YalnMeshLibrary* meshLibrary,
              glm::ivec2 viewport);
    void setCallbacks(std::function<void(bool gpuRebuild)> onSceneRebuild,
                      std::function<void()> onSelectionChanged,
                      std::function<void(const std::string&)> onMessage);
    YalnEditContext makeContext() const;

    YalnPickerRegistry&   pickers()   { return m_pickers; }
    YalnToolManager&      tools()     { return m_tools; }
    YalnEditCommandStack& commands()  { return m_commands; }
    YalnSelection&        selection() { return m_selection; }
    const YalnSelection&  selection() const { return m_selection; }

    bool setActiveTool(const std::string& id);
    IYalnTool* activeTool() const;
    void setPickerShape(YalnPickShape shape) { m_pickerShape = shape; }
    YalnPickShape pickerShape() const { return m_pickerShape; }
    void setTargetMask(YalnPickElement mask) { m_targetMask = mask; }
    YalnPickElement targetMask() const { return m_targetMask; }
    void setSnapStep(float step) { m_snapStep = std::max(0.0f, step); }
    float snapStep() const { return m_snapStep; }
    void setAxisConstraint(YalnEditAxis axis) { m_axisConstraint = axis; }
    YalnEditAxis axisConstraint() const { return m_axisConstraint; }

    // 按当前拾取器形状与目标掩码执行拾取
    YalnPickResult pick(const YalnPickQuery& query) const;

    void beginEdit(const YalnPickResult& initial, const YalnEditInput& input);
    void dragEdit(const YalnEditInput& input);
    void endEdit(const YalnEditInput& input);
    void cancelEdit();
    bool isEditing() const;

    bool undo();
    bool redo();
    void clearHistory();   // 加载/切换场景时清空撤销栈与选择集

private:
    void notifySelection();

    YalnPickerRegistry   m_pickers;
    YalnToolManager      m_tools;
    YalnEditCommandStack m_commands;
    YalnSelection        m_selection;

    std::shared_ptr<IYalnScene> m_scene;
    YalnCamera*          m_camera = nullptr;
    YalnMeshLibrary*     m_meshLibrary = nullptr;
    glm::ivec2           m_viewport{ 0, 0 };

    YalnPickShape        m_pickerShape = YalnPickShape::Point;
    YalnPickElement      m_targetMask  = YalnPickElement::All;
    float                m_snapStep    = 0.0f;
    YalnEditAxis         m_axisConstraint = YalnEditAxis::None;

    std::function<void(bool)> m_onSceneRebuild;
    std::function<void()> m_onSelectionChanged;
    std::function<void(const std::string&)> m_onMessage;
};

#endif // YALN_EDIT_H
