#include "../include/qtviewer.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <iostream>
#include <glm/gtc/matrix_transform.hpp>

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
        emit escapePressed();
        event->accept();
        return;
    }

    handleKeyInput(event->key(), true);
    event->accept();
}

void QtViewer::keyReleaseEvent(QKeyEvent* event)
{
    handleKeyInput(event->key(), false);
    event->accept();
}

void QtViewer::handleKeyInput(int key, bool pressed)
{
    if (!pressed || !camera()) return;

    glm::vec3 pos = camera()->getPosition();
    const glm::vec3 target = camera()->getTarget();
    // 键盘移动步长按视距等比缩放，避免大尺度模型下 WASD/缩放键过慢
    const float moveSpeed = glm::length(camera()->getTarget() - pos) * 0.007f;

    switch (key) {
        // WASD：水平移动（Z 轴向上，地面为 XY 平面）
        case Qt::Key_W:
            pos.y -= moveSpeed;   // 前进（-Y）
            break;
        case Qt::Key_S:
            pos.y += moveSpeed;   // 后退（+Y）
            break;
        case Qt::Key_A:
            pos.x -= moveSpeed;
            break;
        case Qt::Key_D:
            pos.x += moveSpeed;
            break;
        case Qt::Key_Q:
            pos.z -= moveSpeed;   // 下降
            break;
        case Qt::Key_E:
            pos.z += moveSpeed;   // 上升
            break;

        // +/-：沿视线等比调整相机距离
        case Qt::Key_Plus:
        case Qt::Key_Equal: {
            glm::vec3 dir = glm::normalize(target - pos);
            pos += dir * moveSpeed * 2.5f;
            break;
        }
        case Qt::Key_Minus: {
            glm::vec3 dir = glm::normalize(target - pos);
            pos -= dir * moveSpeed * 2.5f;
            break;
        }

        // R：重置所有变换
        case Qt::Key_R:
            resetTransform();
            return;
    }

    camera()->setPosition(pos);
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

    m_isMousePressed = true;
    m_mouseButton = event->button();
    m_lastMouseX = static_cast<float>(event->position().x());
    m_lastMouseY = static_cast<float>(event->position().y());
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

    if (!m_isMousePressed || !camera()) return;

    float currentX = static_cast<float>(event->position().x());
    float currentY = static_cast<float>(event->position().y());
    float deltaX = currentX - m_lastMouseX;
    float deltaY = currentY - m_lastMouseY;

    glm::vec3 pos = camera()->getPosition();
    glm::vec3 target = camera()->getTarget();

    if (m_mouseButton == Qt::LeftButton) {
        // 左键：旋转相机视角（绕目标点轨道运动，球坐标以竖直轴 Z 为极轴）
        float pitch = deltaY * m_rotationSensitivity;
        float yaw = deltaX * m_rotationSensitivity;

        glm::vec3 offset = pos - target;
        float radius = glm::length(offset);
        if (radius < 1e-5f) return;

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

        // 平移步长随视距等比缩放，保持与模型尺度无关的屏幕手感
        const float panUnit = glm::length(pos - target) * m_panSensitivity;
        pos -= right * deltaX * panUnit;
        pos += up * deltaY * panUnit;
        target -= right * deltaX * panUnit;
        target += up * deltaY * panUnit;

        camera()->setPosition(pos);
        camera()->setTarget(target);
    }

    m_lastMouseX = currentX;
    m_lastMouseY = currentY;
    event->accept();
}

void QtViewer::wheelEvent(QWheelEvent* event)
{
    if (!camera()) {
        event->accept();
        return;
    }

    // 滚轮缩放：按当前视距等比推拉（乘性缩放），与模型尺度无关。
    // 标准一格 delta=120 拉近 m_zoomSensitivity(12%)；触控板小增量按同一比例平滑生效。
    // 此前为固定世界步长 delta*0.002，村庄(~10 单位)尚可，而城市模型(~400 单位)
    // 每格仅移动 0.24 单位，需滚数千格才见变化，表现为"缩放很慢"。
    const float delta = static_cast<float>(event->angleDelta().y());
    const glm::vec3 pos = camera()->getPosition();
    const glm::vec3 target = camera()->getTarget();
    const glm::vec3 offset = pos - target;
    const float dist = glm::length(offset);
    if (dist < 1e-5f)
    {
        event->accept();
        return;
    }

    const float steps = delta / 120.0f;
    const float factor = std::pow(1.0f - m_zoomSensitivity, steps);
    const float newDist = glm::max(dist * factor, 1e-3f);
    camera()->setPosition(target + offset * (newDist / dist));

    event->accept();
}

void QtViewer::resetTransform()
{
    if (camera()) {
        camera()->setPosition(glm::vec3(2.0f, 2.0f, 2.0f));
        camera()->setTarget(glm::vec3(0.0f, 0.0f, 0.0f));
    }
}
