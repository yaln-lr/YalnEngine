#include "../include/qtviewer.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>

#include "yalndrawable.h"
#include "yalnfirstpersoncamera.h"
#include "yalnmesh.h"
#include "yalnmeshlibrary.h"
#include "yalnorthocamera.h"
#include "yalnorbitcamera.h"
#include "yalnscene.h"
#include "yalnvertex.h"

QtViewer::QtViewer(QWindow* parent)
    : QWindow(parent)
    , YalnView()
    , m_isMousePressed(false)
    , m_lastMouseX(0.0f)
    , m_lastMouseY(0.0f)
    , m_mouseButton(-1)
    , m_rotationSensitivity(0.005f)
    , m_panSensitivity(0.0017f)
    , m_zoomSensitivity(0.12f)
    , m_frameCount(0)
    , m_width(800)
    , m_height(600)
{
    // QWindow 是原生窗口，不参与 QWidget backing store/paintEvent。
    // 不再设置 WA_PaintOnScreen/WA_NoSystemBackground 等 QWidget 属性。
    setTitle(QStringLiteral("QtViewer"));
    registerCameras();
    m_frameTimer.start();

    // 编辑系统：核心层完全不依赖 Qt；由本类绑定场景/相机与 GPU 同步回调
    m_editSystem = std::make_unique<YalnEditSystem>();
    m_editSystem->setCallbacks(
        [this](bool gpuRebuild) { requestGpuRebuild(gpuRebuild); },
        [this]() { emit editStateChanged(); },
        [this](const std::string& msg) {
            emit editMessage(QString::fromStdString(msg));
        });
}

// ======================== 相机注册表 ========================

void QtViewer::registerCameras()
{
    constexpr float fov = 45.0f;
    constexpr float aspect = 1280.0f / 800.0f;
    constexpr float nearPlane = 0.1f;
    constexpr float farPlane = 100.0f;
    const glm::vec3 initPos(16.0f, -18.0f, 14.0f);
    const glm::vec3 initTarget(0.0f, 0.0f, 1.0f);
    const glm::vec3 worldUp(0.0f, 0.0f, 1.0f);

    auto perspective = std::make_shared<YalnPerspectiveCamera>(fov, aspect, nearPlane, farPlane);
    perspective->setPosition(initPos);
    perspective->setTarget(initTarget);
    perspective->setUp(worldUp);

    auto orbit = std::make_shared<YalnOrbitCamera>(fov, aspect, nearPlane, farPlane);
    orbit->setTarget(initTarget);
    orbit->setPosition(initPos);

    auto firstPerson = std::make_shared<YalnFirstPersonCamera>(fov, aspect, nearPlane, farPlane);
    firstPerson->setPosition(initPos);
    firstPerson->setTarget(initTarget);

    auto ortho = std::make_shared<YalnOrthoCamera>();
    // setPerspective() 按 near 平面换算正交高度，near=0.1 时视野仅 0.08 单位；
    // 这里按初始视距换算，使切换为正交相机时能看到与透视相机相当的场景范围。
    const float initDist = glm::length(initPos - initTarget);
    const float orthoHalfH = initDist * std::tan(glm::radians(fov) * 0.5f);
    ortho->setOrtho(-orthoHalfH * aspect, orthoHalfH * aspect,
                    -orthoHalfH, orthoHalfH, nearPlane, farPlane);
    ortho->setPosition(initPos);
    ortho->setTarget(initTarget);
    ortho->setUp(worldUp);

    auto path = std::make_shared<YalnPathCamera>(fov, aspect, nearPlane, farPlane);
    path->setPosition(initPos);
    path->setTarget(initTarget);

    m_cameras = {
        { "透视相机",     perspective },
        { "轨道相机",     orbit },
        { "第一人称相机", firstPerson },
        { "正交相机",     ortho },
        { "路径漫游相机", path },
    };
    m_pathCamera = path.get();
    m_activeCamera = 0;
    setCamera(perspective);
}

void QtViewer::setActiveCamera(int index)
{
    if (index < 0 || index >= static_cast<int>(m_cameras.size()) ||
        index == m_activeCamera)
    {
        return;
    }
    cancelFocusTransition();
    YalnCameraPtr old = camera();
    YalnCameraPtr next = m_cameras[static_cast<std::size_t>(index)].camera;
    if (old && old.get() == m_pathCamera && m_pathCamera->isPlaying())
    {
        setPathPlaying(false);
    }
    if (old && next)
    {
        // 姿态无缝继承：位置/观察点不变（各相机按自身语义解释）。
        // 必须先 setTarget 再 setPosition：轨道相机 setTarget 会按当前球坐标
        // 重算 position，反序会造成切换瞬间位置跳变。
        const glm::vec3 pos = old->getPosition();
        const glm::vec3 target = old->getTarget();
        next->setTarget(target);
        next->setPosition(pos);
        if (height() > 0)
        {
            next->setAspectRatio(static_cast<float>(width()) / static_cast<float>(height()));
        }
    }
    m_activeCamera = index;
    setCamera(next);
    emit cameraChanged(index);
}

void QtViewer::setPathPlaying(bool playing)
{
    if (m_pathCamera == nullptr)
    {
        return;
    }
    if (playing && m_pathCamera->waypointCount() < 2)
    {
        return;
    }
    m_pathCamera->setPlaying(playing);
    emit pathPlaybackChanged(m_pathCamera->isPlaying());
}

YalnQuat QtViewer::captureCurrentOrientation() const
{
    YalnCameraPtr cam = camera();
    if (!cam)
    {
        return YalnQuat::Identity();
    }
    if (auto* fp = dynamic_cast<YalnFirstPersonCamera*>(cam.get()))
    {
        return fp->orientation();
    }
    if (auto* path = dynamic_cast<YalnPathCamera*>(cam.get()))
    {
        return path->orientation();
    }
    // lookAt 型相机（透视/轨道/正交）：把视线方向与世界上方向转成姿态四元数
    return YalnPathCamera::orientationFromLookAt(
        cam->getTarget() - cam->getPosition(), glm::vec3(0.0f, 0.0f, 1.0f));
}

YalnPathWaypoint QtViewer::captureCurrentWaypoint() const
{
    YalnPathWaypoint wp;
    if (YalnCameraPtr cam = camera())
    {
        wp.position = cam->getPosition();
    }
    wp.orientation = captureCurrentOrientation();
    return wp;
}

int QtViewer::addWaypointFromCurrentView()
{
    if (m_pathCamera == nullptr || camera() == nullptr)
    {
        return -1;
    }
    const YalnPathWaypoint wp = captureCurrentWaypoint();
    m_pathCamera->addWaypoint(wp);
    const int index = static_cast<int>(m_pathCamera->waypointCount()) - 1;
    emit pathWaypointCaptured(index);
    return index;
}

void QtViewer::setWaypointPickMode(bool enabled)
{
    if (m_waypointPickMode == enabled)
    {
        return;
    }
    if (enabled && m_editMode) setEditMode(false);   // 编辑模式与路径点捕获互斥
    m_waypointPickMode = enabled;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
    emit waypointPickModeChanged(enabled);
}

