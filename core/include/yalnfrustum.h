#ifndef YALN_FRUSTUM_H
#define YALN_FRUSTUM_H

#include "global_type.h"

#include <array>
#include <glm/glm.hpp>

// ============================================================================
//  YalnFrustum —— 相机视锥体（裁剪平面集合）
//
//  从 viewProj = proj * view 矩阵用 Gribb–Hartmann 方法提取 6 个平面，
//  用于 CPU 侧的保守剔除：AABB 只要"可能"与视锥相交就保留，绝不会误剔
//  真正可见的物体（可能多留一些，但不会少画）。
//
//  深度约定兼容性：
//    本项目用 glm::perspective（NDC z ∈ [-1,1]，未定义
//    GLM_FORCE_DEPTH_ZERO_TO_ONE），而 Vulkan 原生是 z ∈ [0,1]。
//    近平面因此有两个候选：GL 为 row2+row3，Vulkan 为 row2。
//    这里同时保存两者，测试时"两者都判在外"才算剔除——对 GL 投影精确，
//    对 Vulkan ZO 投影保守，两种约定下都不会误剔。
//
//  矩阵索引：GLM 列主序，m[col][row]；平面 (a,b,c,d) 满足 a*x+b*y+c*z+d >= 0
//  表示点在平面内侧。
// ============================================================================
class YALN_CORE_EXPORT YalnFrustum
{
public:
    enum class Plane : std::size_t
    {
        Left = 0,
        Right,
        Bottom,
        Top,
        NearGL,   // z_ndc >= -1（OpenGL 约定）
        NearZO,   // z_ndc >= 0（Vulkan 约定）
        Far,      // z_ndc <= 1（两者一致）
        Count
    };

    struct PlaneEq
    {
        glm::vec3 normal{ 0.0f };
        float     d = 0.0f;
    };

    // 从 viewProj 矩阵提取平面（含归一化）
    void setFromViewProjection(const glm::mat4& viewProj);

    static YalnFrustum fromViewProjection(const glm::mat4& viewProj)
    {
        YalnFrustum f;
        f.setFromViewProjection(viewProj);
        return f;
    }

    // AABB 是否可能与视锥相交（相交或完全在内返回 true）
    bool intersectsAABB(const glm::vec3& minBounds,
                        const glm::vec3& maxBounds) const;

    // 球是否可能与视锥相交（预留给未来的包围球/点光范围测试）
    bool intersectsSphere(const glm::vec3& center, float radius) const;

    const PlaneEq& plane(Plane p) const
    {
        return m_planes[static_cast<std::size_t>(p)];
    }

private:
    // 单平面外侧判定：AABB 沿法线最"正"的角点仍在平面外侧
    static bool isOutside(const PlaneEq& plane,
                          const glm::vec3& minBounds,
                          const glm::vec3& maxBounds);
    static bool isOutside(const PlaneEq& plane,
                          const glm::vec3& center, float radius);

    std::array<PlaneEq, static_cast<std::size_t>(Plane::Count)> m_planes{};
};

#endif // YALN_FRUSTUM_H
