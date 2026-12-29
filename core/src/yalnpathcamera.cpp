#include "../include/yalnpathcamera.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
// 四元数最短弧 SLERP（自动处理 q 与 -q 等价的符号翻转）
Eigen::Quaternionf slerpShortest(const Eigen::Quaternionf& a,
                                 const Eigen::Quaternionf& b,
                                 float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    Eigen::Quaternionf end = b.normalized();
    if (a.dot(end) < 0.0f)
    {
        end.coeffs() = -end.coeffs();
    }
    return a.normalized().slerp(t, end).normalized();
}

}  // namespace

YalnPathCamera::YalnPathCamera(float fov, float aspect, float nearPlane, float farPlane)
    : YalnPerspectiveCamera(fov, aspect, nearPlane, farPlane)
{
    // 默认姿态与 YalnCameraBase 一致：(2,2,2) 看向原点，Z 轴向上
    m_orientation = orientationFromLookAt(m_target - m_position,
                                          glm::vec3(0.0f, 0.0f, 1.0f));
    syncBase();
}

// ======================== 路径点 CRUD ========================

void YalnPathCamera::addWaypoint(const YalnPathWaypoint& wp)
{
    m_waypoints.push_back(wp);
    if (m_waypoints.size() == 1)
    {
        m_segment = 0;
        m_segmentT = 0.0f;
    }
}

bool YalnPathCamera::insertWaypoint(std::size_t index, const YalnPathWaypoint& wp)
{
    if (index > m_waypoints.size())
    {
        return false;
    }
    m_waypoints.insert(m_waypoints.begin() + static_cast<std::ptrdiff_t>(index), wp);
    return true;
}

bool YalnPathCamera::removeWaypoint(std::size_t index)
{
    if (index >= m_waypoints.size())
    {
        return false;
    }
    m_waypoints.erase(m_waypoints.begin() + static_cast<std::ptrdiff_t>(index));
    if (m_segment > index)
    {
        --m_segment;
    }
    m_segment = std::min(m_segment, m_waypoints.empty() ? 0 : m_waypoints.size() - 1);
    m_segmentT = 0.0f;
    return true;
}

bool YalnPathCamera::setWaypoint(std::size_t index, const YalnPathWaypoint& wp)
{
    if (index >= m_waypoints.size())
    {
        return false;
    }
    m_waypoints[index] = wp;
    return true;
}

void YalnPathCamera::moveWaypoint(std::size_t from, std::size_t to)
{
    if (from >= m_waypoints.size() || to >= m_waypoints.size() || from == to)
    {
        return;
    }
    const YalnPathWaypoint wp = m_waypoints[from];
    m_waypoints.erase(m_waypoints.begin() + static_cast<std::ptrdiff_t>(from));
    m_waypoints.insert(m_waypoints.begin() + static_cast<std::ptrdiff_t>(to), wp);
}

void YalnPathCamera::clearWaypoints()
{
    m_waypoints.clear();
    m_playing = false;
    m_segment = 0;
    m_segmentT = 0.0f;
}

// ======================== 播放与速度 ========================

void YalnPathCamera::setPlaying(bool playing)
{
    m_playing = playing;
    if (playing)
    {
        // 首次开始播放时回到起点；暂停后继续则保留当前进度
        if (m_waypoints.empty())
        {
            m_playing = false;
            return;
        }
        if (m_segment >= m_waypoints.size() - 1 && !m_looping)
        {
            seekToStart();
        }
    }
}

void YalnPathCamera::seekToStart()
{
    m_segment = 0;
    m_segmentT = 0.0f;
    if (!m_waypoints.empty())
    {
        m_position = m_waypoints.front().position;
        m_orientation = m_waypoints.front().orientation.normalized();
        syncBase();
    }
}

void YalnPathCamera::setLinearSpeed(float unitsPerSecond)
{
    m_linearSpeed = std::max(0.0f, unitsPerSecond);
}

void YalnPathCamera::setAngularSpeed(float degreesPerSecond)
{
    m_angularSpeedDeg = std::max(0.0f, degreesPerSecond);
}

void YalnPathCamera::setAngularVelocityQuat(const Eigen::Quaternionf& q)
{
    if (q.norm() < 1e-6f)
    {
        m_angularVelocity = Eigen::Quaternionf::Identity();
        return;
    }
    Eigen::Quaternionf n = q.normalized();
    // 最短弧约定：把每秒旋转角限制在 <=180°（w >= 0）
    if (n.w() < 0.0f)
    {
        n.coeffs() = -n.coeffs();
    }
    m_angularVelocity = n;
}

// ======================== 姿态 ========================

void YalnPathCamera::rotate(float yawDelta, float pitchDelta)
{
    // 与第一人称相机共用约定：yaw 绕世界 Z 左乘，pitch 绕本地 +Z 右轴右乘
    m_orientation = rotateViewOrientation(m_orientation, yawDelta, pitchDelta);
    syncBase();
}