bool QtViewer::addWaypointFromPick(int x, int y)
{
    if (m_pathCamera == nullptr)
    {
        return false;
    }
    glm::vec3 hit;
    if (!pickFocusPoint(x, y, hit))
    {
        return false;
    }
    YalnPathWaypoint wp;
    wp.position = hit;
    // 姿态取"从当前机位指向命中点"的前进方向：到达该点后视线自然沿接近方向继续，
    // 与沿途漫游方向一致，不会突然转向。
    const glm::vec3 camPos = camera() ? camera()->getPosition() : hit;
    const glm::vec3 approach = hit - camPos;
    wp.orientation = (glm::length(approach) > 1e-4f)
        ? YalnPathCamera::orientationFromLookAt(approach, glm::vec3(0.0f, 0.0f, 1.0f))
        : captureCurrentOrientation();
    m_pathCamera->addWaypoint(wp);
    emit pathWaypointCaptured(static_cast<int>(m_pathCamera->waypointCount()) - 1);
    return true;
}

bool QtViewer::isOrientationDrivenCamera() const
{
    YalnCameraPtr cam = camera();
    return dynamic_cast<YalnFirstPersonCamera*>(cam.get()) != nullptr ||
           dynamic_cast<YalnPathCamera*>(cam.get()) != nullptr;
}

bool QtViewer::isManualCameraControlBlocked() const
{
    // 路径漫游播放期间由路径点驱动相机，屏蔽手动旋转/缩放/漫游
    return m_pathCamera != nullptr &&
           camera().get() == m_pathCamera &&
           m_pathCamera->isPlaying();
}

bool QtViewer::isToolConsumingInput() const
{
    if (!m_editMode) return false;
    // 规则：工具/拾取器消费了本次事件后，相机不再消费同一事件。
    //  - 编辑模式下的左键始终归工具与拾取器（含多边形逐点落点）；
    //  - 工具处于拖拽状态时，右键/滚轮/键盘漫游也一并让位；
    //  - 多边形尚未闭合时同样独占输入，避免落点过程误触发相机。
    if (m_isMousePressed && m_mouseButton == Qt::LeftButton) return true;
    if (m_editSystem && m_editSystem->isEditing()) return true;
    if (!m_editPolygon.empty()) return true;
    return false;
}

glm::vec3 QtViewer::viewForward() const
{
    YalnCameraPtr cam = camera();
    if (!cam)
    {
        return glm::vec3(0.0f, -1.0f, 0.0f);
    }
    if (auto* fp = dynamic_cast<YalnFirstPersonCamera*>(cam.get()))
    {
        return fp->forward();
    }
    if (auto* path = dynamic_cast<YalnPathCamera*>(cam.get()))
    {
        return path->forward();
    }
    return glm::normalize(cam->getTarget() - cam->getPosition());
}

void QtViewer::cancelFocusTransition()
{
    m_focusTransition.active = false;
}

// 五次 smootherstep：起止一阶/二阶导均为 0，运镜无突兀启停
namespace
{
float smootherStep(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}
}  // namespace

void QtViewer::updateFocusTransition(float dt)
{
    FocusTransition& tr = m_focusTransition;
    if (!tr.active || !camera() || dt <= 0.0f)
    {
        return;
    }
    tr.elapsed += dt;
    const float u = smootherStep(tr.elapsed / std::max(1e-4f, tr.duration));

    if (tr.orientationDriven)
    {
        // 最短弧 SLERP：q 与 -q 等价，避免跨越 180° 时绕远路旋转
        YalnQuat endOrient = tr.endOrientation;
        if (tr.startOrientation.dot(endOrient) < 0.0f)
        {
            endOrient.coeffs() = -endOrient.coeffs();
        }
        const YalnQuat orient = tr.startOrientation.slerp(u, endOrient);
        if (auto* fp = dynamic_cast<YalnFirstPersonCamera*>(camera().get()))
        {
            fp->setOrientation(orient);
        }
        else if (auto* path = dynamic_cast<YalnPathCamera*>(camera().get()))
        {
            path->setOrientation(orient);
        }
        camera()->setPosition(glm::mix(tr.startPos, tr.endPos, u));
        m_freeCamDistance = std::max(1e-4f,
            glm::mix(tr.startFreeDist, tr.endFreeDist, u));
    }
    else
    {
        camera()->setPosition(glm::mix(tr.startPos, tr.endPos, u));
        camera()->setTarget(glm::mix(tr.startTarget, tr.endTarget, u));
    }

    if (tr.elapsed >= tr.duration)
    {
        tr.active = false;
    }
}

void QtViewer::setFarRenderEnabled(bool enabled)
{
    YalnView::setFarRenderEnabled(enabled);
}

void QtViewer::setFarRenderDistance(float distance)
{
    YalnView::setFarRenderDistance(distance);
}

QtViewer::~QtViewer()
{
    // 停止渲染定时器
    if (m_renderTimer) {
        m_renderTimer->stop();
        delete m_renderTimer;
        m_renderTimer = nullptr;
    }
}

// 平台层职责：只负责创建表面并交给 YalnSurface，其余交给 YalnView 编排
bool QtViewer::createSurface()
{
#ifdef _WIN32
    vk::Win32SurfaceCreateInfoKHR createInfo(
        vk::Win32SurfaceCreateFlagsKHR{},  // flags
        GetModuleHandle(nullptr),          // hinstance
        (HWND)winId()                      // hwnd
    );

    try {
        auto vulkanSurface = YalnView::vulkanInstance().handle().createWin32SurfaceKHR(createInfo);
        YalnView::surface().set(std::move(vulkanSurface));
        return true;
    }
    catch (const vk::SystemError& e) {
        std::cerr << "Failed to create Win32 surface: " << e.what() << std::endl;
        return false;
    }

#elif defined(__linux__)
    std::cerr << "Linux XCB surface creation not implemented" << std::endl;
    return false;

#elif defined(__APPLE__)
    vk::MacOSSurfaceCreateInfoMVK createInfo(
        vk::MacOSSurfaceCreateFlagsMVK{},
        (void*)winId()
    );

    try {
        auto vulkanSurface = YalnView::vulkanInstance().handle().createMacOSSurfaceMVK(createInfo);
        YalnView::surface().set(std::move(vulkanSurface));
        return true;
    }
    catch (const vk::SystemError& e) {
        std::cerr << "Failed to create macOS surface: " << e.what() << std::endl;
        return false;
    }

#else
    std::cerr << "Unsupported platform for surface creation" << std::endl;
    return false;
#endif
}

