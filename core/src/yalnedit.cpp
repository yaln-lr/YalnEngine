#include "../include/yalnedit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include "../include/yalncamera.h"
#include "../include/yalndrawable.h"
#include "../include/yalnmesh.h"
#include "../include/yalnmeshlibrary.h"
#include "../include/yalnnode.h"
#include "../include/yalnscene.h"

namespace {
constexpr float kEps = 1e-6f;

struct CameraBasis
{
    glm::vec3 forward{ 1.0f, 0.0f, 0.0f };
    glm::vec3 right{ 0.0f, -1.0f, 0.0f };
    glm::vec3 up{ 0.0f, 0.0f, 1.0f };
};

CameraBasis cameraBasis(const YalnCamera* camera)
{
    CameraBasis b;
    if (!camera) return b;
    const glm::vec3 dir = camera->getTarget() - camera->getPosition();
    if (glm::length(dir) > kEps) b.forward = glm::normalize(dir);
    b.right = glm::cross(b.forward, glm::vec3(0.0f, 0.0f, 1.0f));
    if (glm::length(b.right) < 1e-4f) b.right = glm::vec3(0.0f, 1.0f, 0.0f);
    b.right = glm::normalize(b.right);
    b.up = glm::normalize(glm::cross(b.right, b.forward));
    return b;
}

// 屏幕上 1 像素在当前深度对应的世界长度：
// 直接由投影矩阵第 1 列推导，避免逆矩阵深度范围约定（[-1,1]/[0,1]）带来的误差。
//   透视：proj[1][1] = ±1/tan(fov/2) → 可视高 = 2*depth/|proj[1][1]|
//   正交：proj[1][1] = ∓2/(top-bottom) → 可视高 = 2/|proj[1][1]|
float worldPerPixel(const YalnEditContext& ctx, float depth)
{
    if (!ctx.camera || ctx.viewport.y <= 0) return 0.01f;
    const glm::mat4 proj = ctx.camera->getProjectionMatrix();
    const float a = std::abs(proj[1][1]);
    if (a < kEps) return 0.01f;
    const bool ortho = std::abs(proj[3][3]) > 0.5f;
    const float worldHeight = ortho ? (2.0f / a) : (2.0f * std::max(0.01f, depth) / a);
    return worldHeight / static_cast<float>(ctx.viewport.y);
}

bool isProtectedNode(const std::shared_ptr<YalnNode>& node, IYalnScene* scene)
{
    if (!node || !scene) return false;
    return node == scene->root() || node == scene->modelRoot();
}

glm::vec3 nodeWorldPosition(const std::shared_ptr<YalnNode>& node)
{
    return node ? glm::vec3(node->worldMatrix()[3]) : glm::vec3(0.0f);
}

bool isChanged(const Eigen::Vector3f& a, const Eigen::Vector3f& b)
{
    return (a - b).norm() > 1e-5f;
}

// 命中点按节点去重；一个节点可能在多次命中（多面/多顶点）中重复出现
std::vector<std::shared_ptr<YalnNode>> uniqueNodes(const YalnPickResult& picks,
                                                   const YalnEditContext& ctx)
{
    std::vector<std::shared_ptr<YalnNode>> out;
    std::set<const YalnNode*> seen;
    for (const auto& hit : picks.hits)
    {
        if (!hit.node || isProtectedNode(hit.node, ctx.scene.get())) continue;
        if (seen.insert(hit.node.get()).second) out.push_back(hit.node);
    }
    return out;
}
}  // namespace

// ============================================================================
//  YalnSelection
// ============================================================================

void YalnSelection::set(YalnPickResult result)
{
    m_result = std::move(result);
    m_result.sortByPriority();
}

void YalnSelection::clear()
{
    m_result = YalnPickResult{};
}

std::vector<std::shared_ptr<YalnNode>> YalnSelection::nodes() const
{
    std::vector<std::shared_ptr<YalnNode>> out;
    std::set<const YalnNode*> seen;
    for (const auto& hit : m_result.hits)
    {
        if (hit.node && seen.insert(hit.node.get()).second) out.push_back(hit.node);
    }
    return out;
}

std::vector<std::shared_ptr<YalnDrawable>> YalnSelection::drawables() const
{
    std::vector<std::shared_ptr<YalnDrawable>> out;
    std::set<const YalnDrawable*> seen;
    for (const auto& hit : m_result.hits)
    {
        if (hit.drawable && seen.insert(hit.drawable.get()).second) out.push_back(hit.drawable);
    }
    return out;
}

bool YalnSelection::containsNode(const YalnNode* node) const
{
    if (!node) return false;
    for (const auto& hit : m_result.hits)
    {
        if (hit.node.get() == node) return true;
    }
    return false;
}

bool YalnSelection::containsElement(YalnPickElement element) const
{
    for (const auto& hit : m_result.hits)
    {
        if (hit.element == element) return true;
    }
    return false;
}

