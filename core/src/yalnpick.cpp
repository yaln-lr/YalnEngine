#include "../include/yalnpick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <unordered_set>

namespace {
constexpr float kEps = 1e-6f;

int elementPriority(YalnPickElement e)
{
    switch (e)
    {
        case YalnPickElement::Vertex: return 0;
        case YalnPickElement::Edge:   return 1;
        case YalnPickElement::Face:   return 2;
        case YalnPickElement::Volume: return 3;
        case YalnPickElement::Node:   return 4;
        default:                      return 5;
    }
}

// 屏幕像素坐标 ←→ NDC：与 QtViewer::rayFromScreen 保持一致的 Y 方向
bool projectToScreen(const glm::vec3& world, const glm::mat4& vp,
                     const glm::ivec2& viewport, glm::vec2& out)
{
    const glm::vec4 clip = vp * glm::vec4(world, 1.0f);
    if (clip.w <= kEps) return false;
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out = { (ndc.x * 0.5f + 0.5f) * static_cast<float>(viewport.x),
            (ndc.y * 0.5f + 0.5f) * static_cast<float>(viewport.y) };
    return true;
}

bool rayFromScreen(const YalnPickQuery& q, float x, float y,
                   glm::vec3& origin, glm::vec3& dir)
{
    const glm::mat4 inv = glm::inverse(q.camera->getMatrix());
    const float nx = 2.0f * x / static_cast<float>(q.viewport.x) - 1.0f;
    const float ny = 2.0f * y / static_cast<float>(q.viewport.y) - 1.0f;
    const glm::vec4 p0 = inv * glm::vec4(nx, ny, 0.0f, 1.0f);
    const glm::vec4 p1 = inv * glm::vec4(nx, ny, 1.0f, 1.0f);
    if (std::abs(p0.w) < kEps || std::abs(p1.w) < kEps) return false;
    const glm::vec3 a = glm::vec3(p0) / p0.w;
    const glm::vec3 b = glm::vec3(p1) / p1.w;
    if (glm::length(b - a) < kEps) return false;
    origin = q.camera->getPosition();
    dir = glm::normalize(b - a);
    return true;
}

bool rayAabb(const glm::vec3& ro, const glm::vec3& rd,
             const glm::vec3& bmin, const glm::vec3& bmax, float& tHit)
{
    float tMin = 0.0f;
    float tMax = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i)
    {
        if (std::abs(rd[i]) < kEps)
        {
            if (ro[i] < bmin[i] || ro[i] > bmax[i]) return false;
        }
        else
        {
            const float invD = 1.0f / rd[i];
            float t0 = (bmin[i] - ro[i]) * invD;
            float t1 = (bmax[i] - ro[i]) * invD;
            if (t0 > t1) std::swap(t0, t1);
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMin > tMax) return false;
        }
    }
    tHit = tMin;
    return true;
}

// Möller–Trumbore，不剔除背面（模型编辑需要能选到背面）
bool rayTriangle(const glm::vec3& ro, const glm::vec3& rd,
                 const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                 float& tHit)
{
    const glm::vec3 e1 = b - a;
    const glm::vec3 e2 = c - a;
    const glm::vec3 tv = ro - a;
    const glm::vec3 p = glm::cross(rd, e2);
    const float det = glm::dot(e1, p);
    if (std::abs(det) < 1e-8f) return false;
    const float invDet = 1.0f / det;
    const float u = glm::dot(tv, p) * invDet;
    if (u < 0.0f || u > 1.0f) return false;
    const glm::vec3 qv = glm::cross(tv, e1);
    const float v = glm::dot(rd, qv) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;
    const float t = glm::dot(e2, qv) * invDet;
    if (t <= 1e-6f) return false;
    tHit = t;
    return true;
}

bool worldAabbOfMesh(const YalnMesh* mesh, const glm::mat4& world,
                     glm::vec3& bmin, glm::vec3& bmax)
{
    if (mesh == nullptr) return false;
    glm::vec3 lmin, lmax;
    if (!mesh->getLocalBounds(lmin, lmax)) return false;
    bmin = glm::vec3(std::numeric_limits<float>::max());
    bmax = glm::vec3(std::numeric_limits<float>::lowest());
    for (int c = 0; c < 8; ++c)
    {
        const glm::vec3 corner((c & 1) ? lmax.x : lmin.x,
                               (c & 2) ? lmax.y : lmin.y,
                               (c & 4) ? lmax.z : lmin.z);
        const glm::vec3 wp = glm::vec3(world * glm::vec4(corner, 1.0f));
        bmin = glm::min(bmin, wp);
        bmax = glm::max(bmax, wp);
    }
    return true;
}

