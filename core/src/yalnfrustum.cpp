#include "../include/yalnfrustum.h"

#include <algorithm>
#include <cmath>

namespace {

// GLM 是列主序：m[col][row]。取数学意义上的第 row 行四个系数。
inline glm::vec4 matrixRow(const glm::mat4& m, int row)
{
    return glm::vec4(m[0][row], m[1][row], m[2][row], m[3][row]);
}

inline YalnFrustum::PlaneEq makePlane(const glm::vec4& row)
{
    YalnFrustum::PlaneEq p;
    p.normal = glm::vec3(row);
    p.d = row.w;
    const float len = glm::length(p.normal);
    if (len > 1e-8f)
    {
        p.normal /= len;
        p.d /= len;
    }
    return p;
}

} // namespace

void YalnFrustum::setFromViewProjection(const glm::mat4& m)
{
    const glm::vec4 r0 = matrixRow(m, 0);   // clip.x 系数
    const glm::vec4 r1 = matrixRow(m, 1);   // clip.y 系数
    const glm::vec4 r2 = matrixRow(m, 2);   // clip.z 系数
    const glm::vec4 r3 = matrixRow(m, 3);   // clip.w 系数

    // clip.x >= -w  →  r0 + r3 >= 0
    m_planes[static_cast<std::size_t>(Plane::Left)]   = makePlane(r0 + r3);
    // clip.x <=  w  →  r3 - r0 >= 0
    m_planes[static_cast<std::size_t>(Plane::Right)]  = makePlane(r3 - r0);
    // clip.y >= -w  →  r1 + r3 >= 0
    m_planes[static_cast<std::size_t>(Plane::Bottom)] = makePlane(r1 + r3);
    // clip.y <=  w  →  r3 - r1 >= 0
    m_planes[static_cast<std::size_t>(Plane::Top)]    = makePlane(r3 - r1);

    // 近平面两个候选（见头文件说明）
    // OpenGL: z_ndc >= -1 → z + w >= 0 → r2 + r3
    m_planes[static_cast<std::size_t>(Plane::NearGL)] = makePlane(r2 + r3);
    // Vulkan: z_ndc >= 0  → z >= 0     → r2
    m_planes[static_cast<std::size_t>(Plane::NearZO)] = makePlane(r2);

    // 远平面：z_ndc <= 1 → z <= w → r3 - r2（两种约定一致）
    m_planes[static_cast<std::size_t>(Plane::Far)]    = makePlane(r3 - r2);
}

bool YalnFrustum::isOutside(const PlaneEq& plane,
                            const glm::vec3& minBounds,
                            const glm::vec3& maxBounds)
{
    // p-vertex：AABB 中沿法线方向最"正"的角点（离平面最近的内侧角点）
    const glm::vec3 pVertex(
        plane.normal.x >= 0.0f ? maxBounds.x : minBounds.x,
        plane.normal.y >= 0.0f ? maxBounds.y : minBounds.y,
        plane.normal.z >= 0.0f ? maxBounds.z : minBounds.z);
    // 连这个最内侧角点都在平面外侧，则整个 AABB 在外
    return glm::dot(plane.normal, pVertex) + plane.d < 0.0f;
}

bool YalnFrustum::isOutside(const PlaneEq& plane,
                            const glm::vec3& center, float radius)
{
    return glm::dot(plane.normal, center) + plane.d < -radius;
}

bool YalnFrustum::intersectsAABB(const glm::vec3& minBounds,
                                 const glm::vec3& maxBounds) const
{
    // 四个侧面 + 远平面：任一平面判在外即可剔除
    const Plane sidePlanes[] = { Plane::Left, Plane::Right,
                                 Plane::Bottom, Plane::Top, Plane::Far };
    for (Plane p : sidePlanes)
    {
        if (isOutside(m_planes[static_cast<std::size_t>(p)], minBounds, maxBounds))
        {
            return false;
        }
    }

    // 近平面：GL 与 Vulkan 两个候选"都"判在外才剔除（保守，见头文件说明）
    const PlaneEq& nearGL = m_planes[static_cast<std::size_t>(Plane::NearGL)];
    const PlaneEq& nearZO = m_planes[static_cast<std::size_t>(Plane::NearZO)];
    if (isOutside(nearGL, minBounds, maxBounds) &&
        isOutside(nearZO, minBounds, maxBounds))
    {
        return false;
    }

    return true;
}

bool YalnFrustum::intersectsSphere(const glm::vec3& center, float radius) const
{
    const Plane sidePlanes[] = { Plane::Left, Plane::Right,
                                 Plane::Bottom, Plane::Top, Plane::Far };
    for (Plane p : sidePlanes)
    {
        if (isOutside(m_planes[static_cast<std::size_t>(p)], center, radius))
        {
            return false;
        }
    }

    const PlaneEq& nearGL = m_planes[static_cast<std::size_t>(Plane::NearGL)];
    const PlaneEq& nearZO = m_planes[static_cast<std::size_t>(Plane::NearZO)];
    if (isOutside(nearGL, center, radius) && isOutside(nearZO, center, radius))
    {
        return false;
    }

    return true;
}