std::string YalnSelection::describe() const
{
    if (empty()) return "未选择";
    if (m_result.size() == 1) return m_result.hits.front().label();
    const auto nodes = this->nodes();
    return "已选 " + std::to_string(m_result.size()) + " 项 / " +
           std::to_string(nodes.size()) + " 个节点";
}

// ============================================================================
//  命令与撤销栈
// ============================================================================

void YalnCompoundCommand::add(std::unique_ptr<IYalnEditCommand> command)
{
    if (command) m_commands.push_back(std::move(command));
}

std::string YalnCompoundCommand::label() const
{
    return m_commands.empty() ? "空操作" : m_commands.front()->label();
}

bool YalnCompoundCommand::execute(const YalnEditContext& ctx)
{
    for (const auto& cmd : m_commands)
    {
        if (!cmd->execute(ctx)) return false;
    }
    return !m_commands.empty();
}

void YalnCompoundCommand::undo(const YalnEditContext& ctx)
{
    for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it)
    {
        (*it)->undo(ctx);
    }
}

bool YalnEditCommandStack::execute(std::unique_ptr<IYalnEditCommand> command,
                                   const YalnEditContext& ctx)
{
    if (!command || !command->execute(ctx)) return false;
    m_undo.push_back(std::move(command));
    if (m_undo.size() > m_maxDepth)
        m_undo.erase(m_undo.begin(), m_undo.begin() + static_cast<std::ptrdiff_t>(m_undo.size() - m_maxDepth));
    m_redo.clear();
    ctx.notifySelection();
    return true;
}

bool YalnEditCommandStack::undo(const YalnEditContext& ctx)
{
    if (m_undo.empty()) return false;
    auto cmd = std::move(m_undo.back());
    m_undo.pop_back();
    cmd->undo(ctx);
    m_redo.push_back(std::move(cmd));
    ctx.notifySelection();
    return true;
}

bool YalnEditCommandStack::redo(const YalnEditContext& ctx)
{
    if (m_redo.empty()) return false;
    auto cmd = std::move(m_redo.back());
    m_redo.pop_back();
    if (!cmd->execute(ctx)) return false;
    m_undo.push_back(std::move(cmd));
    ctx.notifySelection();
    return true;
}

void YalnEditCommandStack::clear()
{
    m_undo.clear();
    m_redo.clear();
}

std::string YalnEditCommandStack::undoLabel() const
{
    return m_undo.empty() ? std::string() : m_undo.back()->label();
}

std::string YalnEditCommandStack::redoLabel() const
{
    return m_redo.empty() ? std::string() : m_redo.back()->label();
}

// ---- YalnTransformNodeCommand ----

YalnTransformNodeCommand::YalnTransformNodeCommand(std::shared_ptr<YalnNode> node)
    : m_node(std::move(node))
{
    if (m_node)
    {
        m_beforePos = m_node->position();
        m_beforeRot = m_node->orientation();
        m_beforeScale = m_node->scale();
        m_afterPos = m_beforePos;
        m_afterRot = m_beforeRot;
        m_afterScale = m_beforeScale;
    }
}

YalnTransformNodeCommand::YalnTransformNodeCommand(
    std::shared_ptr<YalnNode> node,
    const Eigen::Vector3f& beforePosition,
    const Eigen::Quaternionf& beforeOrientation,
    const Eigen::Vector3f& beforeScale)
    : m_node(std::move(node))
    , m_beforePos(beforePosition)
    , m_beforeRot(beforeOrientation)
    , m_beforeScale(beforeScale)
{
    captureAfter();
}

void YalnTransformNodeCommand::captureAfter()
{
    if (m_node)
    {
        m_afterPos = m_node->position();
        m_afterRot = m_node->orientation();
        m_afterScale = m_node->scale();
    }
}

std::string YalnTransformNodeCommand::label() const
{
    return "变换节点 " + (m_node ? m_node->name() : "?");
}

void YalnTransformNodeCommand::apply(const YalnEditContext& ctx,
                                     const Eigen::Vector3f& pos,
                                     const Eigen::Quaternionf& rot,
                                     const Eigen::Vector3f& scale) const
{
    if (!m_node) return;
    m_node->setPosition(pos);
    m_node->setOrientation(rot);
    m_node->setScale(scale);
    ctx.notify(false);   // 变换每帧自动生效，无需重建 GPU 缓冲
}

bool YalnTransformNodeCommand::execute(const YalnEditContext& ctx)
{
    apply(ctx, m_afterPos, m_afterRot, m_afterScale);
    return m_node != nullptr;
}

void YalnTransformNodeCommand::undo(const YalnEditContext& ctx)
{
    apply(ctx, m_beforePos, m_beforeRot, m_beforeScale);
}

// ---- YalnCreateNodeCommand ----

