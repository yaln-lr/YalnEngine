#include "../include/yalnfirstpersoncamera.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace {
constexpr glm::vec3 kWorldUp(0.0f, 0.0f, 1.0f);   // 本引擎使用 Z 轴向上
}

YalnFirstPersonCamera::YalnFirstPersonCamera(float fov, float aspect, float nearPlane, float farPlane)
    : YalnPerspectiveCamera(fov, aspect, nearPlane, farPlane)
{
    // 与路径相机统一朝向约定：+X=前、+Y=上、+Z=右
    m_orientation = lookAtOrientation(m_target - m_position, m_up);
}

// ==================== 朝向（四元数） ====================

void YalnFirstPersonCamera::setRotation(float yaw, float pitch)
{
    // 兼容入口：以水平前向 (+X)、世界 +Z 向上为基准构造，再施加 yaw/pitch。
    // getYaw()/getPitch() 与此互为逆运算。
    const Eigen::Quaternionf base = lookAtOrientation(glm::vec3(1.0f, 0.0f, 0.0f), kWorldUp);
    m_orientation = rotateViewOrientation(base, yaw, pitch);
}

void YalnFirstPersonCamera::rotate(float yawDelta, float pitchDelta)
{
    m_orientation = rotateViewOrientation(m_orientation, yawDelta, pitchDelta);
}

glm::vec3 YalnFirstPersonCamera::upVector() const
{
    return toGlm(m_orientation * Eigen::Vector3f::UnitY());
}

float YalnFirstPersonCamera::getYaw() const
{
    const glm::vec3 f = forward();
    return std::atan2(f.y, f.x);
}

float YalnFirstPersonCamera::getPitch() const
{
    return std::asin(glm::clamp(forward().z, -1.0f, 1.0f));
}

// ==================== 方向 ====================

glm::vec3 YalnFirstPersonCamera::forward() const
{
    // 朝向作用在本地 +X 上（约定：本地 +X = 视线方向）
    return toGlm(m_orientation * Eigen::Vector3f::UnitX());
}

glm::vec3 YalnFirstPersonCamera::right() const
{
    // 本地 +Z = 右方向；yaw/pitch 复合不引入 roll，因此始终水平
    return toGlm(m_orientation * Eigen::Vector3f::UnitZ());
}

// ==================== 移动 ====================

void YalnFirstPersonCamera::moveForward(float dist)
{
    m_position += forward() * dist;
}

void YalnFirstPersonCamera::moveRight(float dist)
{
    m_position += right() * dist;
}

void YalnFirstPersonCamera::moveUp(float dist)
{
    m_position += kWorldUp * dist;
}

// ==================== 视图 ====================

glm::mat4 YalnFirstPersonCamera::getViewMatrix()
{
    // 四元数基底中 up ⊥ forward 恒成立，任意俯仰都不会 lookAt 退化
    return glm::lookAt(m_position, m_position + forward(), upVector());
}

void YalnFirstPersonCamera::setTarget(const glm::vec3& target)
{
    const glm::vec3 dir = target - m_position;
    if (glm::length(dir) < 1e-5f) return;

    // 与路径相机共用 lookAt 四元数构造，可看向天顶/天底且无万向死锁
    m_orientation = lookAtOrientation(dir, kWorldUp);
}