glm::vec3 YalnPathCamera::forward() const
{
    return toGlm(m_orientation * Eigen::Vector3f::UnitX());
}

glm::vec3 YalnPathCamera::upVector() const
{
    return toGlm(m_orientation * Eigen::Vector3f::UnitY());
}

Eigen::Quaternionf YalnPathCamera::orientationFromLookAt(const glm::vec3& lookForward,
                                                         const glm::vec3& lookUp)
{
    return lookAtOrientation(lookForward, lookUp);
}

void YalnPathCamera::syncBase()
{
    m_target = m_position + forward();
    m_up = upVector();
}

glm::mat4 YalnPathCamera::getViewMatrix()
{
    return glm::lookAt(m_position, m_position + forward(), upVector());
}

void YalnPathCamera::setPosition(const glm::vec3& position)
{
    m_position = position;
    syncBase();
}

void YalnPathCamera::setTarget(const glm::vec3& target)
{
    const glm::vec3 dir = target - m_position;
    if (glm::length(dir) < 1e-5f)
    {
        return;
    }
    // 必须以世界 Z 为上方向参考；若用缓存的 m_up（由上一次姿态反推，
    // 可能已含横滚），反复 setTarget 会累积 roll，使后续俯仰污染方位角。
    m_orientation = orientationFromLookAt(dir, glm::vec3(0.0f, 0.0f, 1.0f));
    syncBase();
}

// ======================== 每帧推进 ========================

bool YalnPathCamera::update(float dt)
{
    if (!m_playing || m_waypoints.empty() || dt <= 0.0f)
    {
        return false;
    }

    // 单个路径点：仅叠加角速度四元数自旋
    if (m_waypoints.size() == 1)
    {
        m_position = m_waypoints.front().position;
    }
    else
    {
        float travel = m_linearSpeed * dt;
        int guard = 0;
        while (travel > 0.0f && guard++ < 256)
        {
            if (m_segment >= m_waypoints.size() - 1)
            {
                if (!m_looping)
                {
                    m_playing = false;
                    break;
                }
                m_segment = 0;
                m_segmentT = 0.0f;
                // 环绕回到起点：把位置对齐到首路径点，避免用末段位置插值首段造成跳变
                m_position = m_waypoints.front().position;
            }
            const YalnPathWaypoint& a = m_waypoints[m_segment];
            const YalnPathWaypoint& b = m_waypoints[m_segment + 1];
            const float segLen = glm::length(b.position - a.position);
            const float segSpeed = a.speed > 0.0f ? a.speed : m_linearSpeed;
            if (segSpeed <= 0.0f)
            {
                break;
            }
            if (segLen < 1e-6f)
            {
                m_segmentT = 1.0f;
                m_position = b.position;
                ++m_segment;
                m_segmentT = 0.0f;
                continue;
            }
            const float distLeft = segLen * (1.0f - m_segmentT);
            if (travel < distLeft)
            {
                m_segmentT += travel / segLen;
                m_position = glm::mix(a.position, b.position, m_segmentT);
                travel = 0.0f;
            }
            else
            {
                travel -= distLeft;
                m_position = b.position;
                ++m_segment;
                m_segmentT = 0.0f;
            }
        }

        // 目标姿态 = 当前段两端路径点四元数的 SLERP；
        // 单段走完（非循环到达终点）时应定格在最后一个路径点的姿态，而非回退到倒数第二个。
        const YalnPathWaypoint& a = m_waypoints[std::min(m_segment, m_waypoints.size() - 2)];
        const YalnPathWaypoint& b = m_waypoints[std::min(m_segment + 1, m_waypoints.size() - 1)];
        const Eigen::Quaternionf desired =
            (m_segment >= m_waypoints.size() - 1)
                ? m_waypoints.back().orientation
                : slerpShortest(a.orientation, b.orientation, m_segmentT);

        if (m_angularSpeedDeg <= 0.0f)
        {
            m_orientation = desired;
        }
        else
        {
            const float cosHalf = std::clamp(std::abs(m_orientation.dot(desired)), -1.0f, 1.0f);
            const float angleDeg = 2.0f * std::acos(cosHalf) * (180.0f / glm::pi<float>());
            const float maxDeg = m_angularSpeedDeg * dt;
            const float t = (angleDeg < 1e-4f) ? 1.0f : std::min(1.0f, maxDeg / angleDeg);
            m_orientation = slerpShortest(m_orientation, desired, t);
        }
    }

    // 叠加角速度四元数（每秒旋转增量）的 dt 次幂
    if (m_angularVelocity.angularDistance(Eigen::Quaternionf::Identity()) > 1e-6f)
    {
        const Eigen::Quaternionf spin =
            Eigen::Quaternionf::Identity().slerp(std::min(dt, 1.0f), m_angularVelocity);
        m_orientation = (spin * m_orientation).normalized();
    }

    syncBase();
    return true;
}