YalnCreateNodeCommand::YalnCreateNodeCommand(std::shared_ptr<YalnNode> parent,
                                             std::shared_ptr<YalnNode> child)
    : m_parent(std::move(parent)), m_child(std::move(child)) {}

std::string YalnCreateNodeCommand::label() const
{
    return "创建 " + (m_child ? m_child->name() : "节点");
}

bool YalnCreateNodeCommand::execute(const YalnEditContext& ctx)
{
    if (!m_parent || !m_child) return false;
    if (!m_parent->addChild(m_child)) return false;
    ctx.notify(true);
    return true;
}

void YalnCreateNodeCommand::undo(const YalnEditContext& ctx)
{
    if (!m_parent || !m_child) return;
    m_parent->removeChild(m_child->name());
    ctx.notify(true);
}

// ---- YalnDeleteNodeCommand ----

YalnDeleteNodeCommand::YalnDeleteNodeCommand(std::shared_ptr<YalnNode> parent,
                                             std::shared_ptr<YalnNode> child)
    : m_parent(std::move(parent)), m_child(std::move(child)) {}

std::string YalnDeleteNodeCommand::label() const
{
    return "删除 " + (m_child ? m_child->name() : "节点");
}

bool YalnDeleteNodeCommand::execute(const YalnEditContext& ctx)
{
    if (!m_parent || !m_child) return false;
    if (!m_parent->removeChild(m_child->name())) return false;
    ctx.notify(true);
    return true;
}

void YalnDeleteNodeCommand::undo(const YalnEditContext& ctx)
{
    if (!m_parent || !m_child) return;
    m_parent->addChild(m_child);
    ctx.notify(true);
}

// ---- YalnVisibilityCommand ----

YalnVisibilityCommand::YalnVisibilityCommand(std::shared_ptr<YalnDrawable> drawable,
                                             bool before, bool after)
    : m_drawable(std::move(drawable)), m_before(before), m_after(after) {}

std::string YalnVisibilityCommand::label() const { return "切换显隐"; }

void YalnVisibilityCommand::apply(const YalnEditContext& ctx, bool visible) const
{
    if (m_drawable) m_drawable->setVisible(visible);
    ctx.notify(false);
}

bool YalnVisibilityCommand::execute(const YalnEditContext& ctx)
{
    apply(ctx, m_after);
    return m_drawable != nullptr;
}

void YalnVisibilityCommand::undo(const YalnEditContext& ctx)
{
    apply(ctx, m_before);
}

// ---- YalnVertexMoveCommand ----

YalnVertexMoveCommand::YalnVertexMoveCommand(std::shared_ptr<YalnNode> owner,
                                             YalnMesh* mesh, std::uint32_t vertexIndex,
                                             const glm::vec3& before, const glm::vec3& after)
    : m_owner(std::move(owner)), m_mesh(mesh), m_vertexIndex(vertexIndex),
      m_before(before), m_after(after) {}

std::string YalnVertexMoveCommand::label() const
{
    return "移动顶点 v" + std::to_string(m_vertexIndex);
}

void YalnVertexMoveCommand::apply(const YalnEditContext& ctx, const glm::vec3& pos) const
{
    if (m_mesh) m_mesh->setVertexPosition(m_vertexIndex, pos);
    ctx.notify(true);
}

bool YalnVertexMoveCommand::execute(const YalnEditContext& ctx)
{
    apply(ctx, m_after);
    return m_mesh != nullptr;
}

void YalnVertexMoveCommand::undo(const YalnEditContext& ctx)
{
    apply(ctx, m_before);
}

// ============================================================================
//  YalnToolBase
// ============================================================================

void YalnToolBase::cancel(const YalnEditContext& /*ctx*/)
{
    m_dragging = false;
}

std::vector<std::shared_ptr<YalnNode>>
YalnToolBase::editableNodes(const YalnPickResult& picks, const YalnEditContext& ctx)
{
    return uniqueNodes(picks, ctx);
}

glm::vec3 YalnToolBase::screenDeltaToWorld(const YalnEditContext& ctx,
                                           const glm::vec2& deltaPx, float depth) const
{
    const CameraBasis basis = cameraBasis(ctx.camera);
    const float unit = worldPerPixel(ctx, depth);
    return (basis.right * deltaPx.x - basis.up * deltaPx.y) * unit;
}

glm::vec3 YalnToolBase::applyConstraints(const glm::vec3& delta,
                                         YalnEditAxis axis, float snapStep)
{
    glm::vec3 out = delta;
    if (axis == YalnEditAxis::X)      out = glm::vec3(out.x, 0.0f, 0.0f);
    else if (axis == YalnEditAxis::Y) out = glm::vec3(0.0f, out.y, 0.0f);
    else if (axis == YalnEditAxis::Z) out = glm::vec3(0.0f, 0.0f, out.z);

    if (snapStep > kEps)
    {
        out.x = std::round(out.x / snapStep) * snapStep;
        out.y = std::round(out.y / snapStep) * snapStep;
        out.z = std::round(out.z / snapStep) * snapStep;
    }
    return out;
}