// 递归计算节点子树（含自身绘制项）的世界包围盒；开关节点只计激活分支
bool subtreeBounds(const YalnNode& node, glm::vec3& bmin, glm::vec3& bmax)
{
    bool any = false;
    const glm::mat4& nodeWorld = node.worldMatrix();
    for (const auto& drawable : node.drawables())
    {
        if (!drawable || !drawable->visible()) continue;
        glm::vec3 dmin, dmax;
        if (!worldAabbOfMesh(drawable->mesh(), nodeWorld * drawable->localMatrix(),
                             dmin, dmax)) continue;
        if (!any) { bmin = dmin; bmax = dmax; any = true; }
        else { bmin = glm::min(bmin, dmin); bmax = glm::max(bmax, dmax); }
    }

    const auto* switchNode = dynamic_cast<const YalnSwitchNode*>(&node);
    const auto& children = node.children();
    for (std::size_t i = 0; i < children.size(); ++i)
    {
        if (switchNode && static_cast<int>(i) != switchNode->activeIndex()) continue;
        if (!children[i]) continue;
        glm::vec3 cmin, cmax;
        if (subtreeBounds(*children[i], cmin, cmax))
        {
            if (!any) { bmin = cmin; bmax = cmax; any = true; }
            else { bmin = glm::min(bmin, cmin); bmax = glm::max(bmax, cmax); }
        }
    }
    return any;
}

// 按顶点布局的 Position 语义读取世界坐标，兼容任意顶点格式
bool readVertexWorld(const YalnMesh& mesh, const glm::mat4& world,
                     std::uint32_t index, glm::vec3& out)
{
    const YalnVertexView vv = mesh.vertexView();
    const YalnVertexElement* posElem =
        mesh.getVertexLayout().find(YalnVertexSemantic::Position);
    if (index >= vv.count || posElem == nullptr ||
        posElem->format != vk::Format::eR32G32B32Sfloat ||
        vv.stride < posElem->offset + 3 * sizeof(float))
    {
        return false;
    }
    const auto* p = reinterpret_cast<const float*>(
        vv.data + static_cast<std::size_t>(index) * vv.stride + posElem->offset);
    out = glm::vec3(world * glm::vec4(p[0], p[1], p[2], 1.0f));
    return true;
}

std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b)
{
    if (a > b) std::swap(a, b);
    return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
}

// 遍历网格唯一边：(顶点下标 a, b, 边序号)
void forEachUniqueEdge(const YalnMesh& mesh,
                       const std::function<void(std::uint32_t, std::uint32_t, std::uint32_t)>& fn)
{
    const YalnVertexView vv = mesh.vertexView();
    const auto& indices = mesh.getIndices();
    const std::size_t triCount = indices.empty() ? vv.count / 3 : indices.size() / 3;
    std::unordered_set<std::uint64_t> seen;
    std::uint32_t edgeIndex = 0;
    for (std::size_t t = 0; t < triCount; ++t)
    {
        const std::uint32_t ids[3] = {
            indices.empty() ? static_cast<std::uint32_t>(3 * t) : indices[3 * t],
            indices.empty() ? static_cast<std::uint32_t>(3 * t + 1) : indices[3 * t + 1],
            indices.empty() ? static_cast<std::uint32_t>(3 * t + 2) : indices[3 * t + 2]
        };
        for (int k = 0; k < 3; ++k)
        {
            const std::uint32_t a = ids[k];
            const std::uint32_t b = ids[(k + 1) % 3];
            if (a >= vv.count || b >= vv.count) continue;
            const std::uint64_t key = edgeKey(a, b);
            if (seen.insert(key).second)
            {
                fn(a, b, edgeIndex++);
            }
        }
    }
}

// ---------------- 2D 几何工具 ----------------

float distPointToSegment2D(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b,
                           float& outT)
{
    const glm::vec2 ab = b - a;
    const float len2 = glm::dot(ab, ab);
    if (len2 < kEps) { outT = 0.0f; return glm::distance(p, a); }
    outT = glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
    return glm::distance(p, a + ab * outT);
}

