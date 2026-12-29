#ifndef QTVIEWER_H
#define QTVIEWER_H

#include <QWindow>
#include <QKeyEvent>
#include <QElapsedTimer>
#include <string_view>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QTimer>
#include <QExposeEvent>
#include <QResizeEvent>
#include <vector>

#include "yalnview.h"
#include "yalnpathcamera.h"
#include "yalnedit.h"

// 相机注册表条目：UI 菜单由此自动生成，新增相机只需追加一项
struct YalnCameraEntry
{
    std::string_view name;
    YalnCameraPtr    camera;
};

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
    // 当前相机切换（索引对应 cameras()）
    void cameraChanged(int index);
    // 双击模型拾取到新的相机旋转中心
    void focusPointPicked(float x, float y, float z);
    // 路径漫游播放状态变化
    void pathPlaybackChanged(bool playing);
    // 已把当前视角捕获为路径点（index 为新增路径点下标）
    void pathWaypointCaptured(int index);
    // 点选模型捕获路径点模式开关变化
    void waypointPickModeChanged(bool enabled);
    // 模型编辑系统状态
    void editModeChanged(bool enabled);
    void editToolChanged(const QString& id);
    void editStateChanged();
    void editMessage(const QString& text);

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
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void exposeEvent(QExposeEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void handleKeyInput(int key, bool pressed);
    bool isOrientationDrivenCamera() const;
    bool isManualCameraControlBlocked() const;
    // 工具已消费本次输入时，相机必须放弃该事件（避免移动模型同时触发漫游）
    bool isToolConsumingInput() const;
    glm::vec3 viewForward() const;
    void cancelFocusTransition();
    void updateFocusTransition(float dt);
    void flushPendingResize();
    void registerCameras();
    void updateFrameCamera(float dt);
    void updateClipPlanes();
    bool rayFromScreen(int x, int y, glm::vec3& origin, glm::vec3& dir) const;
    void bindEditSystem();
    void requestGpuRebuild(bool gpuRebuild);
    YalnPickQuery makeEditPickQuery() const;
    YalnEditInput makeEditInput(float x, float y, Qt::KeyboardModifiers mods) const;
    void beginEditInteraction(QMouseEvent* event);
    void dragEditInteraction(QMouseEvent* event);
    void endEditInteraction(QMouseEvent* event);
    void finalizeEditRegion(const YalnEditInput& input);

public:
    // 公共访问方法
    void resetTransform();

    // ---- 相机注册表与切换 ----
    const std::vector<YalnCameraEntry>& cameras() const { return m_cameras; }
    int  activeCameraIndex() const { return m_activeCamera; }
    void setActiveCamera(int index);
    YalnPathCamera* pathCamera() const { return m_pathCamera; }
    void setPathPlaying(bool playing);

    // ---- 从当前视角捕获路径点 ----
    YalnQuat captureCurrentOrientation() const;   // 透视/正交/轨道用 lookAt 转四元数；四元数相机直取
    YalnPathWaypoint captureCurrentWaypoint() const;
    int addWaypointFromCurrentView();             // 追加到路径相机，返回下标（-1 失败）

    // ---- 双击设视点 & 远距跳过渲染 ----
    bool isDoubleClickFocusEnabled() const { return m_doubleClickFocus; }
    void setDoubleClickFocusEnabled(bool enabled) { m_doubleClickFocus = enabled; }
    bool pickFocusPoint(int x, int y, glm::vec3& outPoint);

    // ---- 点选模型表面捕获路径点 ----
    void setWaypointPickMode(bool enabled);
    bool isWaypointPickMode() const { return m_waypointPickMode; }
    bool addWaypointFromPick(int x, int y);
    void setFarRenderEnabled(bool enabled);
    void setFarRenderDistance(float distance);

    // ---- 模型编辑系统（拾取器 + 工具 + 选择 + 撤销）----
    YalnEditSystem* editSystem() const { return m_editSystem.get(); }
    bool isEditMode() const { return m_editMode; }
    void setEditMode(bool enabled);
    bool setActiveEditTool(const std::string& id);
    void setEditToolByIndex(int index);
    void setEditPickerShape(YalnPickShape shape);
    void setEditTargetMask(YalnPickElement mask);
    void setEditAxisConstraint(YalnEditAxis axis);
    void setEditSnapStep(float step);
    void undoEdit();
    void redoEdit();
    void deleteEditSelection();
    void cancelEditInteraction();
    void finishEditPolygon();
    int editPolygonPointCount() const { return static_cast<int>(m_editPolygon.size()); }

    // 分屏竖线拖动：启用后，鼠标在竖线附近按下会被识别为拖动而非相机旋转
    void setSplitDragging(bool enabled, float ratio = 0.5f);
    float splitRatio() const { return m_splitRatio; }

private:
    QTimer* m_renderTimer = nullptr;

    bool m_isMousePressed = false;
    float m_lastMouseX = 0.0f;
    float m_lastMouseY = 0.0f;
    int m_mouseButton = -1;

    float m_rotationSensitivity = 0.005f;
    // 平移步长占当前视距的比例（每像素）；与模型尺度无关，保持恒定屏幕手感
    float m_panSensitivity = 0.0017f;
    // 每标准滚轮格（120）拉近/拉远当前视距的比例；乘性缩放对任意尺度模型一致
    float m_zoomSensitivity = 0.12f;

    bool  m_splitDraggingEnabled = false;
    bool  m_draggingSplit = false;
    float m_splitRatio = 0.5f;

    // ---- 相机注册表 ----
    std::vector<YalnCameraEntry> m_cameras;
    int             m_activeCamera = 0;
    YalnPathCamera* m_pathCamera = nullptr;
    bool            m_doubleClickFocus = true;
    bool            m_waypointPickMode = false;
    float           m_pressX = 0.0f;
    float           m_pressY = 0.0f;
    // 朝向驱动相机（路径/第一人称）的交互尺度：由场景包围盒自适应，
    // 替代恒为 1 的 |target - position|，使旋转/缩放/漫游手感与 lookAt 相机一致
    float           m_freeCamDistance = 0.0f;  // 0 = 首帧按场景包围盒初始化
    float           m_freeCamBaseRadius = 0.0f;

    // 双击设视点的平滑运镜过渡
    struct FocusTransition
    {
        bool      active = false;
        float     elapsed = 0.0f;
        float     duration = 1.2f;
        glm::vec3 startPos{ 0.0f };
        glm::vec3 endPos{ 0.0f };
        glm::vec3 startTarget{ 0.0f };
        glm::vec3 endTarget{ 0.0f };
        YalnQuat  startOrientation{ YalnQuat::Identity() };
        YalnQuat  endOrientation{ YalnQuat::Identity() };
        float     startFreeDist = 10.0f;
        float     endFreeDist = 10.0f;
        bool      orientationDriven = false;
    } m_focusTransition;

    // ---- 模型编辑系统 ----
    std::unique_ptr<YalnEditSystem> m_editSystem;
    bool             m_editMode = false;
    YalnPickShape    m_editPickerShape = YalnPickShape::Point;
    YalnPickElement  m_editTargetMask  = YalnPickElement::All;
    YalnEditAxis     m_editAxis = YalnEditAxis::None;
    float            m_editSnapStep = 0.0f;
    glm::vec2        m_editDragStart{ 0.0f };
    std::vector<glm::vec2> m_editPolygon;   // 多边形拾取的已点击顶点
    qint64           m_lastGpuRebuildMs = 0;

    qint64          m_lastFrameTime = 0;
    QElapsedTimer   m_frameTimer;

    uint32_t m_frameCount = 0;
    uint32_t m_width = 800;
    uint32_t m_height = 600;
    bool     m_pendingResize = false;
};

#endif // QTVIEWER_H