// ============================================================================
//  YalnSelectTool
// ============================================================================

void YalnSelectTool::begin(const YalnEditContext& ctx,
                           const YalnPickResult& initial, const YalnEditInput& input)
{
    m_selectionBefore = ctx.selection ? ctx.selection->result() : YalnPickResult{};
    m_startInput = input;
    m_initialPicks = initial;

    if (input.shape == YalnPickShape::Rectangle)
    {
        // 框选在拖拽/释放时做区域拾取，按下时保留原选择
        m_dragging = true;
    }
    else if (input.shape == YalnPickShape::Polygon)
    {
        // 多边形选择由释放时提交 regionPicks
        m_dragging = false;
    }
    else
    {
        YalnPickResult next;
        if (input.ctrl)
        {
            next = m_selectionBefore;
            next.hits.insert(next.hits.end(), initial.hits.begin(), initial.hits.end());
        }
        else
        {
            next = initial;
        }
        if (ctx.selection)
        {
            ctx.selection->set(std::move(next));
            ctx.notifySelection();
        }
        m_dragging = !initial.empty();
    }
}

void YalnSelectTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (!m_dragging || input.shape != YalnPickShape::Rectangle || !ctx.pickers) return;
    if (glm::distance(input.startPx, input.currentPx) < 4.0f) return;

    YalnPickQuery q;
    q.region = YalnPickRegion::makeRect(input.startPx.x, input.startPx.y,
                                        input.currentPx.x, input.currentPx.y);
    q.targetMask = input.targetMask & requiredTargets();
    q.camera = ctx.camera;
    q.viewport = ctx.viewport;
    q.scene = ctx.scene.get();
    const YalnPickResult region = ctx.pickers->pick(q);
    if (ctx.selection)
    {
        ctx.selection->set(input.ctrl ? [&] {
            YalnPickResult merged = m_selectionBefore;
            merged.hits.insert(merged.hits.end(), region.hits.begin(), region.hits.end());
            return merged;
        }() : region);
        ctx.notifySelection();
    }
}

void YalnSelectTool::end(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (ctx.selection && input.regionComplete && !input.regionPicks.empty())
    {
        if (input.ctrl)
        {
            YalnPickResult merged = m_selectionBefore;
            merged.hits.insert(merged.hits.end(),
                               input.regionPicks.hits.begin(), input.regionPicks.hits.end());
            ctx.selection->set(std::move(merged));
        }
        else
        {
            ctx.selection->set(input.regionPicks);
        }
        ctx.notifySelection();
    }
    m_dragging = false;
}

// ============================================================================
//  YalnMoveTool
// ============================================================================

void YalnMoveTool::begin(const YalnEditContext& ctx,
                         const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_starts.clear();
    m_lastDelta = glm::vec3(0.0f);

    YalnPickResult picks = initial.empty() && ctx.selection && !ctx.selection->empty()
        ? ctx.selection->result() : initial;
    if (ctx.selection && !initial.empty())
    {
        ctx.selection->set(initial);
        ctx.notifySelection();
    }

    const auto nodes = editableNodes(picks, ctx);
    if (nodes.empty()) { m_dragging = false; return; }

    float depthSum = 0.0f;
    for (const auto& node : nodes)
    {
        NodeStart s{ node, node->position() };
        m_starts.push_back(s);
        depthSum += glm::length(nodeWorldPosition(node) - ctx.camera->getPosition());
    }
    m_depth = std::max(0.1f, depthSum / static_cast<float>(nodes.size()));
    m_dragging = true;
}

void YalnMoveTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (!m_dragging || !ctx.camera) return;
    const glm::vec3 delta = applyConstraints(
        screenDeltaToWorld(ctx, input.deltaPx, m_depth),
        input.axisConstraint, input.snapStep);
    for (const auto& s : m_starts)
    {
        if (s.node) s.node->setPosition(toEigen(toGlm(s.position) + delta));
    }
    m_lastDelta = delta;
    ctx.notify(false);
}

void YalnMoveTool::end(const YalnEditContext& ctx, const YalnEditInput& /*input*/)
{
    if (m_dragging && ctx.commands && glm::length(m_lastDelta) > kEps)
    {
        auto compound = std::make_unique<YalnCompoundCommand>();
        for (const auto& s : m_starts)
        {
            if (!s.node) continue;
            if (!isChanged(s.position, s.node->position())) continue;
            compound->add(std::make_unique<YalnTransformNodeCommand>(
                s.node, s.position, s.node->orientation(), s.node->scale()));
        }
        if (!compound->empty()) ctx.commands->execute(std::move(compound), ctx);
    }
    m_dragging = false;
    m_starts.clear();
}