bool pointInPolygon(const glm::vec2& p, const std::vector<glm::vec2>& poly)
{
    bool inside = false;
    for (std::size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
    {
        const glm::vec2& a = poly[i];
        const glm::vec2& b = poly[j];
        if (((a.y > p.y) != (b.y > p.y)) &&
            (p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x))
        {
            inside = !inside;
        }
    }
    return inside;
}

float orient2D(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool segmentsIntersect2D(const glm::vec2& a, const glm::vec2& b,
                         const glm::vec2& c, const glm::vec2& d)
{
    const float d1 = orient2D(a, b, c);
    const float d2 = orient2D(a, b, d);
    const float d3 = orient2D(c, d, a);
    const float d4 = orient2D(c, d, b);
    if (((d1 > kEps && d2 < -kEps) || (d1 < -kEps && d2 > kEps)) &&
        ((d3 > kEps && d4 < -kEps) || (d3 < -kEps && d4 > kEps)))
    {
        return true;
    }
    // 共线重叠
    auto onSegment = [](const glm::vec2& p, const glm::vec2& u, const glm::vec2& v) {
        return std::abs(orient2D(u, v, p)) <= kEps &&
               p.x >= std::min(u.x, v.x) - kEps && p.x <= std::max(u.x, v.x) + kEps &&
               p.y >= std::min(u.y, v.y) - kEps && p.y <= std::max(u.y, v.y) + kEps;
    };
    return (std::abs(d1) <= kEps && onSegment(c, a, b)) ||
           (std::abs(d2) <= kEps && onSegment(d, a, b)) ||
           (std::abs(d3) <= kEps && onSegment(a, c, d)) ||
           (std::abs(d4) <= kEps && onSegment(b, c, d));
}

bool pointInTriangle2D(const glm::vec2& p, const std::array<glm::vec2, 3>& tri)
{
    const float c1 = orient2D(tri[0], tri[1], p);
    const float c2 = orient2D(tri[1], tri[2], p);
    const float c3 = orient2D(tri[2], tri[0], p);
    const bool hasNeg = (c1 < -kEps) || (c2 < -kEps) || (c3 < -kEps);
    const bool hasPos = (c1 > kEps) || (c2 > kEps) || (c3 > kEps);
    return !(hasNeg && hasPos);
}

bool triangleOverlapsPolygon(const std::array<glm::vec2, 3>& tri,
                             const std::vector<glm::vec2>& poly)
{
    for (const auto& p : poly)
    {
        if (pointInTriangle2D(p, tri)) return true;
    }
    for (const auto& v : tri)
    {
        if (pointInPolygon(v, poly)) return true;
    }
    for (std::size_t i = 0; i < 3; ++i)
    {
        const glm::vec2 a = tri[i];
        const glm::vec2 b = tri[(i + 1) % 3];
        for (std::size_t j = 0; j < poly.size(); ++j)
        {
            if (segmentsIntersect2D(a, b, poly[j], poly[(j + 1) % poly.size()]))
                return true;
        }
    }
    return false;
}

bool segmentOverlapsPolygon(const glm::vec2& a, const glm::vec2& b,
                            const std::vector<glm::vec2>& poly)
{
    if (pointInPolygon(a, poly) || pointInPolygon(b, poly)) return true;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        if (segmentsIntersect2D(a, b, poly[i], poly[(i + 1) % poly.size()]))
            return true;
    }
    return false;
}

struct Bounds2D { float minX, minY, maxX, maxY; };

Bounds2D polygonBounds2D(const std::vector<glm::vec2>& poly)
{
    Bounds2D b{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
    for (const auto& p : poly)
    {
        b.minX = std::min(b.minX, p.x); b.maxX = std::max(b.maxX, p.x);
        b.minY = std::min(b.minY, p.y); b.maxY = std::max(b.maxY, p.y);
    }
    return b;
}

bool boundsOverlap2D(const Bounds2D& a, const Bounds2D& b)
{
    return a.minX <= b.maxX && a.maxX >= b.minX &&
           a.minY <= b.maxY && a.maxY >= b.minY;
}

glm::vec2 polygonCentroid(const std::vector<glm::vec2>& poly)
{
    glm::vec2 sum(0.0f);
    for (const auto& p : poly) sum += p;
    return sum / static_cast<float>(poly.size());
}

void applyMaxHits(YalnPickResult& result, std::size_t maxHits)
{
    result.sortByPriority();
    if (maxHits > 0 && result.hits.size() > maxHits)
    {
        result.hits.resize(maxHits);
    }
}
}  // namespace

// ============================================================================
//  值类型实现
// ============================================================================

std::string YalnPickHit::label() const
{
    const char* nodeName = node ? node->name().c_str() : "未知节点";
    switch (element)
    {
        case YalnPickElement::Vertex:
            return "点 @" + std::string(nodeName) + " v" + std::to_string(primitiveIndex);
        case YalnPickElement::Edge:
            return "线 @" + std::string(nodeName) + " e" + std::to_string(primitiveIndex);
        case YalnPickElement::Face:
            return "面 @" + std::string(nodeName) + " f" + std::to_string(primitiveIndex);
        case YalnPickElement::Volume:
            return "体 @" + std::string(nodeName);
        case YalnPickElement::Node:
            return "节点 @" + std::string(nodeName);
        default:
            return "无";
    }
}

YalnPickResult YalnPickResult::filtered(YalnPickElement element) const
{
    YalnPickResult out;
    for (const auto& hit : hits)
    {
        if (hit.element == element) out.hits.push_back(hit);
    }
    return out;
}

void YalnPickResult::sortByPriority()
{
    std::stable_sort(hits.begin(), hits.end(), [](const YalnPickHit& a, const YalnPickHit& b) {
        const int pa = elementPriority(a.element);
        const int pb = elementPriority(b.element);
        if (pa != pb) return pa < pb;
        // 体/节点按包围体体积优先（选中最内层的小对象）
        if ((a.element == YalnPickElement::Volume || a.element == YalnPickElement::Node) &&
            std::abs(a.volume - b.volume) > kEps)
        {
            return a.volume < b.volume;
        }
        if (std::abs(a.distance - b.distance) > 1e-4f) return a.distance < b.distance;
        if (std::abs(a.screenDistancePx - b.screenDistancePx) > 1e-3f)
            return a.screenDistancePx < b.screenDistancePx;
        if (a.instanceIndex != b.instanceIndex) return a.instanceIndex < b.instanceIndex;
        return a.primitiveIndex < b.primitiveIndex;
    });
}

YalnPickElement YalnPickerConfig::enabledTargets() const
{
    YalnPickElement mask = YalnPickElement::None;
    if (pickVertices) mask = mask | YalnPickElement::Vertex;
    if (pickEdges)    mask = mask | YalnPickElement::Edge;
    if (pickFaces)    mask = mask | YalnPickElement::Face;
    if (pickVolumes)  mask = mask | YalnPickElement::Volume;
    if (pickNodes)    mask = mask | YalnPickElement::Node;
    return mask;
}

YalnPickElement YalnPickerBase::effectiveMask(const YalnPickQuery& query) const
{
    return query.targetMask & m_config.enabledTargets();
}

std::size_t YalnPickerBase::effectiveMaxHits(const YalnPickQuery& query) const
{
    if (query.maxHits > 0 && m_config.maxHits > 0)
        return std::min(query.maxHits, m_config.maxHits);
    return query.maxHits > 0 ? query.maxHits : m_config.maxHits;
}

// ============================================================================
//  YalnPointPicker
// ============================================================================

YalnPickResult YalnPointPicker::pick(const YalnPickQuery& query) const
{
    YalnPickResult result;
    if (!query.valid()) return result;

    const YalnPickElement mask = effectiveMask(query);
    if (mask == YalnPickElement::None) return result;

    glm::vec3 ro, rd;
    if (!rayFromScreen(query, query.region.point.x, query.region.point.y, ro, rd))
        return result;

    const glm::mat4 vp = query.camera->getMatrix();
    const float tol = std::max(1.0f,
        query.region.pointTolerancePx > 0.0f ? query.region.pointTolerancePx
                                            : m_config.pointTolerancePx);
    const bool useDepth = query.region.depthTest && m_config.depthTest;
    const auto& instances = query.scene->instances();

    // 先求最前面的精确面命中（作为点/线的遮挡参考与最近面距离）
    float nearestFaceT = std::numeric_limits<float>::infinity();

    auto occluded = [&](float depth) -> bool {
        return useDepth && nearestFaceT < std::numeric_limits<float>::infinity() &&
               depth > nearestFaceT + 0.01f + nearestFaceT * 0.002f;
    };

    for (std::size_t instIdx = 0; instIdx < instances.size(); ++instIdx)
    {
        const auto& inst = instances[instIdx];
        if (!inst.drawable || !inst.drawable->visible()) continue;
        const YalnMesh* mesh = inst.drawable->mesh();
        if (mesh == nullptr) continue;

        glm::vec3 bmin, bmax;
        const bool hasBounds = worldAabbOfMesh(mesh, inst.world, bmin, bmax);
        float aabbT = 0.0f;
        // 包围盒仅用于面/体的粗筛；顶点/边按屏幕容差拾取，允许光标略在轮廓外
        const bool aabbHit = hasBounds && rayAabb(ro, rd, bmin, bmax, aabbT);

        YalnPickHit base;
        base.drawable = inst.drawable;
        base.node = inst.node.lock();
        base.mesh = const_cast<YalnMesh*>(mesh);
        base.world = inst.world;
        base.instanceIndex = instIdx;
        base.volume = hasBounds
            ? (bmax.x - bmin.x) * (bmax.y - bmin.y) * (bmax.z - bmin.z) : 0.0f;

        // ---- 面（精确射线-三角形）----
        if (hasPickElement(mask, YalnPickElement::Face) && aabbHit &&
            aabbT < nearestFaceT)
        {
            const YalnVertexView vv = mesh->vertexView();
            const auto& indices = mesh->getIndices();
            const std::size_t triCount = indices.empty() ? vv.count / 3 : indices.size() / 3;
            for (std::size_t t = 0; t < triCount; ++t)
            {
                const std::uint32_t i0 = indices.empty() ? static_cast<std::uint32_t>(3 * t) : indices[3 * t];
                const std::uint32_t i1 = indices.empty() ? static_cast<std::uint32_t>(3 * t + 1) : indices[3 * t + 1];
                const std::uint32_t i2 = indices.empty() ? static_cast<std::uint32_t>(3 * t + 2) : indices[3 * t + 2];
                glm::vec3 p0, p1, p2;
                if (!readVertexWorld(*mesh, inst.world, i0, p0) ||
                    !readVertexWorld(*mesh, inst.world, i1, p1) ||
                    !readVertexWorld(*mesh, inst.world, i2, p2)) continue;
                float tHit = 0.0f;
                if (!rayTriangle(ro, rd, p0, p1, p2, tHit)) continue;

                nearestFaceT = std::min(nearestFaceT, tHit);

                YalnPickHit hit = base;
                hit.element = YalnPickElement::Face;
                hit.primitiveIndex = static_cast<std::uint32_t>(t);
                hit.vertexIndices = { i0, i1, i2 };
                hit.position = ro + rd * tHit;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(hit.position, 1.0f));
                const glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
                hit.normal = glm::length(n) > kEps
                    ? glm::normalize(glm::transpose(glm::inverse(glm::mat3(inst.world))) * n)
                    : glm::vec3(0.0f, 0.0f, 1.0f);
                hit.distance = tHit;
                hit.screenDistancePx = 0.0f;
                result.hits.push_back(std::move(hit));
            }
        }

        // ---- 体（包围体入射点）----
        if (hasPickElement(mask, YalnPickElement::Volume) && aabbHit && !occluded(aabbT))
        {
            YalnPickHit hit = base;
            hit.element = YalnPickElement::Volume;
            hit.position = ro + rd * aabbT;
            hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(hit.position, 1.0f));
            hit.distance = aabbT;
            hit.screenDistancePx = 0.0f;
            result.hits.push_back(std::move(hit));
        }

        // ---- 点（顶点屏幕距离）----
        if (hasPickElement(mask, YalnPickElement::Vertex))
        {
            const YalnVertexView vv = mesh->vertexView();
            for (std::uint32_t v = 0; v < vv.count; ++v)
            {
                glm::vec3 wp;
                if (!readVertexWorld(*mesh, inst.world, v, wp)) break;
                glm::vec2 sp;
                if (!projectToScreen(wp, vp, query.viewport, sp)) continue;
                const float dPx = glm::distance(sp, query.region.point);
                if (dPx > tol) continue;
                const float depth = glm::length(wp - ro);
                if (occluded(depth)) continue;
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Vertex;
                hit.primitiveIndex = v;
                hit.vertexIndices = { v, v, v };
                hit.position = wp;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(wp, 1.0f));
                hit.distance = depth;
                hit.screenDistancePx = dPx;
                result.hits.push_back(std::move(hit));
            }
        }

        // ---- 线（唯一边到光标的屏幕距离）----
        if (hasPickElement(mask, YalnPickElement::Edge))
        {
            forEachUniqueEdge(*mesh, [&](std::uint32_t a, std::uint32_t b, std::uint32_t edgeIdx) {
                glm::vec3 wa, wb;
                if (!readVertexWorld(*mesh, inst.world, a, wa) ||
                    !readVertexWorld(*mesh, inst.world, b, wb)) return;
                glm::vec2 sa, sb;
                if (!projectToScreen(wa, vp, query.viewport, sa) ||
                    !projectToScreen(wb, vp, query.viewport, sb)) return;
                float segT = 0.0f;
                const float dPx = distPointToSegment2D(query.region.point, sa, sb, segT);
                if (dPx > tol) return;
                const glm::vec3 wp = glm::mix(wa, wb, segT);
                const float depth = glm::length(wp - ro);
                if (occluded(depth)) return;
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Edge;
                hit.primitiveIndex = edgeIdx;
                hit.vertexIndices = { a, b, 0 };
                hit.position = wp;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(wp, 1.0f));
                hit.normal = glm::normalize(glm::cross(wb - wa, ro - wa));
                hit.distance = depth;
                hit.screenDistancePx = dPx;
                result.hits.push_back(std::move(hit));
            });
        }
    }

    // ---- 节点（场景树子树包围体）----
    if (hasPickElement(mask, YalnPickElement::Node) &&
        query.scene->root() != nullptr)
    {
        std::function<void(const std::shared_ptr<YalnNode>&)> visit =
            [&](const std::shared_ptr<YalnNode>& node) {
                if (!node) return;
                glm::vec3 bmin, bmax;
                if (subtreeBounds(*node, bmin, bmax))
                {
                    float t = 0.0f;
                    if (rayAabb(ro, rd, bmin, bmax, t) && !occluded(t))
                    {
                        YalnPickHit hit;
                        hit.element = YalnPickElement::Node;
                        hit.node = node;
                        hit.world = node->worldMatrix();
                        hit.position = ro + rd * t;
                        hit.localPosition = hit.position;
                        hit.distance = t;
                        hit.screenDistancePx = 0.0f;
                        hit.volume = (bmax.x - bmin.x) * (bmax.y - bmin.y) * (bmax.z - bmin.z);
                        result.hits.push_back(std::move(hit));
                    }
                }
                for (const auto& child : node->children()) visit(child);
            };
        visit(query.scene->root());
    }

    applyMaxHits(result, effectiveMaxHits(query));
    return result;
}

