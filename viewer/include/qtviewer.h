#ifndef QTVIEWER_H
#define QTVIEWER_H

#include <QWindow>
#include <QKeyEvent>
#include <string_view>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QTimer>
#include <QExposeEvent>
#include <QResizeEvent>

#include "yalnview.h"

// Qt 渲染表面：QWindow + YalnView。
// QWindow 是原生窗口，不参与 QWidget backing store / paintEvent，
// 因此 Vulkan present 与窗口 resize 不会互相擦除背景。
// 由 YalnMainWin 使用 QWidget::createWindowContainer 嵌入到 Qt 布局中。
class QtViewer : public QWindow, public YalnView
{
    Q_OBJECT

public:
    explicit QtViewer(QWindow* parent = nullptr);
    virtual ~QtViewer();

    // 启动渲染循环
    void startRenderLoop();

    // 初始化 Vulkan
    bool initialize(std::string_view appName = "QtViewer App");

signals:
    void frameRendered(int frameIndex);
    void vulkanInitialized(bool success);
    void errorOccurred(const QString& error);
    void escapePressed();

    // 分屏竖线被拖动，ratio ∈ [0.02, 0.98]
    void splitRatioChanged(float ratio);

public slots:
    void onFrameTimeout();

protected:
    // YalnView 抽象方法实现：用 Qt 的原生窗口句柄创建表面
    virtual bool createSurface() override;

    // Qt 事件处理（QWindow 版本）
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void exposeEvent(QExposeEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void handleKeyInput(int key, bool pressed);
    void flushPendingResize();

public:
    // 公共访问方法
    void resetTransform();

    // 分屏竖线拖动：启用后，鼠标在竖线附近按下会被识别为拖动而非相机旋转
    void setSplitDragging(bool enabled, float ratio = 0.5f);
    float splitRatio() const { return m_splitRatio; }

    void setAutoRotate(bool enabled) { m_autoRotate = enabled; }
    bool isAutoRotate() const { return m_autoRotate; }
    void setAutoRotateSpeed(float speed) { m_autoRotateSpeed = speed; }

private:
    QTimer* m_renderTimer = nullptr;

    bool m_autoRotate = true;
    float m_autoRotateSpeed = 1.0f;

    bool m_isMousePressed = false;
    float m_lastMouseX = 0.0f;
    float m_lastMouseY = 0.0f;
    int m_mouseButton = -1;

    float m_rotationSensitivity = 0.005f;
    float m_panSensitivity = 0.005f;
    float m_zoomSensitivity = 0.002f;

    bool  m_splitDraggingEnabled = false;
    bool  m_draggingSplit = false;
    float m_splitRatio = 0.5f;

    uint32_t m_frameCount = 0;
    uint32_t m_width = 800;
    uint32_t m_height = 600;
    bool     m_pendingResize = false;
};

#endif // QTVIEWER_H