// ============================================================================
//  YalnRotateTool
// ============================================================================

void YalnRotateTool::begin(const YalnEditContext& ctx,
                           const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_starts.clear();
    m_lastDelta = glm::vec3(0.0f);
    m_rightAxis = cameraBasis(ctx.camera).right;

    YalnPickResult picks = initial.empty() && ctx.selection && !ctx.selection->empty()
        ? ctx.selection->result() : initial;
    if (ctx.selection && !initial.empty())
    {
        ctx.selection->set(initial);
        ctx.notifySelection();
    }
    const auto nodes = editableNodes(picks, ctx);
    for (const auto& node : nodes)
    {
        m_starts.push_back({ node, node->orientation() });
    }
    m_dragging = !m_starts.empty();
}

void YalnRotateTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (!m_dragging) return;
    float yaw = input.deltaPx.x * 0.01f;
    float pitch = -input.deltaPx.y * 0.01f;
    if (input.snapStep > kEps)
    {
        const float stepRad = glm::radians(input.snapStep);
        yaw = std::round(yaw / stepRad) * stepRad;
        pitch = std::round(pitch / stepRad) * stepRad;
    }
    const Eigen::Quaternionf qWorld =
        axisAngleToQuat(Eigen::Vector3f::UnitZ(), yaw);
    const Eigen::Quaternionf qLocal =
        axisAngleToQuat(toEigen(m_rightAxis), pitch);
    for (const auto& s : m_starts)
    {
        if (s.node)
            s.node->setOrientation((qWorld * s.orientation * qLocal).normalized());
    }
    m_lastDelta = glm::vec3(input.deltaPx, 0.0f);
    ctx.notify(false);
}

void YalnRotateTool::end(const YalnEditContext& ctx, const YalnEditInput& /*input*/)
{
    if (m_dragging && ctx.commands &&
        (std::abs(m_lastDelta.x) > 0.5f || std::abs(m_lastDelta.y) > 0.5f))
    {
        auto compound = std::make_unique<YalnCompoundCommand>();
        for (const auto& s : m_starts)
        {
            if (!s.node) continue;
            compound->add(std::make_unique<YalnTransformNodeCommand>(
                s.node, s.node->position(), s.orientation, s.node->scale()));
        }
        if (!compound->empty()) ctx.commands->execute(std::move(compound), ctx);
    }
    m_dragging = false;
    m_starts.clear();
}

// ============================================================================
//  YalnScaleTool
// ============================================================================

void YalnScaleTool::begin(const YalnEditContext& ctx,
                          const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_starts.clear();
    m_lastFactor = Eigen::Vector3f::Ones();

    YalnPickResult picks = initial.empty() && ctx.selection && !ctx.selection->empty()
        ? ctx.selection->result() : initial;
    if (ctx.selection && !initial.empty())
    {
        ctx.selection->set(initial);
        ctx.notifySelection();
    }
    for (const auto& node : editableNodes(picks, ctx))
    {
        m_starts.push_back({ node, node->scale() });
    }
    m_dragging = !m_starts.empty();
}

void YalnScaleTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (!m_dragging) return;
    float f = std::clamp(std::exp(input.deltaPx.x * 0.006f), 0.05f, 50.0f);
    if (input.snapStep > kEps)
    {
        const float s = std::max(input.snapStep, 0.01f);
        f = std::max(0.05f, std::round(f / s) * s);
    }
    glm::vec3 factor(1.0f);
    if (input.axisConstraint == YalnEditAxis::None) factor = glm::vec3(f);
    else if (input.axisConstraint == YalnEditAxis::X) factor.x = f;
    else if (input.axisConstraint == YalnEditAxis::Y) factor.y = f;
    else factor.z = f;
    m_lastFactor = toEigen(factor);

    for (const auto& s : m_starts)
    {
        if (s.node) s.node->setScale(s.scale.cwiseProduct(m_lastFactor));
    }
    ctx.notify(false);
}

void YalnScaleTool::end(const YalnEditContext& ctx, const YalnEditInput& /*input*/)
{
    if (m_dragging && ctx.commands &&
        (m_lastFactor - Eigen::Vector3f::Ones()).norm() > 1e-4f)
    {
        auto compound = std::make_unique<YalnCompoundCommand>();
        for (const auto& s : m_starts)
        {
            if (!s.node) continue;
            compound->add(std::make_unique<YalnTransformNodeCommand>(
                s.node, s.node->position(), s.node->orientation(), s.scale));
        }
        if (!compound->empty()) ctx.commands->execute(std::move(compound), ctx);
    }
    m_dragging = false;
    m_starts.clear();
}

// ============================================================================
//  YalnVertexTool
// ============================================================================