bool QtViewer::initialize(std::string_view appName)
{
    // QWindow 可能还没有创建原生窗口；winId() 会按需创建 HWND，
    // 保证 YalnView::createSurface() 能拿到有效的 Win32 句柄。
    (void)winId();

    // 调用基类初始化（内部按顺序驱动各子系统）
    if (!initVulkan(appName)) {
        emit vulkanInitialized(false);
        return false;
    }

    // 更新窗口尺寸
    QSize size = this->size();
    m_width = size.width() > 0 ? size.width() : 800;
    m_height = size.height() > 0 ? size.height() : 600;

    emit vulkanInitialized(true);
    return true;
}

void QtViewer::startRenderLoop()
{
    if (!m_renderTimer) {
        m_renderTimer = new QTimer(this);
        connect(m_renderTimer, &QTimer::timeout, this, &QtViewer::onFrameTimeout);
    }
    m_renderTimer->start(16); // ~60 FPS
}

void QtViewer::flushPendingResize()
{
    if (!m_pendingResize || !isInitialized()) {
        return;
    }
    m_pendingResize = false;

    if (m_width == 0 || m_height == 0) {
        return;
    }

    // 重建失败（0x0、拖拽中 surface 暂时无效等）时保持 pending，
    // 下一帧/下一次 expose 再试，避免永久停在 NotReady。
    if (!recreateSwapChain()) {
        m_pendingResize = true;
    }
}

void QtViewer::onFrameTimeout()
{
    flushPendingResize();

    // 路径相机推进 + 动态近远裁剪面（每帧，独立于场景渲染）
    const qint64 now = m_frameTimer.elapsed();
    const float dt = m_lastFrameTime > 0
        ? std::min(0.1f, static_cast<float>(now - m_lastFrameTime) / 1000.0f)
        : 0.0f;
    m_lastFrameTime = now;
    updateFrameCamera(dt);
    if (m_editSystem) bindEditSystem();

    // 绘制帧
    drawFrame();
    m_frameCount++;

    emit frameRendered(m_frameCount);
}

void QtViewer::exposeEvent(QExposeEvent* event)
{
    QWindow::exposeEvent(event);

    // 窗口重新暴露（resize/遮挡恢复）时补一帧，避免短暂露出系统背景。
    if (!isExposed() || !isInitialized() || m_width == 0 || m_height == 0) {
        return;
    }

    flushPendingResize();
    drawFrame();
}

void QtViewer::resizeEvent(QResizeEvent* event)
{
    QWindow::resizeEvent(event);

    // 更新尺寸
    QSize size = event->size();
    m_width = size.width();
    m_height = size.height();

    if (!isInitialized()) {
        return;
    }

    // 相机宽高比立即跟随（纯 CPU 侧），拖拽过程中透视保持正确
    if (camera() && m_width > 0 && m_height > 0) {
        camera()->setAspectRatio(static_cast<float>(m_width) / static_cast<float>(m_height));
    }

    // 尺寸无效（最小化/拖出屏幕）时跳过，恢复尺寸的 resizeEvent 会再次触发
    if (m_width == 0 || m_height == 0) {
        return;
    }

    // 不在 resizeEvent 里同步重建交换链：拖拽时 WM_SIZE 可能很密集，
    // 每次都 waitIdle + 销毁/创建会产生多个无交换链窗口期。
    // 合并到下一帧/下一次 expose，只重建一次，并在重建后立即 present。
    m_pendingResize = true;
}

bool QtViewer::event(QEvent* event)
{
    // 不覆写快捷键：viewer 有焦点时 keyPressEvent 会 accept 按键，
    // 若默认接受 ShortcutOverride，Ctrl+L 等菜单快捷键将永远无法触发。
    // 忽略该事件让 QShortcutMap 优先处理，未匹配的按键再走 keyPressEvent。
    if (event->type() == QEvent::ShortcutOverride)
    {
        event->ignore();
        return true;
    }
    return QWindow::event(event);
}

void QtViewer::keyPressEvent(QKeyEvent* event)
{
    // Esc：直接通知主窗口退出。
    // 不能依赖 QShortcut：本类 keyPressEvent 会 accept 事件，阻止其向父窗口传播。
    if (event->key() == Qt::Key_Escape)
    {
        if (m_editMode && (m_editSystem && (m_editSystem->isEditing() ||
                                            !m_editPolygon.empty())))
        {
            cancelEditInteraction();
        }
        else
        {
            emit escapePressed();
        }
        event->accept();
        return;
    }

    // ---- 模型编辑快捷键（编辑模式或全局撤销）----
    if (m_editMode)
    {
        if (event->key() == Qt::Key_F2) { setEditMode(false); event->accept(); return; }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        {
            finishEditPolygon(); event->accept(); return;
        }
        if (event->key() == Qt::Key_Z && event->modifiers().testFlag(Qt::ControlModifier))
        {
            if (event->modifiers().testFlag(Qt::ShiftModifier)) redoEdit();
            else undoEdit();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Y && event->modifiers().testFlag(Qt::ControlModifier))
        {
            redoEdit(); event->accept(); return;
        }
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
        {
            deleteEditSelection(); event->accept(); return;
        }
        if (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9)
        {
            setEditToolByIndex(event->key() - Qt::Key_1);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_X) { setEditAxisConstraint(YalnEditAxis::X); event->accept(); return; }
        if (event->key() == Qt::Key_Y) { setEditAxisConstraint(YalnEditAxis::Y); event->accept(); return; }
        if (event->key() == Qt::Key_Z) { setEditAxisConstraint(YalnEditAxis::Z); event->accept(); return; }
    }
    else if (event->key() == Qt::Key_F2)
    {
        setEditMode(true); event->accept(); return;
    }

    // K：无需打开设置面板，直接把当前相机位置 + 四元数姿态捕获为路径点
    if (event->key() == Qt::Key_K)
    {
        addWaypointFromCurrentView();
        event->accept();
        return;
    }

    // P：切换"点选模型表面捕获路径点"模式
    if (event->key() == Qt::Key_P)
    {
        setWaypointPickMode(!m_waypointPickMode);
        event->accept();
        return;
    }

    // 工具已消费本次按键时，相机不再消费（编辑快捷键已在前面处理）
    if (isToolConsumingInput())
    {
        event->accept();
        return;
    }
    cancelFocusTransition();
    handleKeyInput(event->key(), true);
    event->accept();
}

void QtViewer::keyReleaseEvent(QKeyEvent* event)
{
    if (m_editMode)
    {
        const YalnEditAxis keyAxis =
            event->key() == Qt::Key_X ? YalnEditAxis::X :
            event->key() == Qt::Key_Y ? YalnEditAxis::Y :
            event->key() == Qt::Key_Z ? YalnEditAxis::Z : YalnEditAxis::None;
        if (keyAxis != YalnEditAxis::None && m_editAxis == keyAxis)
            setEditAxisConstraint(YalnEditAxis::None);
    }
    handleKeyInput(event->key(), false);
    event->accept();
}