// ============================================================================
//  YalnRegionPicker（矩形 / 多边形共享）
// ============================================================================

YalnPickResult YalnRegionPicker::pick(const YalnPickQuery& query) const
{
    YalnPickResult result;
    if (!query.valid()) return result;

    const YalnPickElement mask = effectiveMask(query);
    if (mask == YalnPickElement::None) return result;

    const std::vector<glm::vec2> poly = regionPolygon(query.region);
    if (poly.size() < 3) return result;

    const Bounds2D polyBounds = polygonBounds2D(poly);
    const glm::vec2 center = polygonCentroid(poly);
    const glm::mat4 vp = query.camera->getMatrix();
    glm::vec3 cro, crd;
    const bool hasCenterRay = rayFromScreen(query, center.x, center.y, cro, crd);
    const auto& instances = query.scene->instances();

    for (std::size_t instIdx = 0; instIdx < instances.size(); ++instIdx)
    {
        const auto& inst = instances[instIdx];
        if (!inst.drawable || !inst.drawable->visible()) continue;
        const YalnMesh* mesh = inst.drawable->mesh();
        if (mesh == nullptr) continue;

        glm::vec3 bmin, bmax;
        const bool hasBounds = worldAabbOfMesh(mesh, inst.world, bmin, bmax);
        if (hasBounds)
        {
            Bounds2D projBounds{ std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                                 std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
            bool anyVisibleCorner = false;
            for (int c = 0; c < 8; ++c)
            {
                const glm::vec3 corner((c & 1) ? bmax.x : bmin.x,
                                       (c & 2) ? bmax.y : bmin.y,
                                       (c & 4) ? bmax.z : bmin.z);
                glm::vec2 sp;
                if (projectToScreen(glm::vec3(inst.world * glm::vec4(corner, 1.0f)),
                                    vp, query.viewport, sp))
                {
                    anyVisibleCorner = true;
                    projBounds.minX = std::min(projBounds.minX, sp.x);
                    projBounds.maxX = std::max(projBounds.maxX, sp.x);
                    projBounds.minY = std::min(projBounds.minY, sp.y);
                    projBounds.maxY = std::max(projBounds.maxY, sp.y);
                }
            }
            if (!anyVisibleCorner || !boundsOverlap2D(projBounds, polyBounds)) continue;
        }

        YalnPickHit base;
        base.drawable = inst.drawable;
        base.node = inst.node.lock();
        base.mesh = const_cast<YalnMesh*>(mesh);
        base.world = inst.world;
        base.instanceIndex = instIdx;
        base.volume = hasBounds
            ? (bmax.x - bmin.x) * (bmax.y - bmin.y) * (bmax.z - bmin.z) : 0.0f;

        const YalnVertexView vv = mesh->vertexView();
        const auto& indices = mesh->getIndices();
        const std::size_t triCount = indices.empty() ? vv.count / 3 : indices.size() / 3;

        // ---- 面（屏幕三角形与区域相交）----
        if (hasPickElement(mask, YalnPickElement::Face))
        {
            for (std::size_t t = 0; t < triCount; ++t)
            {
                const std::uint32_t i0 = indices.empty() ? static_cast<std::uint32_t>(3 * t) : indices[3 * t];
                const std::uint32_t i1 = indices.empty() ? static_cast<std::uint32_t>(3 * t + 1) : indices[3 * t + 1];
                const std::uint32_t i2 = indices.empty() ? static_cast<std::uint32_t>(3 * t + 2) : indices[3 * t + 2];
                glm::vec3 p0, p1, p2;
                glm::vec2 s0, s1, s2;
                if (!readVertexWorld(*mesh, inst.world, i0, p0) ||
                    !readVertexWorld(*mesh, inst.world, i1, p1) ||
                    !readVertexWorld(*mesh, inst.world, i2, p2)) continue;
                if (!projectToScreen(p0, vp, query.viewport, s0) ||
                    !projectToScreen(p1, vp, query.viewport, s1) ||
                    !projectToScreen(p2, vp, query.viewport, s2)) continue;
                if (!triangleOverlapsPolygon({ s0, s1, s2 }, poly)) continue;

                const glm::vec3 centroid = (p0 + p1 + p2) / 3.0f;
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Face;
                hit.primitiveIndex = static_cast<std::uint32_t>(t);
                hit.vertexIndices = { i0, i1, i2 };
                hit.position = centroid;
                hit.localPosition = (glm::vec3(p0) + glm::vec3(p1) + glm::vec3(p2)) / 3.0f;
                const glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
                hit.normal = glm::length(n) > kEps
                    ? glm::normalize(glm::transpose(glm::inverse(glm::mat3(inst.world))) * n)
                    : glm::vec3(0.0f, 0.0f, 1.0f);
                hit.distance = glm::length(centroid - query.camera->getPosition());
                hit.screenDistancePx = glm::distance((s0 + s1 + s2) / 3.0f, center);
                result.hits.push_back(std::move(hit));
            }
        }

        // ---- 点（顶点在区域内）----
        if (hasPickElement(mask, YalnPickElement::Vertex))
        {
            for (std::uint32_t v = 0; v < vv.count; ++v)
            {
                glm::vec3 wp;
                glm::vec2 sp;
                if (!readVertexWorld(*mesh, inst.world, v, wp)) break;
                if (!projectToScreen(wp, vp, query.viewport, sp)) continue;
                if (!pointInPolygon(sp, poly)) continue;
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Vertex;
                hit.primitiveIndex = v;
                hit.vertexIndices = { v, v, v };
                hit.position = wp;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(wp, 1.0f));
                hit.distance = glm::length(wp - query.camera->getPosition());
                hit.screenDistancePx = glm::distance(sp, center);
                result.hits.push_back(std::move(hit));
            }
        }

        // ---- 线（边与区域相交）----
        if (hasPickElement(mask, YalnPickElement::Edge))
        {
            forEachUniqueEdge(*mesh, [&](std::uint32_t a, std::uint32_t b, std::uint32_t edgeIdx) {
                glm::vec3 wa, wb;
                glm::vec2 sa, sb;
                if (!readVertexWorld(*mesh, inst.world, a, wa) ||
                    !readVertexWorld(*mesh, inst.world, b, wb)) return;
                if (!projectToScreen(wa, vp, query.viewport, sa) ||
                    !projectToScreen(wb, vp, query.viewport, sb)) return;
                if (!segmentOverlapsPolygon(sa, sb, poly)) return;
                const glm::vec3 mid = (wa + wb) * 0.5f;
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Edge;
                hit.primitiveIndex = edgeIdx;
                hit.vertexIndices = { a, b, 0 };
                hit.position = mid;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(mid, 1.0f));
                hit.normal = glm::normalize(glm::cross(wb - wa, query.camera->getPosition() - wa));
                hit.distance = glm::length(mid - query.camera->getPosition());
                hit.screenDistancePx = glm::distance((sa + sb) * 0.5f, center);
                result.hits.push_back(std::move(hit));
            });
        }

        // ---- 体（区域中心射线命中包围体）----
        if (hasPickElement(mask, YalnPickElement::Volume) && hasBounds && hasCenterRay)
        {
            float t = 0.0f;
            if (rayAabb(cro, crd, bmin, bmax, t))
            {
                YalnPickHit hit = base;
                hit.element = YalnPickElement::Volume;
                hit.position = cro + crd * t;
                hit.localPosition = glm::vec3(glm::inverse(inst.world) * glm::vec4(hit.position, 1.0f));
                hit.distance = t;
                hit.screenDistancePx = 0.0f;
                result.hits.push_back(std::move(hit));
            }
        }
    }

    // ---- 节点（子树包围体中心射线）----
    if (hasPickElement(mask, YalnPickElement::Node) &&
        hasCenterRay && query.scene->root() != nullptr)
    {
        std::function<void(const std::shared_ptr<YalnNode>&)> visit =
            [&](const std::shared_ptr<YalnNode>& node) {
                if (!node) return;
                glm::vec3 bmin, bmax;
                if (subtreeBounds(*node, bmin, bmax))
                {
                    float t = 0.0f;
                    if (rayAabb(cro, crd, bmin, bmax, t))
                    {
                        YalnPickHit hit;
                        hit.element = YalnPickElement::Node;
                        hit.node = node;
                        hit.world = node->worldMatrix();
                        hit.position = cro + crd * t;
                        hit.localPosition = hit.position;
                        hit.distance = t;
                        hit.screenDistancePx = 0.0f;
                        hit.volume = (bmax.x - bmin.x) * (bmax.y - bmin.y) * (bmax.z - bmin.z);
                        result.hits.push_back(std::move(hit));
                    }
                }
                for (const auto& child : node->children()) visit(child);
            };
        visit(query.scene->root());
    }

    applyMaxHits(result, effectiveMaxHits(query));
    return result;
}