void YalnVertexTool::begin(const YalnEditContext& ctx,
                           const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_owner.reset();
    m_mesh = nullptr;
    m_vertexIndex = 0;

    const auto* hit = initial.first();
    if (!hit || hit->element != YalnPickElement::Vertex ||
        !ctx.selection || !ctx.camera)
    {
        m_dragging = false;
        return;
    }
    m_owner = hit->node;
    m_mesh = hit->mesh;
    m_vertexIndex = hit->primitiveIndex;
    m_before = hit->localPosition;
    m_current = m_before;
    m_world = hit->world;
    m_depth = std::max(0.1f, glm::length(hit->position - ctx.camera->getPosition()));
    m_dragging = m_mesh != nullptr;

    YalnPickResult single;
    single.hits.push_back(*hit);
    ctx.selection->set(std::move(single));
    ctx.notifySelection();
}

void YalnVertexTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (!m_dragging || !m_mesh) return;
    const glm::vec3 worldDelta = applyConstraints(
        screenDeltaToWorld(ctx, input.deltaPx, m_depth),
        input.axisConstraint, input.snapStep);
    const glm::mat3 invLinear = glm::inverse(glm::mat3(m_world));
    m_current = m_before + invLinear * worldDelta;
    m_mesh->setVertexPosition(m_vertexIndex, m_current);
    m_lastDelta = worldDelta;
    ctx.notify(true);   // 顶点变化需重新上传 GPU 缓冲
    ctx.notifySelection();
}

void YalnVertexTool::end(const YalnEditContext& ctx, const YalnEditInput& /*input*/)
{
    if (m_dragging && m_mesh && ctx.commands && glm::length(m_current - m_before) > kEps)
    {
        ctx.commands->execute(
            std::make_unique<YalnVertexMoveCommand>(m_owner, m_mesh, m_vertexIndex,
                                                    m_before, m_current), ctx);
    }
    m_dragging = false;
}

void YalnVertexTool::cancel(const YalnEditContext& ctx)
{
    if (m_dragging && m_mesh)
    {
        m_mesh->setVertexPosition(m_vertexIndex, m_before);
        ctx.notify(true);
    }
    YalnToolBase::cancel(ctx);
}

// ============================================================================
//  YalnCreateTool
// ============================================================================

YalnCreateTool::YalnCreateTool(Primitive primitive, float defaultSize)
    : m_primitive(primitive), m_defaultSize(std::max(0.05f, defaultSize)) {}

std::string YalnCreateTool::id() const
{
    switch (m_primitive)
    {
        case Primitive::Cube:    return "create_cube";
        case Primitive::Sphere:  return "create_sphere";
        case Primitive::Pyramid: return "create_pyramid";
    }
    return "create_cube";
}

std::string YalnCreateTool::name() const
{
    switch (m_primitive)
    {
        case Primitive::Cube:    return "创建立方体";
        case Primitive::Sphere:  return "创建球体";
        case Primitive::Pyramid: return "创建四棱锥";
    }
    return "创建几何体";
}

void YalnCreateTool::begin(const YalnEditContext& ctx,
                           const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_size = m_defaultSize;
    m_dragging = false;
    if (!ctx.camera) return;

    if (const YalnPickHit* hit = initial.first())
    {
        m_placePosition = hit->position + hit->normal * (m_defaultSize * 0.5f);
    }
    else
    {
        // 未命中模型时落到地面 z=0（Z 轴向上约定）
        const float dz = input.rayDir.z;
        const float t = std::abs(dz) > kEps ? -input.rayOrigin.z / dz : -1.0f;
        m_placePosition = t > 0.0f
            ? input.rayOrigin + input.rayDir * t
            : input.rayOrigin + input.rayDir * 10.0f;
    }
}

void YalnCreateTool::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (glm::distance(input.startPx, input.currentPx) < 4.0f) return;
    m_dragging = true;
    m_size = std::clamp(m_defaultSize * std::exp(input.deltaPx.x * 0.008f), 0.05f, 200.0f);
    ctx.message("新几何体尺寸：" + std::to_string(m_size).substr(0, 5));
}