void QtViewer::handleKeyInput(int key, bool pressed)
{
    if (!pressed || !camera() || isManualCameraControlBlocked() ||
        isToolConsumingInput()) return;

    if (key == Qt::Key_R)
    {
        resetTransform();
        return;
    }

    glm::vec3 pos = camera()->getPosition();
    const glm::vec3 target = camera()->getTarget();
    const glm::vec3 forward = viewForward();
    const bool freeCam = isOrientationDrivenCamera();
    // 键盘移动步长与交互尺度等比缩放：
    // lookAt 相机取视距，朝向驱动相机取场景尺度自适应距离（其 |target-pos| 恒为 1）。
    const float moveSpeed = (freeCam ? m_freeCamDistance
                                     : glm::length(target - pos)) * 0.007f;
    const glm::vec3 worldUp(0.0f, 0.0f, 1.0f);
    glm::vec3 right = glm::cross(forward, worldUp);
    if (glm::length(right) < 1e-4f)
    {
        right = glm::vec3(0.0f, 1.0f, 0.0f);
    }
    right = glm::normalize(right);

    switch (key) {
        case Qt::Key_W:
            pos += freeCam ? forward : glm::vec3(0.0f, -moveSpeed, 0.0f);
            break;
        case Qt::Key_S:
            pos += freeCam ? -forward : glm::vec3(0.0f, moveSpeed, 0.0f);
            break;
        case Qt::Key_A:
            pos += freeCam ? -right : glm::vec3(-moveSpeed, 0.0f, 0.0f);
            break;
        case Qt::Key_D:
            pos += freeCam ? right : glm::vec3(moveSpeed, 0.0f, 0.0f);
            break;
        case Qt::Key_Q:
            pos.z -= moveSpeed;
            break;
        case Qt::Key_E:
            pos.z += moveSpeed;
            break;

        // +/-：沿视线等比推进/后退
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            pos += forward * moveSpeed * 2.5f;
            break;
        case Qt::Key_Minus:
            pos -= forward * moveSpeed * 2.5f;
            break;

        default:
            return;
    }

    camera()->setPosition(pos);
    if (!freeCam)
    {
        camera()->setTarget(target);
    }
}

void QtViewer::setSplitDragging(bool enabled, float ratio)
{
    m_splitDraggingEnabled = enabled;
    m_splitRatio = std::max(0.02f, std::min(0.98f, ratio));
    if (!enabled)
    {
        m_draggingSplit = false;
    }
}

void QtViewer::mousePressEvent(QMouseEvent* event)
{
    // 嵌入式 QWindow 需要主动获取焦点，键盘事件才会继续进入本类。
    requestActivate();

    // 分屏竖线优先：在竖线附近按下左键视为拖线，不触发相机旋转
    if (m_splitDraggingEnabled && event->button() == Qt::LeftButton &&
        width() > 0)
    {
        const float x = static_cast<float>(event->position().x());
        const float lineX = m_splitRatio * static_cast<float>(width());
        if (std::abs(x - lineX) <= 20.0f)
        {
            m_draggingSplit = true;
            m_isMousePressed = false;
            event->accept();
            return;
        }
    }

    // 工具正在消费输入时，其它按键也不启动相机操作
    if (isToolConsumingInput())
    {
        event->accept();
        return;
    }

    cancelFocusTransition();
    m_isMousePressed = true;
    m_mouseButton = event->button();
    m_lastMouseX = static_cast<float>(event->position().x());
    m_lastMouseY = static_cast<float>(event->position().y());
    m_pressX = m_lastMouseX;
    m_pressY = m_lastMouseY;

    // 编辑模式：左键交给拾取/工具系统；右键/中键仍可自由操作相机
    if (m_editMode && event->button() == Qt::LeftButton &&
        !isManualCameraControlBlocked())
    {
        beginEditInteraction(event);
        event->accept();
        return;
    }
    event->accept();
}

void QtViewer::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_draggingSplit)
    {
        m_draggingSplit = false;
        event->accept();
        return;
    }
    // 编辑模式：左键释放结束工具交互（多边形由落点/闭合流程处理）
    if (m_editMode && m_isMousePressed && m_mouseButton == Qt::LeftButton)
    {
        if (m_editPickerShape != YalnPickShape::Polygon)
            endEditInteraction(event);
        m_isMousePressed = false;
        m_mouseButton = -1;
        event->accept();
        return;
    }
    // 工具仍在拖拽时，释放其它按键也不触发相机逻辑
    if (isToolConsumingInput())
    {
        event->accept();
        return;
    }
    // 点选捕获模式：左键短按（非拖拽）视为点选模型表面生成路径点
    if (m_waypointPickMode && m_isMousePressed &&
        m_mouseButton == Qt::LeftButton && !isManualCameraControlBlocked())
    {
        const float dx = static_cast<float>(event->position().x()) - m_pressX;
        const float dy = static_cast<float>(event->position().y()) - m_pressY;
        if (dx * dx + dy * dy <= 16.0f)
        {
            addWaypointFromPick(static_cast<int>(event->position().x()),
                                static_cast<int>(event->position().y()));
        }
    }
    m_isMousePressed = false;
    m_mouseButton = -1;
    event->accept();
}