std::vector<glm::vec2> YalnRectPicker::regionPolygon(const YalnPickRegion& region) const
{
    const float x0 = std::min(region.rect.x, region.rect.z);
    const float x1 = std::max(region.rect.x, region.rect.z);
    const float y0 = std::min(region.rect.y, region.rect.w);
    const float y1 = std::max(region.rect.y, region.rect.w);
    if (x1 - x0 < 1.0f || y1 - y0 < 1.0f) return {};
    return { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
}

std::vector<glm::vec2> YalnPolygonPicker::regionPolygon(const YalnPickRegion& region) const
{
    return region.polygon.size() >= 3 ? region.polygon : std::vector<glm::vec2>{};
}

// ============================================================================
//  YalnPickerRegistry
// ============================================================================

YalnPickerRegistry::YalnPickerRegistry()
{
    registerPicker(std::make_unique<YalnPointPicker>());
    registerPicker(std::make_unique<YalnRectPicker>());
    registerPicker(std::make_unique<YalnPolygonPicker>());
}

bool YalnPickerRegistry::registerPicker(std::unique_ptr<IYalnPicker> picker)
{
    if (!picker) return false;
    for (const auto& existing : m_pickers)
    {
        if (existing->shape() == picker->shape() || existing->id() == picker->id())
            return false;    // 形状/ID 唯一，保证注册表确定性
    }
    m_pickers.push_back(std::move(picker));
    return true;
}

IYalnPicker* YalnPickerRegistry::picker(YalnPickShape shape) const
{
    for (const auto& p : m_pickers)
    {
        if (p->shape() == shape) return p.get();
    }
    return nullptr;
}

IYalnPicker* YalnPickerRegistry::pickerById(const std::string& id) const
{
    for (const auto& p : m_pickers)
    {
        if (p->id() == id) return p.get();
    }
    return nullptr;
}

YalnPickResult YalnPickerRegistry::pick(const YalnPickQuery& query) const
{
    IYalnPicker* p = picker(query.region.shape);
    return p ? p->pick(query) : YalnPickResult{};
}