void YalnCreateTool::end(const YalnEditContext& ctx, const YalnEditInput& /*input*/)
{
    m_dragging = false;
    if (!ctx.scene || !ctx.meshLibrary || !ctx.commands) return;

    std::unique_ptr<YalnMesh> mesh;
    switch (m_primitive)
    {
        case Primitive::Cube:    mesh = std::make_unique<YalnCube>(m_size, m_size, m_size); break;
        case Primitive::Sphere:  mesh = std::make_unique<YalnSphere>(m_size * 0.5f, 24); break;
        case Primitive::Pyramid: mesh = std::make_unique<YalnPyramid>(m_size, m_size, m_size); break;
    }
    if (!mesh) return;

    const YalnMeshHandle handle = ctx.meshLibrary->add(std::move(mesh));
    if (handle == YALN_INVALID_MESH) return;

    const std::string prefix = m_primitive == Primitive::Cube ? "Cube"
                             : m_primitive == Primitive::Sphere ? "Sphere" : "Pyramid";
    const auto root = ctx.scene->modelRoot() ? ctx.scene->modelRoot() : ctx.scene->root();
    if (!root) return;

    std::string name = prefix;
    for (int i = 1; root->find(name) != nullptr; ++i)
        name = prefix + "_" + std::to_string(i);

    auto node = std::make_shared<YalnNode>(name);
    node->attachDrawable(std::make_shared<YalnMeshDrawable>(*ctx.meshLibrary, handle));
    node->setPosition(toEigen(m_placePosition));

    ctx.commands->execute(std::make_unique<YalnCreateNodeCommand>(root, node), ctx);
    if (ctx.selection)
    {
        YalnPickResult sel;
        YalnPickHit hit;
        hit.element = YalnPickElement::Node;
        hit.node = node;
        hit.world = node->worldMatrix();
        hit.position = m_placePosition;
        hit.distance = ctx.camera ? glm::length(m_placePosition - ctx.camera->getPosition()) : 0.0f;
        sel.hits.push_back(std::move(hit));
        ctx.selection->set(std::move(sel));
        ctx.notifySelection();
    }
    ctx.message("已创建 " + name);
}

// ============================================================================
//  YalnDeleteTool
// ============================================================================

void YalnDeleteTool::begin([[maybe_unused]] const YalnEditContext& ctx,
                           const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_dragging = input.shape == YalnPickShape::Rectangle;
}

void YalnDeleteTool::end(const YalnEditContext& ctx, const YalnEditInput& input)
{
    m_dragging = false;
    if (!ctx.commands || !ctx.scene) return;
    YalnPickResult picks = input.regionComplete ? input.regionPicks
                         : (!m_initialPicks.empty() ? m_initialPicks
                            : (ctx.selection ? ctx.selection->result() : YalnPickResult{}));
    auto compound = std::make_unique<YalnCompoundCommand>();
    for (const auto& node : uniqueNodes(picks, ctx))
    {
        auto parent = node->parent().lock();
        if (parent) compound->add(std::make_unique<YalnDeleteNodeCommand>(parent, node));
    }
    if (compound->empty())
    {
        ctx.message("没有可删除的节点");
        return;
    }
    ctx.commands->execute(std::move(compound), ctx);
    if (ctx.selection)
    {
        ctx.selection->clear();
        ctx.notifySelection();
    }
}

// ============================================================================
//  YalnVisibilityTool
// ============================================================================

void YalnVisibilityTool::begin([[maybe_unused]] const YalnEditContext& ctx,
                               const YalnPickResult& initial, const YalnEditInput& input)
{
    m_startInput = input;
    m_initialPicks = initial;
    m_dragging = input.shape == YalnPickShape::Rectangle;
}

void YalnVisibilityTool::end(const YalnEditContext& ctx, const YalnEditInput& input)
{
    m_dragging = false;
    if (!ctx.commands) return;
    YalnPickResult picks = input.regionComplete ? input.regionPicks
                         : (!m_initialPicks.empty() ? m_initialPicks
                            : (ctx.selection ? ctx.selection->result() : YalnPickResult{}));

    std::set<const YalnDrawable*> seen;
    bool nextVisible = true;
    auto compound = std::make_unique<YalnCompoundCommand>();
    for (const auto& hit : picks.hits)
    {
        if (!hit.drawable || !seen.insert(hit.drawable.get()).second) continue;
        nextVisible = !hit.drawable->visible();
        break;
    }
    for (const auto& hit : picks.hits)
    {
        if (!hit.drawable || !seen.insert(hit.drawable.get()).second) continue;
        compound->add(std::make_unique<YalnVisibilityCommand>(
            hit.drawable, hit.drawable->visible(), nextVisible));
    }
    if (!compound->empty()) ctx.commands->execute(std::move(compound), ctx);
}

// ============================================================================
//  YalnToolManager
// ============================================================================

YalnToolManager::YalnToolManager()
{
    registerTool(std::make_unique<YalnSelectTool>());
    registerTool(std::make_unique<YalnMoveTool>());
    registerTool(std::make_unique<YalnRotateTool>());
    registerTool(std::make_unique<YalnScaleTool>());
    registerTool(std::make_unique<YalnVertexTool>());
    registerTool(std::make_unique<YalnCreateTool>(YalnCreateTool::Primitive::Cube));
    registerTool(std::make_unique<YalnCreateTool>(YalnCreateTool::Primitive::Sphere));
    registerTool(std::make_unique<YalnCreateTool>(YalnCreateTool::Primitive::Pyramid));
    registerTool(std::make_unique<YalnDeleteTool>());
    registerTool(std::make_unique<YalnVisibilityTool>());
}