void QtViewer::mouseMoveEvent(QMouseEvent* event)
{
    if (m_draggingSplit)
    {
        if (width() > 0)
        {
            const float r = std::max(0.02f,
                std::min(0.98f, static_cast<float>(event->position().x()) /
                                static_cast<float>(width())));
            if (std::abs(r - m_splitRatio) > 1e-4f)
            {
                m_splitRatio = r;
                emit splitRatioChanged(r);
            }
        }
        event->accept();
        return;
    }

    if (m_editMode && m_isMousePressed && m_mouseButton == Qt::LeftButton)
    {
        if (m_editPickerShape != YalnPickShape::Polygon)
            dragEditInteraction(event);
        m_lastMouseX = static_cast<float>(event->position().x());
        m_lastMouseY = static_cast<float>(event->position().y());
        event->accept();
        return;
    }
    // 工具拖拽期间，鼠标移动绝不传给相机
    if (isToolConsumingInput())
    {
        event->accept();
        return;
    }

    if (!m_isMousePressed || !camera() || isManualCameraControlBlocked()) return;

    float currentX = static_cast<float>(event->position().x());
    float currentY = static_cast<float>(event->position().y());
    float deltaX = currentX - m_lastMouseX;
    float deltaY = currentY - m_lastMouseY;

    glm::vec3 pos = camera()->getPosition();
    glm::vec3 target = camera()->getTarget();

    if (isOrientationDrivenCamera())
    {
        // 四元数朝向相机（路径/第一人称）：非播放时按自由飞行方式旋转/平移
        if (m_mouseButton == Qt::LeftButton)
        {
            const float yawDelta = -deltaX * m_rotationSensitivity;
            const float pitchDelta = -deltaY * m_rotationSensitivity;
            if (auto* fp = dynamic_cast<YalnFirstPersonCamera*>(camera().get()))
            {
                fp->rotate(yawDelta, pitchDelta);
            }
            else if (auto* path = dynamic_cast<YalnPathCamera*>(camera().get()))
            {
                path->rotate(yawDelta, pitchDelta);
            }
        }
        else if (m_mouseButton == Qt::RightButton)
        {
            const glm::vec3 forward = viewForward();
            glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 0.0f, 1.0f));
            if (glm::length(right) < 1e-4f) right = glm::vec3(0.0f, 1.0f, 0.0f);
            right = glm::normalize(right);
            const glm::vec3 up = glm::normalize(glm::cross(right, forward));
            const float panUnit = m_freeCamDistance * m_panSensitivity;
            pos += (-right * deltaX + up * deltaY) * panUnit;
            camera()->setPosition(pos);
        }
        m_lastMouseX = currentX;
        m_lastMouseY = currentY;
        event->accept();
        return;
    }

    if (m_mouseButton == Qt::LeftButton) {
        // 左键：旋转相机视角（绕目标点轨道运动，球坐标以竖直轴 Z 为极轴）
        float pitch = deltaY * m_rotationSensitivity;
        float yaw = deltaX * m_rotationSensitivity;

        glm::vec3 offset = pos - target;
        float radius = glm::length(offset);
        if (radius < 1e-9f) return;

        // 方位角绕 Z（水平面内），极角自 +Z 轴量起
        float phi   = glm::atan(offset.y, offset.x) + yaw;
        float theta = glm::acos(glm::clamp(offset.z / radius, -1.0f, 1.0f)) - pitch;

        // 极角限幅：避免视线与竖直轴重合导致 lookAt 退化（标准轨道保护，非万向死锁）
        theta = glm::clamp(theta, 0.1f, glm::pi<float>() - 0.1f);

        offset.x = radius * glm::sin(theta) * glm::cos(phi);
        offset.y = radius * glm::sin(theta) * glm::sin(phi);
        offset.z = radius * glm::cos(theta);

        pos = target + offset;
        camera()->setPosition(pos);

    } else if (m_mouseButton == Qt::RightButton) {
        // 右键：平移相机（沿视平面移动，参考 up 为世界竖直轴 Z）
        glm::vec3 forward = glm::normalize(target - pos);
        glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 0.0f, 1.0f));
        if (glm::length(right) < 1e-4f) {
            right = glm::vec3(0.0f, 1.0f, 0.0f);   // 视线近竖直时兜底
        }
        right = glm::normalize(right);
        glm::vec3 up = glm::cross(right, forward);

        const auto* orthoCam = dynamic_cast<YalnOrthoCamera*>(camera().get());
        // 正交相机按视口世界高度换算每像素步长，与透视相机屏幕手感一致；
        // 透视/轨道相机按视距等比缩放，与模型尺度无关。
        const float panUnit = (orthoCam != nullptr && height() > 0)
            ? (orthoCam->getTop() - orthoCam->getBottom()) /
              static_cast<float>(height()) * 1.5f
            : glm::length(pos - target) * m_panSensitivity;
        pos -= right * deltaX * panUnit;
        pos += up * deltaY * panUnit;
        target -= right * deltaX * panUnit;
        target += up * deltaY * panUnit;

        // 必须先 setTarget 再 setPosition：YalnOrbitCamera::setTarget 会按当前
        // 球坐标重算 position，若先 setPosition 再 setTarget 会造成平移量翻倍。
        camera()->setTarget(target);
        camera()->setPosition(pos);
    }

    m_lastMouseX = currentX;
    m_lastMouseY = currentY;
    event->accept();
}

void QtViewer::wheelEvent(QWheelEvent* event)
{
    if (!camera() || isManualCameraControlBlocked() || isToolConsumingInput()) {
        event->accept();
        return;
    }
    cancelFocusTransition();

    const float delta = static_cast<float>(event->angleDelta().y());
    const float steps = delta / 120.0f;
    const float factor = std::pow(1.0f - m_zoomSensitivity, steps);
    const float aspect = (width() > 0 && height() > 0)
        ? static_cast<float>(width()) / static_cast<float>(height())
        : 16.0f / 9.0f;

    if (isOrientationDrivenCamera())
    {
        // 朝向驱动相机没有固定旋转中心：滚轮沿视线前后推进（飞行缩放），
        // 步长按当前交互距离等比缩放（贴近表面时步长自动变细，与透视相机一致）。
        const float step = m_freeCamDistance * (1.0f - factor);
        camera()->setPosition(camera()->getPosition() + viewForward() * step);
        m_freeCamDistance = std::max(1e-4f, m_freeCamDistance * factor);
        event->accept();
        return;
    }

    if (auto* ortho = dynamic_cast<YalnOrthoCamera*>(camera().get()))
    {
        // 正交投影的画面大小与机位距离无关，滚轮必须缩放正交视口范围
        const float halfH = (ortho->getTop() - ortho->getBottom()) * 0.5f;
        const float newHalfH = std::max(halfH * factor, 1e-4f);
        ortho->setOrtho(-newHalfH * aspect, newHalfH * aspect,
                        -newHalfH, newHalfH, ortho->getNear(), ortho->getFar());
        event->accept();
        return;
    }

    // 滚轮缩放：按当前视距等比推拉（乘性缩放），与模型尺度无关。
    // 标准一格 delta=120 拉近 m_zoomSensitivity(12%)；触控板小增量按同一比例平滑生效。
    // 此前为固定世界步长 delta*0.002，村庄(~10 单位)尚可，而城市模型(~400 单位)
    // 每格仅移动 0.24 单位，需滚数千格才见变化，表现为"缩放很慢"。
    const glm::vec3 pos = camera()->getPosition();
    const glm::vec3 target = camera()->getTarget();
    const glm::vec3 offset = pos - target;
    const float dist = glm::length(offset);
    if (dist < 1e-9f)
    {
        event->accept();
        return;
    }

    // 无限放大：不再设最小距离下限（仅防浮点下溢到 0），
    // 近裁剪面由 updateClipPlanes() 按视距动态收缩，贴近表面也不会被裁掉。
    // 缩小也没有上限，超过远距阈值时 YalnView 会跳过场景渲染（只清屏）。
    const float newDist = glm::max(dist * factor, std::numeric_limits<float>::min());
    camera()->setPosition(target + offset * (newDist / dist));

    event->accept();
}

void QtViewer::resetTransform()
{
    cancelFocusTransition();
    if (camera()) {
        if (camera().get() == m_pathCamera && m_pathCamera->isPlaying())
        {
            setPathPlaying(false);
        }
        camera()->setPosition(glm::vec3(2.0f, 2.0f, 2.0f));
        camera()->setTarget(glm::vec3(0.0f, 0.0f, 0.0f));
    }
}

// ======================== 每帧相机更新 ========================

void QtViewer::updateFrameCamera(float dt)
{
    if (!camera())
    {
        return;
    }
    if (m_focusTransition.active)
    {
        updateFocusTransition(dt);
    }
    else if (camera().get() == m_pathCamera && m_pathCamera->isPlaying() && dt > 0.0f)
    {
        m_pathCamera->update(dt);
        if (!m_pathCamera->isPlaying())
        {
            emit pathPlaybackChanged(false);
        }
    }
    updateClipPlanes();
}

