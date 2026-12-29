#ifndef YALN_CAMERA_PATH_H
#define YALN_CAMERA_PATH_H

#include "yalnmath.h"
#include "yalnperspectivecamera.h"

#include <cstddef>
#include <vector>

// ============================================================================
//  YalnPathWaypoint —— 路径漫游相机的单个路径点
//
//  position    : 世界空间位置
//  orientation : 相机姿态四元数（本地 +X = 视线方向，本地 +Y = 上方向，
//                +Z = 右方向；与第一人称相机完全统一，避免欧拉角万向死锁）
//  speed       : 到达下一点时的段速度覆盖（<=0 表示使用相机全局 linearSpeed）
// ============================================================================
struct YALN_CORE_EXPORT YalnPathWaypoint
{
    glm::vec3        position{ 0.0f };
    Eigen::Quaternionf orientation{ Eigen::Quaternionf::Identity() };
    float            speed = 0.0f;
};

// ============================================================================
//  YalnPathCamera —— 沿路径点漫游的相机
//
//  数据驱动：路径点由外部（Viewer 设置页 / 脚本）增删改写，相机只负责
//  按线速度推进位置、按角速度以四元数 SLERP 插值姿态，无 UI/Qt 依赖。
//
//  姿态语义统一为四元数：
//    - 路径点之间按 segmentT 做 SLERP 得到目标姿态；
//    - 当前姿态以不超过 angularSpeedDeg 的速率向目标姿态 SLERP 收敛；
//    - angularVelocityQuat 表示“每秒旋转增量”的单位四元数，可选叠加自旋
//      （Identity = 无额外自旋；通过 Identity.slerp(q, dt) 求分数次幂）。
// ============================================================================
class YALN_CORE_EXPORT YalnPathCamera : public YalnPerspectiveCamera
{
public:
    YalnPathCamera(float fov = 45.0f,
                   float aspect = 16.0f / 9.0f,
                   float nearPlane = 0.1f,
                   float farPlane = 100.0f);
    ~YalnPathCamera() override = default;

    // ---- 路径点 CRUD ----
    void addWaypoint(const YalnPathWaypoint& wp);
    bool insertWaypoint(std::size_t index, const YalnPathWaypoint& wp);
    bool removeWaypoint(std::size_t index);
    bool setWaypoint(std::size_t index, const YalnPathWaypoint& wp);
    void moveWaypoint(std::size_t from, std::size_t to);
    void clearWaypoints();
    const std::vector<YalnPathWaypoint>& waypoints() const { return m_waypoints; }
    std::size_t waypointCount() const { return m_waypoints.size(); }

    // ---- 播放控制 ----
    void setPlaying(bool playing);
    bool isPlaying() const { return m_playing; }
    void setLooping(bool loop) { m_looping = loop; }
    bool isLooping() const { return m_looping; }
    void seekToStart();

    // ---- 速度与角速度 ----
    void setLinearSpeed(float unitsPerSecond);
    float linearSpeed() const { return m_linearSpeed; }
    void setAngularSpeed(float degreesPerSecond);
    float angularSpeedDeg() const { return m_angularSpeedDeg; }

    // 每秒旋转增量四元数（Identity = 无额外自旋；自动归一化）
    void setAngularVelocityQuat(const Eigen::Quaternionf& q);
    const Eigen::Quaternionf& angularVelocityQuat() const { return m_angularVelocity; }

    // ---- 当前姿态 ----
    void setOrientation(const Eigen::Quaternionf& q) { m_orientation = q.normalized(); }
    const Eigen::Quaternionf& orientation() const { return m_orientation; }
    // 手动漫游旋转（yaw 绕世界 Z，pitch 绕本地 Y，与第一人称相机约定一致）
    void rotate(float yawDelta, float pitchDelta);
    glm::vec3 forward() const;
    glm::vec3 upVector() const;

    // 由视线方向与上方向构造姿态四元数（供设置页“捕获当前视角”使用）
    static Eigen::Quaternionf orientationFromLookAt(const glm::vec3& forward,
                                                    const glm::vec3& up);

    // 每帧推进 dt 秒；返回是否更新了姿态/位置
    bool update(float dt);

    std::size_t currentSegment() const { return m_segment; }
    float       segmentT() const       { return m_segmentT; }

    // ---- YalnCamera 接口适配 ----
    glm::mat4 getViewMatrix() override;
    void      setPosition(const glm::vec3& position) override;
    void      setTarget(const glm::vec3& target) override;
    glm::vec3 getTarget() const override { return m_position + forward(); }
    void      setUp([[maybe_unused]] const glm::vec3& up) override {}

private:
    void syncBase();  // 由 m_position/m_orientation 同步 m_target/m_up

    std::vector<YalnPathWaypoint> m_waypoints;

    float m_linearSpeed    = 10.0f;   // 世界单位 / 秒
    float m_angularSpeedDeg = 90.0f;  // 姿态 SLERP 最大角速度（度 / 秒）
    Eigen::Quaternionf m_angularVelocity{ Eigen::Quaternionf::Identity() };

    bool   m_playing = false;
    bool   m_looping = true;
    std::size_t m_segment = 0;
    float  m_segmentT = 0.0f;
    Eigen::Quaternionf m_orientation{ Eigen::Quaternionf::Identity() };
};
using YalnPathCameraPtr = std::shared_ptr<YalnPathCamera>;

#endif // YALN_CAMERA_PATH_H