bool YalnToolManager::registerTool(std::unique_ptr<IYalnTool> tool)
{
    if (!tool) return false;
    for (const auto& existing : m_tools)
    {
        if (existing->id() == tool->id()) return false;
    }
    m_tools.push_back(std::move(tool));
    return true;
}

IYalnTool* YalnToolManager::tool(const std::string& id) const
{
    for (const auto& t : m_tools)
    {
        if (t->id() == id) return t.get();
    }
    return nullptr;
}

IYalnTool* YalnToolManager::toolByIndex(std::size_t index) const
{
    return index < m_tools.size() ? m_tools[index].get() : nullptr;
}

IYalnTool* YalnToolManager::activeTool() const
{
    return tool(m_activeId);
}

bool YalnToolManager::setActiveTool(const std::string& id, const YalnEditContext& ctx)
{
    if (tool(id) == nullptr) return false;
    if (m_activeId == id) return true;
    cancel(ctx);
    m_activeId = id;
    return true;
}

void YalnToolManager::begin(const YalnEditContext& ctx,
                            const YalnPickResult& initial, const YalnEditInput& input)
{
    if (auto* t = activeTool()) t->begin(ctx, initial, input);
}

void YalnToolManager::drag(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (auto* t = activeTool()) t->drag(ctx, input);
}

void YalnToolManager::end(const YalnEditContext& ctx, const YalnEditInput& input)
{
    if (auto* t = activeTool()) t->end(ctx, input);
}

void YalnToolManager::cancel(const YalnEditContext& ctx)
{
    if (auto* t = activeTool()) t->cancel(ctx);
}

bool YalnToolManager::isEditing() const
{
    const auto* t = activeTool();
    return t != nullptr && t->isDragging();
}

// ============================================================================
//  YalnEditSystem
// ============================================================================

YalnEditSystem::YalnEditSystem() = default;

void YalnEditSystem::bind(std::shared_ptr<IYalnScene> scene,
                          YalnCamera* camera,
                          YalnMeshLibrary* meshLibrary,
                          glm::ivec2 viewport)
{
    m_scene = std::move(scene);
    m_camera = camera;
    m_meshLibrary = meshLibrary;
    m_viewport = viewport;
}

void YalnEditSystem::setCallbacks(std::function<void(bool)> onSceneRebuild,
                                  std::function<void()> onSelectionChanged,
                                  std::function<void(const std::string&)> onMessage)
{
    m_onSceneRebuild = std::move(onSceneRebuild);
    m_onSelectionChanged = std::move(onSelectionChanged);
    m_onMessage = std::move(onMessage);
}

YalnEditContext YalnEditSystem::makeContext() const
{
    YalnEditContext ctx;
    ctx.scene = m_scene;
    ctx.camera = m_camera;
    ctx.meshLibrary = m_meshLibrary;
    ctx.pickers = const_cast<YalnPickerRegistry*>(&m_pickers);
    ctx.commands = const_cast<YalnEditCommandStack*>(&m_commands);
    ctx.selection = const_cast<YalnSelection*>(&m_selection);
    ctx.viewport = m_viewport;
    ctx.requestSceneRebuild = m_onSceneRebuild;
    ctx.requestSelectionChanged = m_onSelectionChanged;
    ctx.reportMessage = m_onMessage;
    return ctx;
}

bool YalnEditSystem::setActiveTool(const std::string& id)
{
    return m_tools.setActiveTool(id, makeContext());
}

IYalnTool* YalnEditSystem::activeTool() const
{
    return m_tools.activeTool();
}

YalnPickResult YalnEditSystem::pick(const YalnPickQuery& query) const
{
    YalnPickQuery q = query;
    q.targetMask = q.targetMask & m_targetMask;
    return m_pickers.pick(q);
}

void YalnEditSystem::beginEdit(const YalnPickResult& initial, const YalnEditInput& input)
{
    m_tools.begin(makeContext(), initial, input);
}

void YalnEditSystem::dragEdit(const YalnEditInput& input)
{
    m_tools.drag(makeContext(), input);
}

void YalnEditSystem::endEdit(const YalnEditInput& input)
{
    m_tools.end(makeContext(), input);
}

void YalnEditSystem::cancelEdit()
{
    m_tools.cancel(makeContext());
}

bool YalnEditSystem::isEditing() const
{
    return m_tools.isEditing();
}

void YalnEditSystem::notifySelection()
{
    if (m_onSelectionChanged) m_onSelectionChanged();
}

bool YalnEditSystem::undo()
{
    const bool ok = m_commands.undo(makeContext());
    if (ok) notifySelection();
    return ok;
}

bool YalnEditSystem::redo()
{
    const bool ok = m_commands.redo(makeContext());
    if (ok) notifySelection();
    return ok;
}

void YalnEditSystem::clearHistory()
{
    cancelEdit();
    m_commands.clear();
    m_selection.clear();
    notifySelection();
}