void QtViewer::updateClipPlanes()
{
    if (!camera() || width() <= 0 || height() <= 0)
    {
        return;
    }
    const float aspect = static_cast<float>(width()) / static_cast<float>(height());

    // 远裁剪面随场景包围球与相机距离自适应，保证无限缩小/放大都不被裁掉
    glm::vec3 bMin(0.0f), bMax(0.0f);
    glm::vec3 center(0.0f);
    float radius = 10.0f;
    if (scene()->worldBounds(bMin, bMax))
    {
        center = (bMin + bMax) * 0.5f;
        radius = std::max(1.0f, glm::length(bMax - bMin) * 0.5f);
    }
    // 朝向驱动相机没有固定旋转中心（|target - pos| 恒为 1），
    // 用与场景尺度自适应、且随滚轮等比缩放的交互距离替代；
    // 仅在场景尺度明显变化时重置，保证缩放过程中步长连续平滑。
    if (m_freeCamDistance <= 0.0f ||
        std::abs(radius - m_freeCamBaseRadius) > m_freeCamBaseRadius * 0.5f)
    {
        m_freeCamBaseRadius = radius;
        m_freeCamDistance = std::max(2.0f, radius * 0.6f);
    }
    const bool freeCam = isOrientationDrivenCamera();
    const float rawDist = glm::length(camera()->getPosition() - camera()->getTarget());
    // 透视/轨道/正交用真实视距；第一人称/路径用有效交互距离做近裁剪比例，
    // 避免恒定极小的 near 导致深度精度不足、旋转时表面闪烁
    const float dist = freeCam ? m_freeCamDistance : rawDist;
    const float centerDist = glm::length(camera()->getPosition() - center);
    const float farPlane = std::max(100.0f, centerDist + radius * 3.0f + dist);

    if (auto* ortho = dynamic_cast<YalnOrthoCamera*>(camera().get()))
    {
        const float halfH = (ortho->getTop() - ortho->getBottom()) * 0.5f;
        // 正交投影 z ∈ [0,1]，near 按 far 等比取值以获得稳定的深度精度
        const float nearPlane = std::max(0.01f, farPlane * 0.001f);
        ortho->setOrtho(-halfH * aspect, halfH * aspect, -halfH, halfH, nearPlane, farPlane);
        return;
    }
    // 近裁剪面随视距等比收缩：越靠近目标 near 越小，实现"无限放大"
    const float nearPlane = std::clamp(dist * 0.0005f, 1e-6f, 0.1f);
    camera()->setPerspective(45.0f, aspect, nearPlane, farPlane);
}

// ======================== 双击拾取 / 设置旋转中心 ========================

namespace
{
bool rayAabb(const glm::vec3& ro, const glm::vec3& rd,
             const glm::vec3& bmin, const glm::vec3& bmax, float& tEnter)
{
    float tmin = 0.0f;
    float tmax = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i)
    {
        if (std::abs(rd[i]) < 1e-9f)
        {
            if (ro[i] < bmin[i] || ro[i] > bmax[i])
            {
                return false;
            }
        }
        else
        {
            float t1 = (bmin[i] - ro[i]) / rd[i];
            float t2 = (bmax[i] - ro[i]) / rd[i];
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    tEnter = tmin;
    return true;
}

bool rayTriangle(const glm::vec3& ro, const glm::vec3& rd,
                 const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                 float& tHit)
{
    const glm::vec3 e1 = b - a;
    const glm::vec3 e2 = c - a;
    const glm::vec3 p = glm::cross(rd, e2);
    const float det = glm::dot(e1, p);
    if (std::abs(det) < 1e-9f) return false;
    const float invDet = 1.0f / det;
    const glm::vec3 tv = ro - a;
    const float u = glm::dot(tv, p) * invDet;
    if (u < 0.0f || u > 1.0f) return false;
    const glm::vec3 q = glm::cross(tv, e1);
    const float v = glm::dot(rd, q) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;
    const float t = glm::dot(e2, q) * invDet;
    if (t <= 1e-6f) return false;
    tHit = t;
    return true;
}
}  // namespace

bool QtViewer::rayFromScreen(int x, int y, glm::vec3& origin, glm::vec3& dir) const
{
    if (!camera() || width() <= 0 || height() <= 0)
    {
        return false;
    }
    const float nx = 2.0f * static_cast<float>(x) / static_cast<float>(width()) - 1.0f;
    const float ny = 2.0f * static_cast<float>(y) / static_cast<float>(height()) - 1.0f;
    const glm::mat4 inv = glm::inverse(
        const_cast<YalnCamera*>(camera().get())->getMatrix());
    const glm::vec4 p0 = inv * glm::vec4(nx, ny, 0.0f, 1.0f);
    const glm::vec4 p1 = inv * glm::vec4(nx, ny, 1.0f, 1.0f);
    if (std::abs(p0.w) < 1e-9f || std::abs(p1.w) < 1e-9f)
    {
        return false;
    }
    const glm::vec3 a = glm::vec3(p0) / p0.w;
    const glm::vec3 b = glm::vec3(p1) / p1.w;
    if (glm::length(b - a) < 1e-9f)
    {
        return false;
    }
    origin = camera()->getPosition();
    dir = glm::normalize(b - a);
    return true;
}

bool QtViewer::pickFocusPoint(int x, int y, glm::vec3& outPoint)
{
    glm::vec3 ro, rd;
    if (!rayFromScreen(x, y, ro, rd))
    {
        return false;
    }

    float bestT = std::numeric_limits<float>::max();
    glm::vec3 bestPoint(0.0f);
    bool found = false;

    for (const auto& inst : scene()->instances())
    {
        if (!inst.drawable || !inst.drawable->mesh())
        {
            continue;
        }
        const YalnMesh* mesh = inst.drawable->mesh();
        glm::vec3 localMin, localMax;
        if (!mesh->getLocalBounds(localMin, localMax))
        {
            continue;
        }
        std::array<glm::vec3, 8> corners;
        glm::vec3 wMin(std::numeric_limits<float>::max());
        glm::vec3 wMax(std::numeric_limits<float>::lowest());
        for (int c = 0; c < 8; ++c)
        {
            const glm::vec3 corner(
                (c & 1) ? localMax.x : localMin.x,
                (c & 2) ? localMax.y : localMin.y,
                (c & 4) ? localMax.z : localMin.z);
            corners[static_cast<std::size_t>(c)] =
                glm::vec3(inst.world * glm::vec4(corner, 1.0f));
            wMin = glm::min(wMin, corners[static_cast<std::size_t>(c)]);
            wMax = glm::max(wMax, corners[static_cast<std::size_t>(c)]);
        }
        float aabbT = 0.0f;
        if (!rayAabb(ro, rd, wMin, wMax, aabbT) || aabbT >= bestT)
        {
            continue;
        }

        // 精确三角形拾取：按顶点布局的 Position 语义读取字节，兼容任意网格格式
        const YalnVertexView vv = mesh->vertexView();
        const YalnVertexElement* posElem =
            mesh->getVertexLayout().find(YalnVertexSemantic::Position);
        const auto& indices = mesh->getIndices();
        if (posElem && posElem->format == vk::Format::eR32G32B32Sfloat &&
            !vv.empty() && vv.stride >= posElem->offset + 3 * sizeof(float))
        {
            const auto readPos = [&](std::size_t idx) -> glm::vec3
            {
                const auto* p = reinterpret_cast<const float*>(
                    vv.data + idx * vv.stride + posElem->offset);
                return glm::vec3(inst.world * glm::vec4(p[0], p[1], p[2], 1.0f));
            };
            const std::size_t triCount = indices.empty()
                ? vv.count / 3
                : indices.size() / 3;
            for (std::size_t t = 0; t < triCount; ++t)
            {
                const std::size_t i0 = indices.empty() ? 3 * t : indices[3 * t];
                const std::size_t i1 = indices.empty() ? 3 * t + 1 : indices[3 * t + 1];
                const std::size_t i2 = indices.empty() ? 3 * t + 2 : indices[3 * t + 2];
                if (i0 >= vv.count || i1 >= vv.count || i2 >= vv.count) continue;
                float hitT = 0.0f;
                if (rayTriangle(ro, rd, readPos(i0), readPos(i1), readPos(i2), hitT) &&
                    hitT < bestT)
                {
                    bestT = hitT;
                    bestPoint = ro + rd * hitT;
                    found = true;
                }
            }
        }
        else
        {
            // 无 CPU 顶点数据可用时退化为包围盒入射点
            bestT = aabbT;
            bestPoint = ro + rd * aabbT;
            found = true;
        }
    }
    if (found)
    {
        outPoint = bestPoint;
    }
    return found;
}

void QtViewer::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (m_editMode)
    {
        if (m_editPickerShape == YalnPickShape::Polygon) finishEditPolygon();
        event->accept();
        return;
    }
    if (!m_doubleClickFocus || !camera())
    {
        event->accept();
        return;
    }
    glm::vec3 hit;
    if (pickFocusPoint(static_cast<int>(event->position().x()),
                       static_cast<int>(event->position().y()), hit))
    {
        // 平滑运镜到新视点：不瞬间跳变，用五次 smootherstep 缓入缓出，
        // 任意用户操作（按键/鼠标/滚轮）都会立即打断过渡夺回控制权。
        FocusTransition& tr = m_focusTransition;
        tr.active = true;
        tr.elapsed = 0.0f;
        tr.startPos = camera()->getPosition();
        tr.startTarget = camera()->getTarget();
        tr.orientationDriven = isOrientationDrivenCamera();
        const glm::vec3 worldUp(0.0f, 0.0f, 1.0f);

        if (tr.orientationDriven)
        {
            if (auto* fp = dynamic_cast<YalnFirstPersonCamera*>(camera().get()))
            {
                tr.startOrientation = fp->orientation();
            }
            else if (auto* path = dynamic_cast<YalnPathCamera*>(camera().get()))
            {
                tr.startOrientation = path->orientation();
            }
            const glm::vec3 toHit = hit - tr.startPos;
            const float d = glm::length(toHit);
            tr.endOrientation = (d > 1e-4f)
                ? YalnPathCamera::orientationFromLookAt(toHit, worldUp)
                : tr.startOrientation;
            // 同时轻微向命中点推进，形成电影感推进效果（限制幅度避免穿模）
            const float advance = std::min(d * 0.15f, m_freeCamDistance * 0.25f);
            tr.endPos = tr.startPos + (d > 1e-4f ? toHit / d * advance : glm::vec3(0.0f));
            tr.endTarget = tr.endPos + toGlm(tr.endOrientation * Eigen::Vector3f::UnitX());
            tr.startFreeDist = m_freeCamDistance;
            tr.endFreeDist = std::max(1e-4f, m_freeCamDistance - advance);
        }
        else
        {
            // lookAt 相机：位置与目标点同量偏移，保持视线方向/视距不变，
            // 仅把旋转中心（视点）平滑移到命中表面
            tr.endTarget = hit;
            tr.endPos = tr.startPos + (hit - tr.startTarget);
        }

        const float travel = glm::length(tr.endPos - tr.startPos) +
                             glm::length(tr.endTarget - tr.startTarget) +
                             (tr.orientationDriven
                                  ? 2.0f * tr.startOrientation.angularDistance(tr.endOrientation)
                                        * m_freeCamDistance
                                  : 0.0f);
        tr.duration = std::clamp(0.65f + travel * 0.0025f, 0.65f, 2.0f);

        emit focusPointPicked(hit.x, hit.y, hit.z);
    }
    event->accept();
}

// ======================== 模型编辑系统接入 ========================

void QtViewer::bindEditSystem()
{
    if (!m_editSystem) return;
    m_editSystem->bind(scene(), camera().get(), meshLibrary(),
                       { static_cast<int>(width()), static_cast<int>(height()) });
    m_editSystem->setPickerShape(m_editPickerShape);
    m_editSystem->setTargetMask(m_editTargetMask);
    m_editSystem->setSnapStep(m_editSnapStep);
    m_editSystem->setAxisConstraint(m_editAxis);
}

void QtViewer::requestGpuRebuild(bool gpuRebuild)
{
    if (!gpuRebuild || !isInitialized()) return;
    // 拖拽顶点时按时间节流，避免每个 mouseMove 全量重传所有网格缓冲
    const qint64 now = m_frameTimer.elapsed();
    if (m_editSystem && m_editSystem->isEditing() && now - m_lastGpuRebuildMs < 45) return;
    m_lastGpuRebuildMs = now;
    rebuildScene();
}

YalnPickQuery QtViewer::makeEditPickQuery() const
{
    YalnPickQuery q;
    q.region.shape = m_editPickerShape;
    q.targetMask = m_editTargetMask;
    q.camera = camera().get();
    q.viewport = { static_cast<int>(width()), static_cast<int>(height()) };
    q.scene = scene().get();
    return q;
}

YalnEditInput QtViewer::makeEditInput(float x, float y, Qt::KeyboardModifiers mods) const
{
    YalnEditInput in;
    in.shape = m_editPickerShape;
    in.startPx = m_editDragStart;
    in.currentPx = { x, y };
    in.deltaPx = { x - m_editDragStart.x, y - m_editDragStart.y };
    in.targetMask = m_editTargetMask;
    in.shift = mods.testFlag(Qt::ShiftModifier);
    in.ctrl = mods.testFlag(Qt::ControlModifier);
    in.alt = mods.testFlag(Qt::AltModifier);
    in.axisConstraint = m_editAxis;
    in.snapStep = m_editSnapStep;
    rayFromScreen(static_cast<int>(x), static_cast<int>(y), in.rayOrigin, in.rayDir);
    return in;
}

void QtViewer::setEditMode(bool enabled)
{
    if (m_editMode == enabled) return;
    m_editMode = enabled;
    if (enabled)
    {
        if (m_waypointPickMode) setWaypointPickMode(false);
        setCursor(Qt::CrossCursor);
        cancelFocusTransition();
        m_editPolygon.clear();
    }
    else
    {
        cancelEditInteraction();
        setCursor(Qt::ArrowCursor);
    }
    emit editModeChanged(enabled);
    emit editStateChanged();
}

bool QtViewer::setActiveEditTool(const std::string& id)
{
    if (!m_editSystem || !m_editSystem->setActiveTool(id)) return false;
    emit editToolChanged(QString::fromStdString(id));
    emit editStateChanged();
    return true;
}

void QtViewer::setEditToolByIndex(int index)
{
    if (!m_editSystem) return;
    const auto* tool = m_editSystem->tools().toolByIndex(static_cast<std::size_t>(index));
    if (tool) setActiveEditTool(tool->id());
}

void QtViewer::setEditPickerShape(YalnPickShape shape)
{
    m_editPickerShape = shape;
    if (shape != YalnPickShape::Polygon) m_editPolygon.clear();
    if (m_editSystem) m_editSystem->setPickerShape(shape);
    emit editStateChanged();
}

void QtViewer::setEditTargetMask(YalnPickElement mask)
{
    m_editTargetMask = mask;
    if (m_editSystem) m_editSystem->setTargetMask(mask);
    emit editStateChanged();
}

void QtViewer::setEditAxisConstraint(YalnEditAxis axis)
{
    m_editAxis = axis;
    if (m_editSystem) m_editSystem->setAxisConstraint(axis);
}

void QtViewer::setEditSnapStep(float step)
{
    m_editSnapStep = std::max(0.0f, step);
    if (m_editSystem) m_editSystem->setSnapStep(m_editSnapStep);
}

void QtViewer::undoEdit()
{
    if (!m_editSystem) return;
    const std::string label = m_editSystem->commands().undoLabel();
    if (m_editSystem->undo())
        emit editMessage(QString::fromStdString("已撤销：" + label));
}

void QtViewer::redoEdit()
{
    if (!m_editSystem) return;
    const std::string label = m_editSystem->commands().redoLabel();
    if (m_editSystem->redo())
        emit editMessage(QString::fromStdString("已重做：" + label));
}

void QtViewer::deleteEditSelection()
{
    if (!m_editSystem) return;
    bindEditSystem();
    YalnEditInput in = makeEditInput(0.0f, 0.0f, Qt::NoModifier);
    const std::string previous = m_editSystem->activeTool()->id();
    m_editSystem->tools().setActiveTool("delete", m_editSystem->makeContext());
    m_editSystem->beginEdit(YalnPickResult{}, in);
    m_editSystem->endEdit(in);
    m_editSystem->tools().setActiveTool(previous, m_editSystem->makeContext());
    emit editToolChanged(QString::fromStdString(previous));
}

void QtViewer::cancelEditInteraction()
{
    if (m_editSystem) m_editSystem->cancelEdit();
    m_editPolygon.clear();
    m_isMousePressed = false;
    m_mouseButton = -1;
    emit editStateChanged();
}

void QtViewer::finalizeEditRegion(const YalnEditInput& input)
{
    if (!m_editSystem) return;
    YalnPickQuery q = makeEditPickQuery();
    if (input.shape == YalnPickShape::Rectangle)
    {
        q.region = YalnPickRegion::makeRect(input.startPx.x, input.startPx.y,
                                            input.currentPx.x, input.currentPx.y);
    }
    else if (input.shape == YalnPickShape::Polygon && m_editPolygon.size() >= 3)
    {
        q.region = YalnPickRegion::makePolygon(m_editPolygon);
    }
    else
    {
        return;
    }
    YalnEditInput finalInput = input;
    finalInput.rect = q.region.rect;
    finalInput.polygon = q.region.polygon;
    finalInput.regionPicks = m_editSystem->pick(q);
    finalInput.regionComplete = true;
    m_editSystem->endEdit(finalInput);
}

void QtViewer::finishEditPolygon()
{
    // 双击闭合时最后一次 press 会重复落入同一坐标，去重避免退化边
    if (m_editPolygon.size() >= 2 &&
        glm::distance(m_editPolygon.back(), m_editPolygon[m_editPolygon.size() - 2]) < 2.0f)
    {
        m_editPolygon.pop_back();
    }
    if (!m_editSystem || m_editPolygon.size() < 3)
    {
        m_editPolygon.clear();
        emit editStateChanged();
        return;
    }
    YalnPickQuery q = makeEditPickQuery();
    q.region = YalnPickRegion::makePolygon(m_editPolygon);
    const YalnPickResult picks = m_editSystem->pick(q);
    const glm::vec2 last = m_editPolygon.back();
    YalnEditInput in = makeEditInput(last.x, last.y, Qt::NoModifier);
    in.shape = YalnPickShape::Polygon;
    in.polygon = m_editPolygon;
    in.regionPicks = picks;
    in.regionComplete = true;
    m_editSystem->beginEdit(YalnPickResult{}, in);
    m_editSystem->endEdit(in);
    m_editPolygon.clear();
    emit editStateChanged();
}

void QtViewer::beginEditInteraction(QMouseEvent* event)
{
    if (!m_editSystem || !camera() || !isInitialized()) return;
    const float x = static_cast<float>(event->position().x());
    const float y = static_cast<float>(event->position().y());
    m_editDragStart = { x, y };

    if (m_editPickerShape == YalnPickShape::Polygon)
    {
        // 多边形模式：逐次左键落点，Enter / 双击闭合执行拾取
        m_editPolygon.push_back({ x, y });
        emit editStateChanged();
        return;
    }

    YalnEditInput in = makeEditInput(x, y, event->modifiers());
    YalnPickResult initial;
    if (m_editPickerShape == YalnPickShape::Point)
    {
        YalnPickQuery q = makeEditPickQuery();
        q.region = YalnPickRegion::makePoint(x, y, 8.0f);
        initial = m_editSystem->pick(q);
    }
    m_editSystem->beginEdit(initial, in);
}

void QtViewer::dragEditInteraction(QMouseEvent* event)
{
    if (!m_editSystem || !m_editSystem->isEditing()) return;
    const YalnEditInput in = makeEditInput(
        static_cast<float>(event->position().x()),
        static_cast<float>(event->position().y()), event->modifiers());
    m_editSystem->dragEdit(in);
}

void QtViewer::endEditInteraction(QMouseEvent* event)
{
    if (!m_editSystem) return;
    const YalnEditInput in = makeEditInput(
        static_cast<float>(event->position().x()),
        static_cast<float>(event->position().y()), event->modifiers());
    if (m_editPickerShape == YalnPickShape::Rectangle)
    {
        finalizeEditRegion(in);
    }
    else
    {
        m_editSystem->endEdit(in);
    }
    emit editStateChanged();
}
