#include "../include/mainwin.h"

#include "../include/qtviewer.h"
#include "../include/yalsplithandle.h"
#include "../include/yalnscenefactory.h"
#include "../include/yalnrendermodecontroller.h"
#include "../include/yalnmodelloader.h"
#include "../include/yalnobjloader.h"
#include "../include/yalnpathcamera.h"
#include "../include/yalnpathio.h"

#include "yalnforwardpipeline.h"

#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QListWidget>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QSignalBlocker>
#include <QResizeEvent>
#include <QElapsedTimer>
#include <QFrame>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QShortcut>
#include <QTimer>
#include <QTreeWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWidget>

#include "yalndrawable.h"
#include "yalnlight.h"
#include "yalnnode.h"
#include "yalnorthocamera.h"
#include "yalnpcnmesh.h"
#include "yalnperspectivecamera.h"
#include "yalnrendertypes.h"
#include "yalnshaderprogram.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <string>

YalnMainWin::YalnMainWin(QWidget* parent)
    : QMainWindow(parent)
{
    m_shadowConfig.enabled = true;  // Viewer 默认开启阴影；核心库默认关闭
    m_shadowConfig.orthoExtent = 30.0f;
    buildUi();
    connectSignals();
    registerModelLoaders();

    setWindowTitle("Yaln Vulkan Viewer");
    resize(1280, 800);
}

YalnMainWin::~YalnMainWin()
{
    // 网格所有权已在 YalnMeshLibrary（随渲染器销毁），场景树只持句柄，
    // 因此不再需要"先清场景再销毁网格"的顺序约定。
    if (m_viewer != nullptr && m_viewer->isInitialized())
    {
        m_viewer->clearScene();
    }
}

void YalnMainWin::showStatus(const QString& text)
{
    if (m_statusLabel != nullptr)
    {
        m_statusLabel->setText(text);
    }
}

void YalnMainWin::buildUi()
{
    // ---- 中央区域：Vulkan Viewer + 底部状态栏 ----
    QFrame* centralFrame = new QFrame(this);
    QVBoxLayout* layout = new QVBoxLayout(centralFrame);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // QWindow 不能直接 addWidget；用 createWindowContainer 嵌入 Qt 布局。
    // 容器接管 QWindow 的所有权，m_viewer 仍用于信号/接口调用。
    m_viewer = new QtViewer();
    m_viewerContainer = QWidget::createWindowContainer(m_viewer, centralFrame);
    QWidget* viewerContainer = m_viewerContainer;
    viewerContainer->setMinimumSize(640, 480);
    viewerContainer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    viewerContainer->setFocusPolicy(Qt::StrongFocus);
    layout->addWidget(viewerContainer, 1);

    // 分屏竖线手柄：覆盖在 viewer 容器之上，只占竖线附近窄条，不干扰相机操作
    m_splitHandle = new YalnSplitHandle(centralFrame);
    m_splitHandle->hide();

    m_statusLabel = new QLabel("Ready | FPS: --", centralFrame);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setStyleSheet(
        "QLabel { padding: 4px; background: #2b2b2b; color: #ffffff; }");
    layout->addWidget(m_statusLabel);
    setCentralWidget(centralFrame);

    QMenuBar* menuBar = this->menuBar();

    // ---- 文件菜单 ----
    QMenu* fileMenu = menuBar->addMenu("&File");
    QAction* resetAction = fileMenu->addAction("&Reset View");
    resetAction->setShortcut(QKeySequence("R"));
    fileMenu->addSeparator();
    QAction* exitAction = fileMenu->addAction("E&xit");
    exitAction->setShortcut(QKeySequence("Ctrl+Q"));
    exitAction->setObjectName("exitAction");

    // ---- 视图菜单：渲染模式 ----
    QMenu* viewMenu = menuBar->addMenu("&View");

    QMenu* modeMenu = viewMenu->addMenu(QString::fromUtf8("渲染模式(&R)"));
    m_modeGroup = new QActionGroup(this);
    m_modeGroup->setExclusive(true);

    struct ModeEntry { YalnRenderMode mode; const char* label; };
    const ModeEntry modes[] = {
        { YalnRenderMode::Normal,        "正常渲染" },
        { YalnRenderMode::WhiteModel,    "白膜渲染" },
        { YalnRenderMode::Wireframe,     "网格渲染" },
        { YalnRenderMode::WhiteAndWire,  "白膜+网格" },
        { YalnRenderMode::NormalAndWire, "正常+网格" },
    };
    for (const ModeEntry& entry : modes)
    {
        QAction* action = modeMenu->addAction(QString::fromUtf8(entry.label));
        action->setCheckable(true);
        action->setChecked(entry.mode == YalnRenderMode::Normal);
        action->setData(static_cast<int>(entry.mode));
        m_modeGroup->addAction(action);
    }

    // 相机切换 + 路径漫游设置：由 QtViewer::cameras() 注册表自动生成
    buildCameraMenu(viewMenu);

    // 模型编辑菜单：由 YalnEditSystem 工具注册表自动生成
    buildEditMenu(menuBar);

    // 分屏对比开关：点击后在渲染区添加可拖动竖线
    QAction* splitAction = viewMenu->addAction(QString::fromUtf8("分屏对比(&C)"));
    splitAction->setCheckable(true);
    splitAction->setShortcut(QKeySequence("C"));
    splitAction->setObjectName("splitAction");

    // 坐标轴指示器：选择显示在视图的哪个角落（或隐藏）
    QMenu* axisMenu = viewMenu->addMenu(QString::fromUtf8("坐标轴指示器(&A)"));
    m_axisCornerGroup = new QActionGroup(this);
    m_axisCornerGroup->setExclusive(true);
    struct CornerEntry { YalnAxisGizmoCorner corner; const char* label; };
    const CornerEntry corners[] = {
        { YalnAxisGizmoCorner::TopLeft,     "左上角" },
        { YalnAxisGizmoCorner::TopRight,    "右上角" },
        { YalnAxisGizmoCorner::BottomLeft,  "左下角" },
        { YalnAxisGizmoCorner::BottomRight, "右下角" },
    };
    for (const CornerEntry& entry : corners)
    {
        QAction* action = axisMenu->addAction(QString::fromUtf8(entry.label));
        action->setCheckable(true);
        action->setChecked(entry.corner == YalnAxisGizmoCorner::TopRight);  // 默认右上角
        action->setData(static_cast<int>(entry.corner));
        m_axisCornerGroup->addAction(action);
    }
    axisMenu->addSeparator();
    QAction* hideAxisAction = axisMenu->addAction(QString::fromUtf8("隐藏"));
    hideAxisAction->setCheckable(true);
    hideAxisAction->setData(-1);
    m_axisCornerGroup->addAction(hideAxisAction);

    // 方向光阴影：总开关 + 分辨率档位（运行期热切换）
    QAction* shadowAction = viewMenu->addAction(QString::fromUtf8("阴影(&H)"));
    shadowAction->setCheckable(true);
    shadowAction->setChecked(true);
    shadowAction->setShortcut(QKeySequence("H"));
    shadowAction->setObjectName("shadowAction");

    QMenu* shadowResMenu = viewMenu->addMenu(QString::fromUtf8("阴影分辨率"));
    m_shadowResGroup = new QActionGroup(this);
    m_shadowResGroup->setExclusive(true);
    const uint32_t resOptions[] = { 1024, 2048, 4096 };
    for (uint32_t res : resOptions)
    {
        QAction* action = shadowResMenu->addAction(QString("%1 x %1").arg(res));
        action->setCheckable(true);
        action->setChecked(res == m_shadowConfig.mapSize);
        action->setData(static_cast<int>(res));
        m_shadowResGroup->addAction(action);
    }

    // 渲染诊断视图：由 core 的 kYalnDebugViewInfos 描述表自动生成，
    // 与右侧诊断按钮面板共用同一数据源，新增视图无需重复维护菜单代码。
    QMenu* debugMenu = viewMenu->addMenu(QString::fromUtf8("渲染诊断(&D)"));
    m_debugViewGroup = new QActionGroup(this);
    m_debugViewGroup->setExclusive(true);
    for (const auto& info : kYalnDebugViewInfos)
    {
        QAction* action = debugMenu->addAction(QString::fromUtf8(info.label));
        action->setCheckable(true);
        action->setChecked(info.view == m_debugView);
        action->setData(static_cast<int>(info.view));
        action->setToolTip(QString::fromUtf8(info.hint));
        if (info.shortcut != nullptr)
        {
            action->setShortcut(QKeySequence(info.shortcut));
        }
        m_debugViewGroup->addAction(action);
    }

    QAction* debugPanelAction = viewMenu->addAction(QString::fromUtf8("诊断按钮面板(&P)"));
    debugPanelAction->setObjectName("debugPanelAction");
    debugPanelAction->setCheckable(true);
    debugPanelAction->setShortcut(QKeySequence("Alt+P"));
    debugPanelAction->setObjectName("debugPanelAction");

    // ---- 场景菜单 ----
    QMenu* sceneMenu = menuBar->addMenu(QString::fromUtf8("场景(&S)"));
    QAction* loadAction = sceneMenu->addAction(QString::fromUtf8("加载村庄场景"));
    loadAction->setShortcut(QKeySequence("Ctrl+L"));
    loadAction->setObjectName("loadSceneAction");
    QAction* loadModelAction = sceneMenu->addAction(QString::fromUtf8("加载模型文件...(&M)"));
    loadModelAction->setShortcut(QKeySequence("Ctrl+M"));
    loadModelAction->setObjectName("loadModelAction");
    sceneMenu->addSeparator();
    QAction* sunPeriodAction = sceneMenu->addAction(QString::fromUtf8("太阳旋转设置..."));
    sunPeriodAction->setObjectName("sunPeriodAction");
    QAction* demoAction = sceneMenu->addAction(QString::fromUtf8("应用材质/管线示例"));
    demoAction->setObjectName("demoAction");

    // ---- 帮助菜单 ----
    QMenu* helpMenu = menuBar->addMenu("&Help");
    QAction* aboutAction = helpMenu->addAction("&About");
    aboutAction->setObjectName("aboutAction");

    resetAction->setObjectName("resetAction");

    // ---- 相机漫游辅助开关 ----
    QAction* farRenderAction = viewMenu->addAction(QString::fromUtf8("远距跳过渲染"));
    farRenderAction->setCheckable(true);
    farRenderAction->setToolTip(QString::fromUtf8(
        "缩小到场景尺度约 10 倍以外时跳过场景绘制，只清屏"));
    farRenderAction->setObjectName("farRenderAction");

    QAction* doubleClickFocusAction = viewMenu->addAction(QString::fromUtf8("双击模型设视点"));
    doubleClickFocusAction->setCheckable(true);
    doubleClickFocusAction->setChecked(true);
    doubleClickFocusAction->setToolTip(QString::fromUtf8(
        "双击模型表面，把相机旋转中心移到命中点"));
    doubleClickFocusAction->setObjectName("doubleClickFocusAction");

    // ---- 右侧分屏属性面板（默认隐藏，开启分屏时显示）----
    buildSplitPanel(this);
    // ---- 右侧渲染诊断按钮面板（默认隐藏，由视图菜单开启）----
    buildDebugPanel();
    // ---- 右侧路径漫游相机设置面板（默认隐藏）----
    buildPathCameraPanel();
    // ---- 左侧模型编辑工具面板（默认隐藏）----
    buildEditPanel();
}

namespace
{
QDoubleSpinBox* makePathSpin(QWidget* parent, double minVal, double maxVal,
                             double step, int decimals)
{
    auto* spin = new QDoubleSpinBox(parent);
    spin->setRange(minVal, maxVal);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setMinimumWidth(72);
    return spin;
}

QString formatWaypoint(const YalnPathWaypoint& wp, std::size_t index)
{
    return QString("#%1  pos(%2, %3, %4)  q(%5, %6, %7, %8)%9")
        .arg(static_cast<int>(index))
        .arg(wp.position.x, 0, 'f', 1)
        .arg(wp.position.y, 0, 'f', 1)
        .arg(wp.position.z, 0, 'f', 1)
        .arg(wp.orientation.w(), 0, 'f', 2)
        .arg(wp.orientation.x(), 0, 'f', 2)
        .arg(wp.orientation.y(), 0, 'f', 2)
        .arg(wp.orientation.z(), 0, 'f', 2)
        .arg(wp.speed > 0.0f
             ? QString::fromUtf8("  v=%1").arg(wp.speed, 0, 'f', 1)
             : QString());
}
}  // namespace

void YalnMainWin::buildCameraMenu(QMenu* viewMenu)
{
    // 相机菜单完全由 QtViewer::cameras() 注册表生成；新增相机只需在
    // QtViewer::registerCameras() 追加一项，此处与切换逻辑零改动。
    QMenu* cameraMenu = viewMenu->addMenu(QString::fromUtf8("相机(&V)"));
    m_cameraGroup = new QActionGroup(this);
    m_cameraGroup->setExclusive(true);
    const auto& cameras = m_viewer->cameras();
    for (int i = 0; i < static_cast<int>(cameras.size()); ++i)
    {
        QAction* action = cameraMenu->addAction(QString::fromUtf8(cameras[i].name.data()));
        action->setCheckable(true);
        action->setChecked(i == m_viewer->activeCameraIndex());
        action->setData(i);
        if (i < 9)
        {
            action->setShortcut(QKeySequence(QString("Ctrl+%1").arg(i + 1)));
        }
        m_cameraGroup->addAction(action);
    }
    cameraMenu->addSeparator();
    QAction* pathPanelAction = cameraMenu->addAction(QString::fromUtf8("路径相机设置(&W)"));
    pathPanelAction->setCheckable(true);
    pathPanelAction->setObjectName("pathPanelAction");
}

void YalnMainWin::buildPathCameraPanel()
{
    m_pathDock = new QDockWidget(QString::fromUtf8("路径漫游相机 · 设置"), this);
    m_pathDock->setObjectName("pathDock");
    m_pathDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    QWidget* panel = new QWidget(m_pathDock);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    // ---- 播放控制 ----
    QHBoxLayout* playRow = new QHBoxLayout();
    m_pathPlayButton = new QPushButton(QString::fromUtf8("播放"), panel);
    m_pathResetButton = new QPushButton(QString::fromUtf8("回到起点"), panel);
    m_pathLoopCheck = new QCheckBox(QString::fromUtf8("循环"), panel);
    m_pathLoopCheck->setChecked(true);
    playRow->addWidget(m_pathPlayButton);
    playRow->addWidget(m_pathResetButton);
    playRow->addWidget(m_pathLoopCheck);
    layout->addLayout(playRow);

    m_pathStatusLabel = new QLabel(panel);
    m_pathStatusLabel->setWordWrap(true);
    m_pathStatusLabel->setStyleSheet("QLabel { color: #555555; }");
    layout->addWidget(m_pathStatusLabel);

    // ---- 线速度 / 姿态角速度 / 四元数角速度 ----
    QGroupBox* speedBox = new QGroupBox(QString::fromUtf8("速度与角速度（四元数）"), panel);
    QGridLayout* speedGrid = new QGridLayout(speedBox);
    speedGrid->setContentsMargins(6, 6, 6, 6);
    speedGrid->setSpacing(4);

    speedGrid->addWidget(new QLabel(QString::fromUtf8("线速度 (单位/秒)"), speedBox), 0, 0);
    m_pathLinearSpeedSpin = makePathSpin(speedBox, 0.0, 100000.0, 0.5, 2);
    speedGrid->addWidget(m_pathLinearSpeedSpin, 0, 1, 1, 3);

    speedGrid->addWidget(new QLabel(QString::fromUtf8("姿态角速度 (°/秒)"), speedBox), 1, 0);
    m_pathAngularSpeedSpin = makePathSpin(speedBox, 0.0, 720.0, 5.0, 1);
    speedGrid->addWidget(m_pathAngularSpeedSpin, 1, 1, 1, 3);

    speedGrid->addWidget(new QLabel(QString::fromUtf8("角速度四元数 (每秒增量)"), speedBox), 2, 0, 1, 4);
    const char* compNames[4] = { "w", "x", "y", "z" };
    for (int c = 0; c < 4; ++c)
    {
        speedGrid->addWidget(new QLabel(compNames[c], speedBox), 3, c);
        m_angVelSpins[c] = makePathSpin(speedBox, -1.0, 1.0, 0.05, 3);
        speedGrid->addWidget(m_angVelSpins[c], 4, c);
    }
    m_angVelSpins[0]->setValue(1.0);

    QHBoxLayout* spinPresets = new QHBoxLayout();
    auto* identitySpinBtn = new QPushButton(QString::fromUtf8("无自旋 (1,0,0,0)"), speedBox);
    auto* zSpinBtn = new QPushButton(QString::fromUtf8("绕Z轴 90°/秒"), speedBox);
    spinPresets->addWidget(identitySpinBtn);
    spinPresets->addWidget(zSpinBtn);
    speedGrid->addLayout(spinPresets, 5, 0, 1, 4);
    layout->addWidget(speedBox);

    connect(identitySpinBtn, &QPushButton::clicked, this, [this]() {
        m_angVelSpins[0]->setValue(1.0);
        m_angVelSpins[1]->setValue(0.0);
        m_angVelSpins[2]->setValue(0.0);
        m_angVelSpins[3]->setValue(0.0);
    });
    connect(zSpinBtn, &QPushButton::clicked, this, [this]() {
        const double half = std::sqrt(0.5);
        m_angVelSpins[0]->setValue(half);
        m_angVelSpins[1]->setValue(0.0);
        m_angVelSpins[2]->setValue(0.0);
        m_angVelSpins[3]->setValue(half);
    });

    // ---- 路径点列表与增删改 ----
    QGroupBox* wpBox = new QGroupBox(QString::fromUtf8("路径点（按列表顺序漫游）"), panel);
    QVBoxLayout* wpLayout = new QVBoxLayout(wpBox);
    wpLayout->setContentsMargins(6, 6, 6, 6);
    wpLayout->setSpacing(4);

    m_waypointList = new QListWidget(wpBox);
    m_waypointList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_waypointList->setMinimumHeight(140);
    wpLayout->addWidget(m_waypointList);

    QGridLayout* wpButtons = new QGridLayout();
    wpButtons->setSpacing(4);
    m_pathCaptureButton = new QPushButton(QString::fromUtf8("+ 捕获当前视角 (K)"), wpBox);
    m_pathCaptureButton->setToolTip(QString::fromUtf8(
        "把当前相机位置与四元数姿态追加为路径点；在渲染区按 K 可直接捕获"));
    m_pathPickButton = new QPushButton(QString::fromUtf8("点选模型添加 (P)"), wpBox);
    m_pathPickButton->setCheckable(true);
    m_pathPickButton->setToolTip(QString::fromUtf8(
        "开启后左键点选模型表面即可在该点生成路径点（姿态沿接近方向）；拖拽仍可旋转视角，按 P 退出"));
    m_pathInsertButton  = new QPushButton(QString::fromUtf8("插入"), wpBox);
    m_pathEditButton    = new QPushButton(QString::fromUtf8("编辑..."), wpBox);
    m_pathRemoveButton  = new QPushButton(QString::fromUtf8("删除"), wpBox);
    m_pathUpButton      = new QPushButton(QString::fromUtf8("上移"), wpBox);
    m_pathDownButton    = new QPushButton(QString::fromUtf8("下移"), wpBox);
    m_pathClearButton   = new QPushButton(QString::fromUtf8("清空"), wpBox);
    wpButtons->addWidget(m_pathCaptureButton, 0, 0, 1, 2);
    wpButtons->addWidget(m_pathPickButton,    0, 2, 1, 2);
    wpButtons->addWidget(m_pathInsertButton,  1, 0);
    wpButtons->addWidget(m_pathEditButton,    1, 1);
    wpButtons->addWidget(m_pathRemoveButton,  1, 2);
    wpButtons->addWidget(m_pathClearButton,   1, 3);
    wpButtons->addWidget(m_pathUpButton,      2, 0);
    wpButtons->addWidget(m_pathDownButton,    2, 1);
    m_pathImportButton = new QPushButton(QString::fromUtf8("导入路径..."), wpBox);
    m_pathExportButton = new QPushButton(QString::fromUtf8("导出路径..."), wpBox);
    m_pathImportButton->setToolTip(QString::fromUtf8("导入 JSON 路径文件（路径点 + 速度与四元数配置）"));
    m_pathExportButton->setToolTip(QString::fromUtf8("把当前路径点与参数导出为 JSON 文件"));
    wpButtons->addWidget(m_pathImportButton,  3, 0, 1, 2);
    wpButtons->addWidget(m_pathExportButton,  3, 2, 1, 2);
    wpLayout->addLayout(wpButtons);

    auto* hint = new QLabel(QString::fromUtf8(
        "提示：按 K 捕获当前视角，或按 P 开启点选模式后左键点击模型表面添加路径点；"
        "双击列表项可编辑，双击模型表面可平滑运镜到新视点。"
        "至少两个路径点才能播放，姿态用四元数表示，段间按最短弧 SLERP 插值。"), wpBox);
    hint->setWordWrap(true);
    hint->setStyleSheet("QLabel { color: #666666; }");
    wpLayout->addWidget(hint);
    layout->addWidget(wpBox);
    layout->addStretch(1);

    m_pathDock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, m_pathDock);
    m_pathDock->hide();

    refreshPathSettings();
    refreshPathWaypointList();
    updatePathStatus();
}

void YalnMainWin::refreshPathWaypointList()
{
    YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
    if (path == nullptr || m_waypointList == nullptr)
    {
        return;
    }
    QSignalBlocker blocker(m_waypointList);
    m_waypointList->clear();
    const auto& wps = path->waypoints();
    for (std::size_t i = 0; i < wps.size(); ++i)
    {
        m_waypointList->addItem(formatWaypoint(wps[i], i));
    }
    if (!wps.empty())
    {
        m_waypointList->setCurrentRow(0);
    }
    const bool hasAny = !wps.empty();
    const bool hasSel = m_waypointList->currentRow() >= 0;
    m_pathInsertButton->setEnabled(true);
    m_pathEditButton->setEnabled(hasSel);
    m_pathRemoveButton->setEnabled(hasSel);
    m_pathUpButton->setEnabled(hasSel && m_waypointList->currentRow() > 0);
    m_pathDownButton->setEnabled(hasSel &&
        m_waypointList->currentRow() < static_cast<int>(wps.size()) - 1);
    m_pathClearButton->setEnabled(hasAny);
    updatePathStatus();
}

void YalnMainWin::refreshPathSettings()
{
    YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
    if (path == nullptr || m_pathLinearSpeedSpin == nullptr)
    {
        return;
    }
    m_updatingPathUi = true;
    QSignalBlocker b1(m_pathLinearSpeedSpin);
    QSignalBlocker b2(m_pathAngularSpeedSpin);
    QSignalBlocker b3(m_pathLoopCheck);
    m_pathLinearSpeedSpin->setValue(static_cast<double>(path->linearSpeed()));
    m_pathAngularSpeedSpin->setValue(static_cast<double>(path->angularSpeedDeg()));
    m_pathLoopCheck->setChecked(path->isLooping());
    const YalnQuat& q = path->angularVelocityQuat();
    m_angVelSpins[0]->setValue(q.w());
    m_angVelSpins[1]->setValue(q.x());
    m_angVelSpins[2]->setValue(q.y());
    m_angVelSpins[3]->setValue(q.z());
    m_updatingPathUi = false;
}

void YalnMainWin::updatePathStatus()
{
    YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
    if (path == nullptr || m_pathStatusLabel == nullptr)
    {
        return;
    }
    const std::size_t count = path->waypointCount();
    if (count == 0)
    {
        m_pathStatusLabel->setText(QString::fromUtf8("路径点: 0（请捕获当前视角添加）"));
        return;
    }
    const std::size_t seg = std::min(path->currentSegment(), count - 1);
    const int percent = static_cast<int>(path->segmentT() * 100.0f);
    m_pathStatusLabel->setText(
        QString::fromUtf8("路径点: %1 | 当前段: %2→%3 | 进度: %4% | %5")
            .arg(static_cast<int>(count))
            .arg(static_cast<int>(seg))
            .arg(static_cast<int>(std::min(seg + 1, count - 1)))
            .arg(percent)
            .arg(path->isPlaying() ? QString::fromUtf8("播放中")
                                   : QString::fromUtf8("已暂停")));
}

void YalnMainWin::importPathFile(const QString& filePath)
{
    YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
    if (path == nullptr)
    {
        return;
    }
    YalnPathDocument doc;
    QString error;
    if (!YalnPathIO::loadFile(filePath, doc, &error))
    {
        QMessageBox::warning(this, QString::fromUtf8("导入路径失败"), error);
        return;
    }
    m_viewer->setPathPlaying(false);
    path->clearWaypoints();
    for (const auto& wp : doc.waypoints)
    {
        path->addWaypoint(wp);
    }
    path->setLinearSpeed(doc.linearSpeed);
    path->setAngularSpeed(doc.angularSpeedDeg);
    path->setAngularVelocityQuat(doc.angularVelocity);
    path->setLooping(doc.looping);
    refreshPathSettings();
    refreshPathWaypointList();
    showStatus(QString::fromUtf8("已导入路径：%1（%2 个路径点）")
                   .arg(filePath)
                   .arg(static_cast<int>(doc.waypoints.size())));
}

void YalnMainWin::showWaypointDialog(std::size_t index, bool insertMode)
{
    YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
    if (path == nullptr)
    {
        return;
    }
    const auto& wps = path->waypoints();
    if (!insertMode && index >= wps.size())
    {
        return;
    }
    const YalnPathWaypoint initial = insertMode ? YalnPathWaypoint{} : wps[index];

    QDialog dialog(this);
    dialog.setWindowTitle(insertMode
        ? QString::fromUtf8("插入路径点")
        : QString::fromUtf8("编辑路径点 #%1").arg(static_cast<int>(index)));
    auto* form = new QFormLayout(&dialog);

    auto* px = makePathSpin(&dialog, -1e6, 1e6, 0.5, 2);
    auto* py = makePathSpin(&dialog, -1e6, 1e6, 0.5, 2);
    auto* pz = makePathSpin(&dialog, -1e6, 1e6, 0.5, 2);
    px->setValue(initial.position.x);
    py->setValue(initial.position.y);
    pz->setValue(initial.position.z);
    QHBoxLayout* posRow = new QHBoxLayout();
    posRow->addWidget(px); posRow->addWidget(py); posRow->addWidget(pz);
    form->addRow(QString::fromUtf8("位置 (x, y, z)"), posRow);

    auto* qw = makePathSpin(&dialog, -1.0, 1.0, 0.01, 4);
    auto* qx = makePathSpin(&dialog, -1.0, 1.0, 0.01, 4);
    auto* qy = makePathSpin(&dialog, -1.0, 1.0, 0.01, 4);
    auto* qz = makePathSpin(&dialog, -1.0, 1.0, 0.01, 4);
    qw->setValue(initial.orientation.w());
    qx->setValue(initial.orientation.x());
    qy->setValue(initial.orientation.y());
    qz->setValue(initial.orientation.z());
    QHBoxLayout* quatRow = new QHBoxLayout();
    quatRow->addWidget(qw); quatRow->addWidget(qx);
    quatRow->addWidget(qy); quatRow->addWidget(qz);
    form->addRow(QString::fromUtf8("姿态四元数 (w, x, y, z)"), quatRow);

    auto* speed = makePathSpin(&dialog, 0.0, 100000.0, 0.5, 2);
    speed->setValue(static_cast<double>(initial.speed));
    form->addRow(QString::fromUtf8("段速度覆盖 (0=全局)"), speed);

    auto* captureBtn = new QPushButton(QString::fromUtf8("从当前视角捕获位置与姿态"), &dialog);
    form->addRow(captureBtn);
    connect(captureBtn, &QPushButton::clicked, this, [this, px, py, pz, qw, qx, qy, qz]() {
        const YalnPathWaypoint wp = m_viewer->captureCurrentWaypoint();
        px->setValue(wp.position.x);
        py->setValue(wp.position.y);
        pz->setValue(wp.position.z);
        qw->setValue(wp.orientation.w());
        qx->setValue(wp.orientation.x());
        qy->setValue(wp.orientation.y());
        qz->setValue(wp.orientation.z());
    });

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }
    YalnPathWaypoint wp;
    wp.position = glm::vec3(static_cast<float>(px->value()),
                            static_cast<float>(py->value()),
                            static_cast<float>(pz->value()));
    wp.orientation = YalnQuat(static_cast<float>(qw->value()),
                              static_cast<float>(qx->value()),
                              static_cast<float>(qy->value()),
                              static_cast<float>(qz->value()));
    if (wp.orientation.norm() < 1e-4f)
    {
        QMessageBox::warning(this, QString::fromUtf8("无效四元数"),
                             QString::fromUtf8("姿态四元数模长接近 0，已取消保存。"));
        return;
    }
    wp.orientation.normalize();
    wp.speed = static_cast<float>(speed->value());

    if (insertMode)
    {
        path->insertWaypoint(index, wp);
    }
    else
    {
        path->setWaypoint(index, wp);
    }
    refreshPathWaypointList();
}

void YalnMainWin::buildDebugPanel()
{
    m_debugDock = new QDockWidget(QString::fromUtf8("渲染诊断开关"), this);
    m_debugDock->setObjectName("debugDock");
    m_debugDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    QWidget* panel = new QWidget(m_debugDock);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(4);

    auto* viewTitle = new QLabel(QString::fromUtf8("诊断视图（单选，Alt+1~7）"), panel);
    viewTitle->setStyleSheet("QLabel { color: #666666; }");
    layout->addWidget(viewTitle);

    m_debugButtonGroup = new QButtonGroup(this);
    m_debugButtonGroup->setExclusive(true);
    for (const auto& info : kYalnDebugViewInfos)
    {
        auto* button = new QPushButton(QString::fromUtf8(info.label), panel);
        button->setCheckable(true);
        button->setChecked(info.view == m_debugView);
        button->setToolTip(QString::fromUtf8(info.hint));
        m_debugButtonGroup->addButton(button, static_cast<int>(info.view));
        layout->addWidget(button);
    }

    layout->addSpacing(8);
    auto* switchTitle = new QLabel(QString::fromUtf8("阴影学习对照开关"), panel);
    switchTitle->setStyleSheet("QLabel { color: #666666; }");
    layout->addWidget(switchTitle);

    m_shadowToggleButton = new QPushButton(QString::fromUtf8("阴影开关 (&H)"), panel);
    m_shadowToggleButton->setCheckable(true);
    m_shadowToggleButton->setChecked(m_shadowConfig.enabled);
    m_shadowToggleButton->setToolTip(
        QString::fromUtf8("对比投射阴影开启/关闭（同视图菜单「阴影」）"));
    layout->addWidget(m_shadowToggleButton);

    m_adaptiveShadowButton = new QPushButton(QString::fromUtf8("自适应阴影范围"), panel);
    m_adaptiveShadowButton->setCheckable(true);
    m_adaptiveShadowButton->setChecked(m_adaptiveShadow);
    m_adaptiveShadowButton->setToolTip(QString::fromUtf8(
        "关闭后回退固定 orthoExtent=30，可在大模型上复现阴影范围不足导致的影子丢失"));
    layout->addWidget(m_adaptiveShadowButton);

    m_pauseSunButton = new QPushButton(QString::fromUtf8("暂停太阳旋转"), panel);
    m_pauseSunButton->setCheckable(true);
    m_pauseSunButton->setChecked(m_sunPaused);
    m_pauseSunButton->setToolTip(
        QString::fromUtf8("冻结太阳角度，便于同一光照方向下比较不同诊断视图"));
    layout->addWidget(m_pauseSunButton);

    layout->addSpacing(8);
    m_debugHintLabel = new QLabel(panel);
    m_debugHintLabel->setWordWrap(true);
    m_debugHintLabel->setStyleSheet("QLabel { color: #555555; }");
    layout->addWidget(m_debugHintLabel);
    layout->addStretch(1);

    m_debugDock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, m_debugDock);
    m_debugDock->hide();
    updateDebugHint();
}

void YalnMainWin::buildSplitPanel(QWidget* parent)
{
    QDockWidget* dock = new QDockWidget(QString::fromUtf8("分屏对比 · 属性"), parent);
    dock->setObjectName("splitDock");
    dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);

    QWidget* panel = new QWidget(dock);
    QVBoxLayout* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(6, 6, 6, 6);

    m_splitToggle = new QPushButton(QString::fromUtf8("启用分屏对比"), panel);
    m_splitToggle->setCheckable(true);
    m_splitToggle->setObjectName("splitToggle");
    panelLayout->addWidget(m_splitToggle);

    m_splitTree = new QTreeWidget(panel);
    m_splitTree->setColumnCount(2);
    m_splitTree->setHeaderLabels({ QString::fromUtf8("属性"), QString::fromUtf8("值") });
    m_splitTree->setRootIsDecorated(true);
    m_splitTree->setObjectName("splitTree");

    QTreeWidgetItem* leftRoot = new QTreeWidgetItem(m_splitTree,
        { QString::fromUtf8("左侧视图") });
    QTreeWidgetItem* rightRoot = new QTreeWidgetItem(m_splitTree,
        { QString::fromUtf8("右侧视图") });
    leftRoot->setExpanded(true);
    rightRoot->setExpanded(true);

    struct ModeEntryHelper { YalnRenderMode mode; QString label; };
    auto addModeRow = [this](QTreeWidgetItem* root, const QString& label, QComboBox** out) {
        QTreeWidgetItem* row = new QTreeWidgetItem(root, { label });
        QComboBox* combo = new QComboBox(m_splitTree);
        const ModeEntryHelper entries[] = {
            { YalnRenderMode::Normal,        QString::fromUtf8("正常渲染") },
            { YalnRenderMode::WhiteModel,    QString::fromUtf8("白膜渲染") },
            { YalnRenderMode::Wireframe,     QString::fromUtf8("网格渲染") },
            { YalnRenderMode::WhiteAndWire,  QString::fromUtf8("白膜+网格") },
            { YalnRenderMode::NormalAndWire, QString::fromUtf8("正常+网格") },
        };
        for (const auto& e : entries)
        {
            combo->addItem(e.label, static_cast<int>(e.mode));
        }
        m_splitTree->setItemWidget(row, 1, combo);
        *out = combo;
    };

    addModeRow(leftRoot, QString::fromUtf8("渲染模式"), &m_leftModeCombo);
    addModeRow(rightRoot, QString::fromUtf8("渲染模式"), &m_rightModeCombo);

    // 默认：左侧正常渲染、右侧白膜渲染，突出对比效果
    m_leftModeCombo->setCurrentIndex(static_cast<int>(YalnRenderMode::Normal));
    m_rightModeCombo->setCurrentIndex(static_cast<int>(YalnRenderMode::WhiteModel));

    panelLayout->addWidget(m_splitTree, 1);
    dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dock);
    dock->hide();
}

void YalnMainWin::connectSignals()
{
    QAction* resetAction = findChild<QAction*>("resetAction");
    QAction* exitAction = findChild<QAction*>("exitAction");
    QAction* loadAction = findChild<QAction*>("loadSceneAction");
    QAction* loadModelAction = findChild<QAction*>("loadModelAction");
    QAction* demoAction = findChild<QAction*>("demoAction");
    QAction* sunPeriodAction = findChild<QAction*>("sunPeriodAction");
    QAction* aboutAction = findChild<QAction*>("aboutAction");

    connect(resetAction, &QAction::triggered, m_viewer, &QtViewer::resetTransform);

    connect(loadAction, &QAction::triggered, this, &YalnMainWin::onLoadVillage);
    connect(loadModelAction, &QAction::triggered, this, &YalnMainWin::onLoadModel);
    connect(sunPeriodAction, &QAction::triggered, this, &YalnMainWin::onConfigureSun);
    connect(m_modeGroup, &QActionGroup::triggered,
            this, &YalnMainWin::onRenderModeTriggered);
    connect(m_axisCornerGroup, &QActionGroup::triggered,
            this, &YalnMainWin::onAxisGizmoCornerChanged);
    QAction* shadowAction = findChild<QAction*>("shadowAction");
    connect(shadowAction, &QAction::toggled, this, &YalnMainWin::onToggleShadow);
    connect(m_shadowResGroup, &QActionGroup::triggered,
            this, &YalnMainWin::onShadowResolutionChanged);

    // ---- 渲染诊断：菜单与按钮面板共用同一套状态 ----
    connect(m_debugViewGroup, &QActionGroup::triggered,
            this, &YalnMainWin::onDebugViewTriggered);
    connect(m_debugButtonGroup, QOverload<int>::of(&QButtonGroup::idClicked),
            this, &YalnMainWin::onDebugViewButtonClicked);
    QAction* debugPanelAction = findChild<QAction*>("debugPanelAction");
    connect(debugPanelAction, &QAction::toggled,
            this, &YalnMainWin::onToggleDebugPanel);
    // 点击停靠面板自带关闭按钮时同步菜单勾选状态
    if (m_debugDock != nullptr)
    {
        connect(m_debugDock, &QDockWidget::visibilityChanged, this, [debugPanelAction](bool visible) {
            if (debugPanelAction != nullptr)
            {
                QSignalBlocker blocker(debugPanelAction);
                debugPanelAction->setChecked(visible);
            }
        });
    }
    connect(m_shadowToggleButton, &QPushButton::toggled,
            this, &YalnMainWin::onToggleShadow);
    connect(m_adaptiveShadowButton, &QPushButton::toggled,
            this, &YalnMainWin::onToggleAdaptiveShadow);
    connect(m_pauseSunButton, &QPushButton::toggled,
            this, &YalnMainWin::onTogglePauseSun);

    // ---- 相机切换与路径漫游设置 ----
    connect(m_cameraGroup, &QActionGroup::triggered,
            this, &YalnMainWin::onCameraTriggered);
    connect(m_viewer, &QtViewer::cameraChanged, this, [this](int index) {
        for (QAction* action : m_cameraGroup->actions())
        {
            if (action->data().toInt() == index)
            {
                QSignalBlocker blocker(action);
                action->setChecked(true);
            }
        }
        refreshPathSettings();
        updatePathStatus();
        for (const auto& entry : m_viewer->cameras())
        {
            if (static_cast<int>(&entry - m_viewer->cameras().data()) == index)
            {
                showStatus(QString::fromUtf8("已切换相机：%1")
                               .arg(QString::fromUtf8(entry.name.data())));
                break;
            }
        }
    });
    connect(m_viewer, &QtViewer::focusPointPicked, this,
            [this](float x, float y, float z) {
                showStatus(QString::fromUtf8("相机视点已设为 (%1, %2, %3)")
                               .arg(x, 0, 'f', 2).arg(y, 0, 'f', 2).arg(z, 0, 'f', 2));
            });
    connect(m_viewer, &QtViewer::pathPlaybackChanged,
            this, &YalnMainWin::onPathPlaybackChanged);

    QAction* pathPanelAction = findChild<QAction*>("pathPanelAction");
    connect(pathPanelAction, &QAction::toggled,
            this, &YalnMainWin::onTogglePathPanel);
    if (m_pathDock != nullptr)
    {
        connect(m_pathDock, &QDockWidget::visibilityChanged, this,
                [pathPanelAction](bool visible) {
                    if (pathPanelAction != nullptr)
                    {
                        QSignalBlocker blocker(pathPanelAction);
                        pathPanelAction->setChecked(visible);
                    }
                });
    }
    QAction* farRenderAction = findChild<QAction*>("farRenderAction");
    connect(farRenderAction, &QAction::toggled,
            this, &YalnMainWin::onToggleFarRender);
    QAction* doubleClickFocusAction = findChild<QAction*>("doubleClickFocusAction");
    connect(doubleClickFocusAction, &QAction::toggled,
            this, &YalnMainWin::onToggleDoubleClickFocus);

    connect(m_pathPlayButton, &QPushButton::clicked, this, [this]() {
        YalnPathCamera* path = m_viewer->pathCamera();
        if (path == nullptr)
        {
            return;
        }
        if (!path->isPlaying())
        {
            if (path->waypointCount() < 2)
            {
                showStatus(QString::fromUtf8("请至少添加两个路径点后再播放"));
                return;
            }
            // 播放时自动切换到路径相机，否则 update 不会被调用
            const auto& cameras = m_viewer->cameras();
            for (std::size_t i = 0; i < cameras.size(); ++i)
            {
                if (cameras[i].camera.get() == path)
                {
                    m_viewer->setActiveCamera(static_cast<int>(i));
                    break;
                }
            }
        }
        m_viewer->setPathPlaying(!path->isPlaying());
    });
    connect(m_pathResetButton, &QPushButton::clicked, this, [this]() {
        if (YalnPathCamera* path = m_viewer->pathCamera())
        {
            path->seekToStart();
            refreshPathWaypointList();
            showStatus(QString::fromUtf8("路径相机已回到起点"));
        }
    });
    connect(m_pathLoopCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_updatingPathUi) return;
        if (YalnPathCamera* path = m_viewer->pathCamera())
        {
            path->setLooping(checked);
        }
    });
    connect(m_pathLinearSpeedSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) {
                if (m_updatingPathUi) return;
                if (YalnPathCamera* path = m_viewer->pathCamera())
                    path->setLinearSpeed(static_cast<float>(v));
            });
    connect(m_pathAngularSpeedSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double v) {
                if (m_updatingPathUi) return;
                if (YalnPathCamera* path = m_viewer->pathCamera())
                    path->setAngularSpeed(static_cast<float>(v));
            });
    for (QDoubleSpinBox* spin : m_angVelSpins)
    {
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, [this]() {
                    if (m_updatingPathUi) return;
                    if (YalnPathCamera* path = m_viewer->pathCamera())
                    {
                        path->setAngularVelocityQuat(YalnQuat(
                            static_cast<float>(m_angVelSpins[0]->value()),
                            static_cast<float>(m_angVelSpins[1]->value()),
                            static_cast<float>(m_angVelSpins[2]->value()),
                            static_cast<float>(m_angVelSpins[3]->value())));
                    }
                });
    }

    connect(m_pathCaptureButton, &QPushButton::clicked, this, [this]() {
        m_viewer->addWaypointFromCurrentView();
    });
    connect(m_pathPickButton, &QPushButton::toggled, this, [this](bool enabled) {
        m_viewer->setWaypointPickMode(enabled);
    });
    connect(m_viewer, &QtViewer::waypointPickModeChanged, this, [this](bool enabled) {
        if (m_pathPickButton != nullptr)
        {
            QSignalBlocker blocker(m_pathPickButton);
            m_pathPickButton->setChecked(enabled);
        }
        showStatus(enabled
            ? QString::fromUtf8("点选捕获已开启：左键点击模型表面添加路径点（按 P 退出）")
            : QString::fromUtf8("点选捕获已关闭"));
    });
    connect(m_viewer, &QtViewer::pathWaypointCaptured, this, [this](int index) {
        refreshPathWaypointList();
        if (m_waypointList != nullptr && index >= 0 &&
            index < m_waypointList->count())
        {
            m_waypointList->setCurrentRow(index);
        }
        if (YalnPathCamera* path = m_viewer->pathCamera())
        {
            if (index >= 0 && static_cast<std::size_t>(index) < path->waypointCount())
            {
                const YalnPathWaypoint& wp = path->waypoints()[static_cast<std::size_t>(index)];
                showStatus(QString::fromUtf8("已捕获路径点 #%1：pos(%2, %3, %4)  q(%5, %6, %7, %8)")
                    .arg(index)
                    .arg(wp.position.x, 0, 'f', 2)
                    .arg(wp.position.y, 0, 'f', 2)
                    .arg(wp.position.z, 0, 'f', 2)
                    .arg(wp.orientation.w(), 0, 'f', 3)
                    .arg(wp.orientation.x(), 0, 'f', 3)
                    .arg(wp.orientation.y(), 0, 'f', 3)
                    .arg(wp.orientation.z(), 0, 'f', 3));
            }
        }
    });
    connect(m_pathInsertButton, &QPushButton::clicked, this, [this]() {
        const int row = m_waypointList != nullptr ? m_waypointList->currentRow() : -1;
        const std::size_t index = (row >= 0)
            ? static_cast<std::size_t>(row + 1)
            : (m_viewer->pathCamera() ? m_viewer->pathCamera()->waypointCount() : 0);
        showWaypointDialog(index, true);
    });
    connect(m_pathEditButton, &QPushButton::clicked, this, [this]() {
        const int row = m_waypointList != nullptr ? m_waypointList->currentRow() : -1;
        if (row >= 0)
        {
            showWaypointDialog(static_cast<std::size_t>(row), false);
        }
    });
    connect(m_waypointList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem*) {
                const int row = m_waypointList->currentRow();
                if (row >= 0)
                {
                    showWaypointDialog(static_cast<std::size_t>(row), false);
                }
            });
    connect(m_waypointList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_waypointList == nullptr || m_viewer->pathCamera() == nullptr) return;
        const std::size_t count = m_viewer->pathCamera()->waypointCount();
        m_pathEditButton->setEnabled(row >= 0);
        m_pathRemoveButton->setEnabled(row >= 0);
        m_pathUpButton->setEnabled(row > 0);
        m_pathDownButton->setEnabled(row >= 0 && row + 1 < static_cast<int>(count));
    });
    connect(m_pathRemoveButton, &QPushButton::clicked, this, [this]() {
        YalnPathCamera* path = m_viewer->pathCamera();
        const int row = m_waypointList != nullptr ? m_waypointList->currentRow() : -1;
        if (path != nullptr && row >= 0)
        {
            path->removeWaypoint(static_cast<std::size_t>(row));
            refreshPathWaypointList();
        }
    });
    connect(m_pathUpButton, &QPushButton::clicked, this, [this]() {
        YalnPathCamera* path = m_viewer->pathCamera();
        const int row = m_waypointList != nullptr ? m_waypointList->currentRow() : -1;
        if (path != nullptr && row > 0)
        {
            path->moveWaypoint(static_cast<std::size_t>(row),
                               static_cast<std::size_t>(row - 1));
            refreshPathWaypointList();
            m_waypointList->setCurrentRow(row - 1);
        }
    });
    connect(m_pathDownButton, &QPushButton::clicked, this, [this]() {
        YalnPathCamera* path = m_viewer->pathCamera();
        const int row = m_waypointList != nullptr ? m_waypointList->currentRow() : -1;
        if (path != nullptr && row >= 0 &&
            row + 1 < static_cast<int>(path->waypointCount()))
        {
            path->moveWaypoint(static_cast<std::size_t>(row),
                               static_cast<std::size_t>(row + 1));
            refreshPathWaypointList();
            m_waypointList->setCurrentRow(row + 1);
        }
    });
    connect(m_pathClearButton, &QPushButton::clicked, this, [this]() {
        if (YalnPathCamera* path = m_viewer->pathCamera())
        {
            m_viewer->setPathPlaying(false);
            path->clearWaypoints();
            refreshPathWaypointList();
            showStatus(QString::fromUtf8("已清空路径点"));
        }
    });
    connect(m_pathImportButton, &QPushButton::clicked, this, [this]() {
        const QString file = QFileDialog::getOpenFileName(
            this, QString::fromUtf8("导入路径"),
            QDir::currentPath(), QString::fromUtf8("路径文件 (*.json);;所有文件 (*)"));
        if (!file.isEmpty())
        {
            importPathFile(file);
        }
    });
    connect(m_pathExportButton, &QPushButton::clicked, this, [this]() {
        YalnPathCamera* path = m_viewer != nullptr ? m_viewer->pathCamera() : nullptr;
        if (path == nullptr)
        {
            return;
        }
        const QString file = QFileDialog::getSaveFileName(
            this, QString::fromUtf8("导出路径"),
            QDir::currentPath() + "/village_tour_path.json",
            QString::fromUtf8("路径文件 (*.json);;所有文件 (*)"));
        if (file.isEmpty())
        {
            return;
        }
        YalnPathDocument doc;
        doc.waypoints = path->waypoints();
        doc.linearSpeed = path->linearSpeed();
        doc.angularSpeedDeg = path->angularSpeedDeg();
        doc.angularVelocity = path->angularVelocityQuat();
        doc.looping = path->isLooping();
        QString error;
        if (YalnPathIO::saveFile(file, doc, &error))
        {
            showStatus(QString::fromUtf8("已导出路径：%1（%2 个路径点）")
                           .arg(file).arg(static_cast<int>(doc.waypoints.size())));
        }
        else
        {
            QMessageBox::warning(this, QString::fromUtf8("导出路径失败"), error);
        }
    });

    // ---- 分屏对比 ----
    QAction* splitAction = findChild<QAction*>("splitAction");
    connect(splitAction, &QAction::toggled, this, &YalnMainWin::onToggleSplit);
    connect(m_splitToggle, &QPushButton::toggled, this, &YalnMainWin::onToggleSplit);
    connect(m_viewer, &QtViewer::splitRatioChanged,
            this, &YalnMainWin::onSplitMoved);
    connect(m_leftModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &YalnMainWin::onSplitModeChanged);
    connect(m_rightModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &YalnMainWin::onSplitModeChanged);

    connect(demoAction, &QAction::triggered, [this]() {
        if (!m_viewer->isInitialized() || m_viewer->scene()->isEmpty())
        {
            showStatus("请先加载场景");
            return;
        }
        applyRenderExtensionDemo();
        // demo 改写了材质，刷新原始材质快照
        if (m_modeController)
        {
            m_modeController->refreshScene();
        }
        showStatus(QString::fromUtf8("已应用材质/管线示例"));
    });

    connect(exitAction, &QAction::triggered, this, &YalnMainWin::onQuit);
    connect(aboutAction, &QAction::triggered, this, &YalnMainWin::onAbout);

    // ---- ESC 退出 ----
    // QtViewer 的 keyPressEvent 会 accept 按键事件，导致 QShortcut 收不到，
    // 因此以 QtViewer 发出的 escapePressed 信号为主（覆盖 viewer 有焦点的情况），
    // QShortcut 作为 viewer 无焦点时的兜底。
    connect(m_viewer, &QtViewer::escapePressed, this, &YalnMainWin::onQuit);
    QShortcut* escShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escShortcut->setContext(Qt::ApplicationShortcut);
    connect(escShortcut, &QShortcut::activated, this, &YalnMainWin::onQuit);

    // ---- FPS / 状态信号 ----
    m_fpsTimer.start();
    connect(m_viewer, &QtViewer::frameRendered, this,
            [this](int frameCount) {
                if (m_fpsTimer.elapsed() >= 1000)
                {
                    int fps = frameCount - m_lastFrameCount;
                    m_lastFrameCount = frameCount;
                    m_fpsTimer.restart();
                    const YalnView::DrawStats stats = m_viewer->drawStats();
                    const bool skipped = m_viewer->isFarRenderSkipped();
                    showStatus(QString("Frame: %1 | FPS: %2 | Draw: %3/%4 | Culled: %5%6")
                                   .arg(frameCount).arg(fps)
                                   .arg(skipped ? 0 : stats.visible)
                                   .arg(skipped ? 0 : stats.instances)
                                   .arg(skipped ? 0 : stats.culled)
                                   .arg(skipped ? QString::fromUtf8(" | 远距跳过渲染")
                                                : QString()));
                    updatePathStatus();
                }
            });

    connect(m_viewer, &QtViewer::vulkanInitialized, this, [this](bool success) {
        showStatus(success ? QString::fromUtf8("Vulkan 初始化成功")
                           : QString::fromUtf8("Vulkan 初始化失败"));
    });
    connect(m_viewer, &QtViewer::errorOccurred, this, [this](const QString& error) {
        showStatus(QString("Error: %1").arg(error));
    });

    // ---- 模型编辑系统 ----
    QAction* editModeAction = findChild<QAction*>("editModeAction");
    QAction* editPanelAction = findChild<QAction*>("editPanelAction");
    connect(editModeAction, &QAction::toggled, this, &YalnMainWin::onToggleEditMode);
    connect(m_editModeButton, &QPushButton::toggled, this, &YalnMainWin::onToggleEditMode);
    connect(m_editToolActionGroup, &QActionGroup::triggered, this, [this](QAction* action) {
        m_viewer->setActiveEditTool(action->data().toString().toStdString());
        refreshEditUi();
    });
    connect(m_editToolGroup, QOverload<int>::of(&QButtonGroup::idClicked),
            this, &YalnMainWin::onEditToolTriggered);
    connect(m_editPickerGroup, QOverload<int>::of(&QButtonGroup::idClicked),
            this, &YalnMainWin::onEditPickerTriggered);
    for (QCheckBox* check : m_editTargetChecks)
    {
        connect(check, &QCheckBox::toggled, this, &YalnMainWin::onEditTargetChanged);
    }
    connect(m_editSnapSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double value) {
                m_viewer->setEditSnapStep(static_cast<float>(value));
            });
    connect(m_editUndoButton, &QPushButton::clicked, m_viewer, &QtViewer::undoEdit);
    connect(m_editRedoButton, &QPushButton::clicked, m_viewer, &QtViewer::redoEdit);
    connect(m_editDeleteButton, &QPushButton::clicked, m_viewer, &QtViewer::deleteEditSelection);
    connect(m_editCancelButton, &QPushButton::clicked, m_viewer, &QtViewer::cancelEditInteraction);
    connect(findChild<QAction*>("editUndoAction"), &QAction::triggered,
            m_viewer, &QtViewer::undoEdit);
    connect(findChild<QAction*>("editRedoAction"), &QAction::triggered,
            m_viewer, &QtViewer::redoEdit);
    connect(findChild<QAction*>("editDeleteAction"), &QAction::triggered,
            m_viewer, &QtViewer::deleteEditSelection);
    connect(editPanelAction, &QAction::toggled, m_editDock, &QDockWidget::setVisible);
    connect(m_editDock, &QDockWidget::visibilityChanged, this, [editPanelAction](bool visible) {
        if (editPanelAction != nullptr)
        {
            QSignalBlocker blocker(editPanelAction);
            editPanelAction->setChecked(visible);
        }
    });
    connect(m_viewer, &QtViewer::editModeChanged,
            this, &YalnMainWin::onToggleEditMode);
    connect(m_viewer, &QtViewer::editToolChanged,
            this, &YalnMainWin::refreshEditUi);
    connect(m_viewer, &QtViewer::editStateChanged,
            this, &YalnMainWin::onEditStateChanged);
    connect(m_viewer, &QtViewer::editMessage,
            this, &YalnMainWin::onEditMessage);
}

void YalnMainWin::onQuit()
{
    close();
}

void YalnMainWin::onConfigureSun()
{
    if (!m_viewer->isInitialized())
    {
        showStatus("请先初始化渲染器");
        return;
    }

    std::shared_ptr<YalnSunLightNode> sunNode = findSunNode();
    if (!sunNode)
    {
        showStatus(QString::fromUtf8("当前场景没有太阳平行光节点"));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QString::fromUtf8("太阳旋转设置"));
    auto* form = new QFormLayout(&dlg);

    auto* periodSpin = new QDoubleSpinBox(&dlg);
    periodSpin->setRange(0.0, 3600.0);
    periodSpin->setDecimals(1);
    periodSpin->setSuffix(QString::fromUtf8(" 秒/圈"));
    periodSpin->setValue(static_cast<double>(sunNode->period()));
    form->addRow(QString::fromUtf8("旋转周期（0 = 暂停）"), periodSpin);

    auto* dirCombo = new QComboBox(&dlg);
    dirCombo->addItem(QString::fromUtf8("逆时针（CCW）"),
                      static_cast<int>(YalnRotationDirection::CounterClockwise));
    dirCombo->addItem(QString::fromUtf8("顺时针（CW）"),
                      static_cast<int>(YalnRotationDirection::Clockwise));
    dirCombo->setCurrentIndex(
        sunNode->rotationDirection() == YalnRotationDirection::CounterClockwise ? 0 : 1);
    form->addRow(QString::fromUtf8("绕轴方向"), dirCombo);

    auto* axisRow = new QHBoxLayout();
    auto* axSpin = new QDoubleSpinBox(&dlg);
    auto* aySpin = new QDoubleSpinBox(&dlg);
    auto* azSpin = new QDoubleSpinBox(&dlg);
    for (auto* spin : { axSpin, aySpin, azSpin })
    {
        spin->setRange(-10.0, 10.0);
        spin->setDecimals(2);
    }
    const Eigen::Vector3f axis = sunNode->rotationAxis();
    axSpin->setValue(axis.x());
    aySpin->setValue(axis.y());
    azSpin->setValue(axis.z());
    axisRow->addWidget(axSpin);
    axisRow->addWidget(aySpin);
    axisRow->addWidget(azSpin);
    form->addRow(QString::fromUtf8("旋转轴向量 (X, Y, Z)"), axisRow);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, &dlg);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted)
    {
        return;
    }

    const float newPeriod = static_cast<float>(periodSpin->value());
    m_sunPeriodBackup = newPeriod > 0.0f ? newPeriod : 60.0f;
    sunNode->setPeriod(m_sunPaused ? 0.0f : newPeriod);
    sunNode->setRotationDirection(
        static_cast<YalnRotationDirection>(dirCombo->currentData().toInt()));
    sunNode->setRotationAxis(Eigen::Vector3f(
        static_cast<float>(axSpin->value()),
        static_cast<float>(aySpin->value()),
        static_cast<float>(azSpin->value())));

    showStatus(QString::fromUtf8("太阳：%1 秒/圈，%2，轴 (%3, %4, %5)")
        .arg(periodSpin->value(), 0, 'f', 1)
        .arg(dirCombo->currentText())
        .arg(axSpin->value(), 0, 'f', 2)
        .arg(aySpin->value(), 0, 'f', 2)
        .arg(azSpin->value(), 0, 'f', 2));
}

void YalnMainWin::onAbout()
{
    QMessageBox::about(this, "About Yaln Vulkan Viewer",
        "<h3>Yaln Vulkan Viewer</h3>"
        "<p>Qt Widget-based Vulkan renderer.</p>"
        "<p><b>Controls:</b><br>"
        "- Left Mouse: Orbit camera<br>"
        "- Right Mouse: Pan camera<br>"
        "- Middle Mouse / Scroll: Zoom<br>"
        "- WASD: Move camera / QE: Up-Down<br>"
        "- R: Reset view<br>"
        "- ESC: Exit</p>"
        "<p><b>Render modes</b> (View menu): Normal / WhiteModel / Wireframe / "
        "WhiteAndWire / NormalAndWire</p>");
}

void YalnMainWin::ensureVillageMaterials()
{
    if (m_villageMats.ready)
    {
        return;   // 纹理/材质常驻渲染器，重复加载复用
    }

    auto createTex = [this](const YalnProcTexture& tex) {
        YalnTextureDesc desc;
        desc.width         = tex.width;
        desc.height        = tex.height;
        desc.pixels        = tex.rgba.data();
        desc.pixelByteSize = tex.rgba.size();
        return m_viewer->createTexture(desc);
    };

    m_villageMats.plaster   = createTex(yalnproc::makePlaster());
    m_villageMats.roofTiles = createTex(yalnproc::makeRoofTiles());
    m_villageMats.grass     = createTex(yalnproc::makeGrass());
    m_villageMats.dirt      = createTex(yalnproc::makeDirt());
    m_villageMats.wood      = createTex(yalnproc::makeWood());
    m_villageMats.bark      = createTex(yalnproc::makeBark());
    m_villageMats.stone     = createTex(yalnproc::makeStone());
    m_villageMats.water     = createTex(yalnproc::makeWater());
    m_villageMats.glass     = createTex(yalnproc::makeGlass());
    m_villageMats.leaf      = createTex(yalnproc::makeLeaf());

    // 材质创建辅助：无效纹理 → 槽 0 白色兜底（观感等同无贴图）
    auto makeMat = [this](const char* name, YalnTextureHandle tex,
                          float uvScale, float specStrength, float shininess) {
        YalnMaterialDesc desc;
        desc.name             = name;
        desc.albedoTexture    = tex.valid() ? tex : YALN_WHITE_TEXTURE;
        desc.uvScale          = uvScale;
        desc.specularStrength = specStrength;
        desc.shininess        = shininess;
        return m_viewer->createMaterial(desc);
    };

    // uvScale：贴图按面 0..1 映射，大面用高平铺密度；水面高光强、玻璃近镜面
    m_villageMats.groundMat   = makeMat("village.ground",    m_villageMats.grass,     14.0f, 0.5f, 16.0f);
    m_villageMats.waterMat    = makeMat("village.water",     m_villageMats.water,      6.0f, 2.5f, 96.0f);
    m_villageMats.wallMat     = makeMat("village.wall",      m_villageMats.plaster,    2.0f, 0.8f, 24.0f);
    m_villageMats.roofMat     = makeMat("village.roof",      m_villageMats.roofTiles,  2.0f, 0.8f, 28.0f);
    m_villageMats.flatRoofMat = makeMat("village.flatRoof",  m_villageMats.stone,      2.0f, 0.8f, 24.0f);
    m_villageMats.roadMat     = makeMat("village.road",      m_villageMats.dirt,       8.0f, 0.4f, 12.0f);
    m_villageMats.woodMat     = makeMat("village.wood",      m_villageMats.wood,       2.0f, 0.6f, 20.0f);
    m_villageMats.barkMat     = makeMat("village.bark",      m_villageMats.bark,       2.0f, 0.4f, 12.0f);
    m_villageMats.stoneMat    = makeMat("village.stone",     m_villageMats.stone,      3.0f, 0.7f, 20.0f);
    m_villageMats.glassMat    = makeMat("village.glass",     m_villageMats.glass,      1.0f, 3.0f, 128.0f);
    m_villageMats.leafMat     = makeMat("village.leaf",      m_villageMats.leaf,       2.0f, 0.5f, 16.0f);

    m_villageMats.ready = true;
    showStatus(QString::fromUtf8("村庄纹理/材质已就绪"));
}

void YalnMainWin::registerModelLoaders()
{
    YalnModelManager& manager = YalnModelManager::instance();

    // 幂等：已在构造时注册一次即可；后续调用不重复注册
    static bool registered = false;
    if (registered)
    {
        return;
    }
    registered = true;

    manager.registerLoader(std::make_unique<YalnObjModelLoader>());
    manager.setDefaultDirectory(
        std::filesystem::path("F:/YalnEngine_OpenCode_Proj/assets/models"));
}

void YalnMainWin::onLoadModel()
{
    if (!m_viewer->isInitialized())
    {
        showStatus("Vulkan 未初始化");
        return;
    }

    YalnModelManager& manager = YalnModelManager::instance();
    const QString startDir = QString::fromStdString(manager.defaultDirectory().string());
    const QString fileName = QFileDialog::getOpenFileName(
        this,
        QString::fromUtf8("选择模型文件"),
        startDir,
        QString::fromStdString(manager.fileDialogFilter()));
    if (fileName.isEmpty())
    {
        return;
    }
    loadModelFile(fileName);
}

void YalnMainWin::setupPersistentLighting()
{
    // 常驻灯光挂在场景主 root 上，独立于模型场景 root：
    // 加载/切换任意模型都只替换模型子根，太阳灯与环境光始终保留，
    // 因此阴影与太阳图标对任何模型都可用。
    auto* scene = m_viewer->scene().get();

    auto ambient = std::make_shared<YalnAmbientLight>();
    ambient->setColor(glm::vec3(0.58f, 0.65f, 0.78f));
    ambient->setIntensity(0.55f);
    scene->addLight(std::move(ambient));

    // 太阳平行光：YalnSunLightNode 自带周期旋转，默认 60 秒/圈，绕 Y 轴
    auto sun = std::make_shared<YalnSunLightNode>("sun.orbit");
    sun->setPeriod(60.0f);
    sun->setSunColor(glm::vec3(1.00f, 0.96f, 0.88f));
    sun->setSunIntensity(0.9f);
    scene->root()->addChild(std::move(sun));
}

void YalnMainWin::attachAssetLights(const std::vector<std::shared_ptr<YalnLight>>& lights)
{
    // 资产附带的局部灯挂到模型场景 root 下，随模型一起切换；
    // 过滤掉方向光与环境光，避免与常驻太阳灯形成双方向光导致阴影光源歧义。
    auto modelRoot = m_viewer->scene()->modelRoot();
    if (!modelRoot)
    {
        return;
    }
    std::uint32_t seq = 0;
    for (const auto& light : lights)
    {
        if (!light || light->type() == YalnLightType::Directional ||
            light->type() == YalnLightType::Ambient)
        {
            continue;
        }
        modelRoot->addChild(std::make_shared<YalnLightNode>(
            light, "__asset_light_" + std::to_string(seq++)));
    }
}

void YalnMainWin::fitShadowToScene()
{
    // 阴影正交范围必须覆盖当前模型：村庄跨度 ~10 单位，而导入的城市模型
    // 可达数百单位；固定 orthoExtent=30 会让大模型的绝大部分落在阴影图之外。
    // 同时保留一份「固定范围」对照配置，便于在诊断面板中复现该问题。
    // m_shadowConfig 只存基础配置（不叠加诊断偏置覆盖），可安全作为拟合基准。
    YalnShadowConfig fitted = m_shadowConfig;
    glm::vec3 bMin, bMax;
    if (m_viewer->scene()->worldBounds(bMin, bMax))
    {
        YalnShadowConfig::fitToBounds(bMin, bMax, fitted);
    }
    m_fittedShadowConfig = fitted;

    m_fixedShadowConfig = fitted;
    m_fixedShadowConfig.orthoExtent = 30.0f;
    m_fixedShadowConfig.focusCenter = glm::vec3(0.0f, 0.0f, 1.0f);
    m_fixedShadowConfig.normalBias  = 0.02f;

    applyShadowConfig();
}

void YalnMainWin::applyShadowConfig()
{
    // 单一合成入口：extent 模式 + 总开关/分辨率 + 诊断视图的偏置覆盖
    YalnShadowConfig cfg = m_adaptiveShadow ? m_fittedShadowConfig : m_fixedShadowConfig;
    cfg.enabled = m_shadowConfig.enabled;
    cfg.mapSize = m_shadowConfig.mapSize;
    if (m_debugView == YalnDebugView::ShadowNoBias)
    {
        cfg.depthBiasConstant = 0.0f;
        cfg.depthBiasSlope    = 0.0f;
    }
    // 不回写 m_shadowConfig：它只保存用户基础配置，避免诊断偏置覆盖被固化进
    // m_fittedShadowConfig/m_fixedShadowConfig 的后续拟合（如加载模型时）
    if (m_viewer != nullptr && m_viewer->isInitialized())
    {
        m_viewer->setShadowConfig(cfg);
    }
}

std::shared_ptr<YalnSunLightNode> YalnMainWin::findSunNode()
{
    if (m_viewer == nullptr || !m_viewer->isInitialized())
    {
        return nullptr;
    }
    std::shared_ptr<YalnSunLightNode> sunNode;
    std::function<void(const std::shared_ptr<YalnNode>&)> findSun =
        [&](const std::shared_ptr<YalnNode>& node) {
            if (!node || sunNode)
            {
                return;
            }
            if (auto sun = std::dynamic_pointer_cast<YalnSunLightNode>(node))
            {
                sunNode = std::move(sun);
                return;
            }
            for (const auto& child : node->children())
            {
                findSun(child);
            }
        };
    findSun(m_viewer->scene()->root());
    return sunNode;
}

void YalnMainWin::loadModelFile(const QString& fileName)
{
    if (!m_viewer->isInitialized())
    {
        showStatus("Vulkan 未初始化");
        return;
    }

    YalnModelManager& manager = YalnModelManager::instance();
    const std::filesystem::path modelPath(fileName.toStdWString());
    IYalnModelLoader* loader = manager.loaderFor(modelPath);
    if (loader == nullptr)
    {
        showStatus(QString::fromUtf8("不支持的模型格式: %1")
                       .arg(QString::fromStdString(modelPath.extension().string())));
        return;
    }

    showStatus(QString::fromUtf8("正在加载模型: %1 ...")
                   .arg(QString::fromStdString(modelPath.filename().string())));
    QApplication::processEvents();

    // 只清模型场景子根 + 网格库，保留主 root 上的太阳灯等常驻节点
    m_viewer->clearModelScene();
    m_viewer->editSystem()->clearHistory();
    YalnMeshLibrary* meshes = m_viewer->meshLibrary();
    if (meshes == nullptr)
    {
        showStatus("网格库不可用");
        return;
    }
    meshes->clear();

    YalnModelLoadContext context(*m_viewer);
    std::string error;
    YalnModelAsset asset = loader->load(modelPath, context, error);
    if (asset.empty())
    {
        showStatus(QString::fromUtf8("模型加载失败: %1")
                       .arg(QString::fromStdString(error)));
        return;
    }

    // 支持可选命令行 --fit-camera=0 关闭自动取景（默认开启）
    const QStringList args = QApplication::arguments();
    const bool fitCamera = !args.contains("--no-fit-camera");
    if (fitCamera && asset.cameraHint.valid)
    {
        YalnCameraPtr camera = m_viewer->camera();
        if (camera)
        {
            camera->setPosition(asset.cameraHint.position);
            camera->setTarget(asset.cameraHint.target);
            camera->setUp(asset.cameraHint.up);

            // 同步投影深度范围：大尺度模型（如米制城市）需要更远的 far，
            // 否则整个模型落在远裁剪面之外、被视锥剔除（表现为看不到模型）。
            // 正交相机的 far 由 QtViewer::updateClipPlanes() 按包围盒动态计算，
            // 此处只更新宽高比，避免 setPerspective 按 near 平面压缩正交视野。
            const float aspect = (m_viewer->height() > 0)
                ? static_cast<float>(m_viewer->width()) / static_cast<float>(m_viewer->height())
                : 1280.0f / 800.0f;
            if (dynamic_cast<YalnOrthoCamera*>(camera.get()) != nullptr)
            {
                camera->setAspectRatio(aspect);
            }
            else
            {
                camera->setPerspective(45.0f, aspect,
                                       asset.cameraHint.nearPlane,
                                       asset.cameraHint.farPlane);
            }
        }
    }

    m_viewer->scene()->setModelRoot(std::move(asset.root));
    attachAssetLights(asset.lights);

    if (!m_viewer->rebuildScene())
    {
        showStatus(QString::fromUtf8("模型 GPU 缓冲构建失败"));
        return;
    }
    fitShadowToScene();

    if (m_modeController)
    {
        m_modeController->refreshScene();
        m_modeController->setMode(m_modeController->mode());
    }

    showStatus(QString::fromUtf8("已加载 %1：%2 网格 / %3 三角面")
                   .arg(QString::fromStdString(std::string(loader->name())))
                   .arg(asset.meshCount)
                   .arg(asset.triangleCount));
}

void YalnMainWin::onLoadVillage()
{
    if (!m_viewer->isInitialized())
    {
        showStatus("Vulkan 未初始化");
        return;
    }

    // 只清模型场景（waitIdle + 释放旧 GPU 缓冲），保留主 root 常驻灯光；
    // 随后清空网格库——此刻旧模型树已销毁，不存在仍引用旧网格的绘制项。
    m_viewer->clearModelScene();
    m_viewer->editSystem()->clearHistory();

    YalnMeshLibrary* meshes = m_viewer->meshLibrary();
    if (meshes == nullptr)
    {
        showStatus("网格库不可用");
        return;
    }
    meshes->clear();

    ensureVillageMaterials();
    YalnSceneAsset asset = YalnSceneFactory::createVillage(*meshes, &m_villageMats);
    if (!asset.root)
    {
        showStatus("场景构建失败");
        return;
    }

    m_viewer->scene()->setModelRoot(std::move(asset.root));
    attachAssetLights(asset.lights);

    if (!m_viewer->rebuildScene())
    {
        showStatus(QString::fromUtf8("场景 GPU 缓冲构建失败"));
        return;
    }
    fitShadowToScene();

    // 模式控制器重新采集 drawable 与原始材质
    if (m_modeController)
    {
        m_modeController->refreshScene();
        // 保持当前选中的模式（重新应用到新场景）
        m_modeController->setMode(m_modeController->mode());
    }

    showStatus(QString::fromUtf8("场景已加载"));
}

void YalnMainWin::onRenderModeTriggered(QAction* action)
{
    if (action == nullptr || !m_modeController)
    {
        return;
    }

    bool ok = false;
    const int raw = action->data().toInt(&ok);
    if (!ok)
    {
        return;
    }

    const YalnRenderMode mode = static_cast<YalnRenderMode>(raw);
    if (m_modeController->setMode(mode))
    {
        showStatus(QString::fromUtf8("渲染模式: %1")
                       .arg(QString::fromStdString(std::string(m_modeController->modeName()))));
    }
    else
    {
        // 切换失败：把勾选还原到当前实际模式
        for (QAction* a : m_modeGroup->actions())
        {
            if (a->data().toInt() == static_cast<int>(m_modeController->mode()))
            {
                a->setChecked(true);
                break;
            }
        }
    }
}

void YalnMainWin::onToggleSplit(bool enabled)
{
    m_splitEnabled = enabled;

    // 同步两个开关（菜单 / 面板按钮）的勾选状态，避免互相触发时失步
    QAction* splitAction = findChild<QAction*>("splitAction");
    if (splitAction != nullptr && splitAction->isChecked() != enabled)
    {
        QSignalBlocker blocker(splitAction);
        splitAction->setChecked(enabled);
    }
    if (m_splitToggle != nullptr && m_splitToggle->isChecked() != enabled)
    {
        QSignalBlocker blocker(m_splitToggle);
        m_splitToggle->setChecked(enabled);
    }

    QDockWidget* dock = findChild<QDockWidget*>("splitDock");
    if (dock != nullptr)
    {
        dock->setVisible(enabled);
    }

    m_splitHandle->setVisible(enabled);
    m_viewer->setSplitDragging(enabled, m_splitRatio);

    if (!enabled)
    {
        // 关闭分屏：从帧管线移除分屏配置，恢复整屏单遍渲染
        YalnForwardFramePipeline* fp =
            dynamic_cast<YalnForwardFramePipeline*>(m_viewer->framePipeline());
        if (fp != nullptr)
        {
            fp->clearSplit();
        }
        layoutSplitHandle();
        showStatus(QString::fromUtf8("分屏对比已关闭"));
        return;
    }

    // 开启分屏：把场景恢复为「正常渲染」，两侧外观完全由材质覆盖决定，
    // 这样全局渲染模式菜单不会与分屏模式互相干扰。
    if (m_modeController != nullptr)
    {
        m_modeController->setMode(YalnRenderMode::Normal);
    }
    applySplitConfig();
    layoutSplitHandle();
    showStatus(QString::fromUtf8("分屏对比已开启：拖动竖线调整位置，右侧属性树设置两侧模式"));
}

void YalnMainWin::onSplitMoved(float ratio)
{
    m_splitRatio = ratio;
    m_viewer->setSplitDragging(true, ratio);
    m_splitHandle->setRatio(ratio);
    layoutSplitHandle();
    applySplitConfig();
}

void YalnMainWin::onSplitModeChanged()
{
    if (!m_splitEnabled)
    {
        return;
    }
    applySplitConfig();
}

void YalnMainWin::applySplitConfig()
{
    YalnForwardFramePipeline* fp =
        dynamic_cast<YalnForwardFramePipeline*>(m_viewer->framePipeline());
    if (fp == nullptr || m_modeController == nullptr || m_leftModeCombo == nullptr ||
        m_rightModeCombo == nullptr)
    {
        showStatus(QString::fromUtf8("分屏不可用：帧策略不是 Forward 或未初始化"));
        return;
    }

    const YalnRenderMode leftMode =
        static_cast<YalnRenderMode>(m_leftModeCombo->currentData().toInt());
    const YalnRenderMode rightMode =
        static_cast<YalnRenderMode>(m_rightModeCombo->currentData().toInt());

    const YalnModeMaterialSet leftMat = m_modeController->materialsFor(leftMode);
    const YalnModeMaterialSet rightMat = m_modeController->materialsFor(rightMode);

    YalnSplitConfig config;
    config.enabled = true;
    config.splitX = m_splitRatio;

    auto copySet = [](const YalnModeMaterialSet& src, YalnMaterialOverride& dst) {
        dst.primary = src.primary;
        dst.overlayCount = src.overlayCount;
        for (std::uint8_t i = 0; i < src.overlayCount; ++i)
        {
            dst.overlays[i] = src.overlays[i];
        }
    };
    copySet(leftMat, config.left);
    copySet(rightMat, config.right);

    fp->setSplit(config);
}

void YalnMainWin::layoutSplitHandle()
{
    if (m_splitHandle == nullptr || m_viewerContainer == nullptr)
    {
        return;
    }
    const QRect host = m_viewerContainer->geometry();
    const int x = host.x() + static_cast<int>(m_splitRatio * host.width())
                  - m_splitHandle->width() / 2;
    m_splitHandle->setGeometry(x, host.y(), m_splitHandle->width(), host.height());
    m_splitHandle->raise();
}

void YalnMainWin::onAxisGizmoCornerChanged(QAction* action)
{
    if (action == nullptr || m_viewer == nullptr)
    {
        return;
    }
    YalnAxisGizmoConfig cfg;
    const int corner = action->data().toInt();
    cfg.corner = corner < 0
        ? YalnAxisGizmoCorner::None
        : static_cast<YalnAxisGizmoCorner>(corner);
    m_viewer->setAxisGizmo(cfg);
}

void YalnMainWin::onToggleShadow(bool enabled)
{
    m_shadowConfig.enabled = enabled;
    applyShadowConfig();

    // 同步菜单与诊断面板按钮（避免互相触发）
    QAction* shadowAction = findChild<QAction*>("shadowAction");
    if (shadowAction != nullptr)
    {
        QSignalBlocker blocker(shadowAction);
        shadowAction->setChecked(enabled);
    }
    if (m_shadowToggleButton != nullptr)
    {
        QSignalBlocker blocker(m_shadowToggleButton);
        m_shadowToggleButton->setChecked(enabled);
    }
    updateDebugHint();
    showStatus(enabled ? QString::fromUtf8("阴影已开启")
                       : QString::fromUtf8("阴影已关闭"));
}

void YalnMainWin::onShadowResolutionChanged(QAction* action)
{
    if (action == nullptr || m_viewer == nullptr)
    {
        return;
    }
    m_shadowConfig.mapSize = static_cast<uint32_t>(action->data().toInt());
    applyShadowConfig();
    showStatus(QString::fromUtf8("阴影分辨率: %1 x %1").arg(m_shadowConfig.mapSize));
}

void YalnMainWin::applyDebugView(YalnDebugView view)
{
    m_debugView = view;
    if (m_viewer != nullptr && m_viewer->isInitialized())
    {
        m_viewer->setDebugView(view);
    }
    // 「无偏置诊断」需要同时关闭光栅化深度偏置
    applyShadowConfig();

    // 同步菜单动作与按钮面板
    const int id = static_cast<int>(view);
    for (QAction* action : m_debugViewGroup->actions())
    {
        if (action->data().toInt() == id)
        {
            QSignalBlocker blocker(action);
            action->setChecked(true);
        }
    }
    for (QAbstractButton* button : m_debugButtonGroup->buttons())
    {
        if (m_debugButtonGroup->id(button) == id)
        {
            QSignalBlocker blocker(button);
            button->setChecked(true);
        }
    }
    updateDebugHint();

    for (const auto& info : kYalnDebugViewInfos)
    {
        if (info.view == view)
        {
            QString msg = QString::fromUtf8("%1：%2").arg(
                QString::fromUtf8(info.label), QString::fromUtf8(info.hint));
            if (info.requiresShadow && !m_shadowConfig.enabled)
            {
                msg += QString::fromUtf8("（当前阴影已关闭）");
            }
            showStatus(msg);
            break;
        }
    }
}

void YalnMainWin::updateDebugHint()
{
    if (m_debugHintLabel == nullptr)
    {
        return;
    }
    for (const auto& info : kYalnDebugViewInfos)
    {
        if (info.view == m_debugView)
        {
            QString text = QString::fromUtf8("当前：%1\n%2")
                .arg(QString::fromUtf8(info.label), QString::fromUtf8(info.hint));
            if (!m_shadowConfig.enabled)
            {
                text += QString::fromUtf8("\n提示：阴影已关闭");
            }
            m_debugHintLabel->setText(text);
            return;
        }
    }
}

void YalnMainWin::onDebugViewTriggered(QAction* action)
{
    if (action != nullptr)
    {
        applyDebugView(static_cast<YalnDebugView>(action->data().toInt()));
    }
}

void YalnMainWin::onDebugViewButtonClicked(int id)
{
    applyDebugView(static_cast<YalnDebugView>(id));
}

void YalnMainWin::onToggleDebugPanel(bool enabled)
{
    if (m_debugDock != nullptr)
    {
        m_debugDock->setVisible(enabled);
    }
}

void YalnMainWin::onToggleAdaptiveShadow(bool enabled)
{
    m_adaptiveShadow = enabled;
    applyShadowConfig();
    showStatus(enabled ? QString::fromUtf8("自适应阴影范围：按场景包围盒铺满")
                       : QString::fromUtf8("固定阴影范围：orthoExtent=30（可观察大模型影子丢失）"));
}

void YalnMainWin::onTogglePauseSun(bool paused)
{
    auto sun = findSunNode();
    if (!sun)
    {
        if (m_pauseSunButton != nullptr)
        {
            QSignalBlocker blocker(m_pauseSunButton);
            m_pauseSunButton->setChecked(false);
        }
        m_sunPaused = false;
        showStatus(QString::fromUtf8("当前场景没有太阳灯节点"));
        return;
    }
    m_sunPaused = paused;
    if (paused)
    {
        if (sun->period() > 0.0f)
        {
            m_sunPeriodBackup = sun->period();
        }
        sun->setPeriod(0.0f);
    }
    else
    {
        sun->setPeriod(m_sunPeriodBackup > 0.0f ? m_sunPeriodBackup : 60.0f);
    }
    showStatus(paused ? QString::fromUtf8("太阳旋转已暂停（便于固定角度对比）")
                      : QString::fromUtf8("太阳旋转已恢复"));
}

void YalnMainWin::onCameraTriggered(QAction* action)
{
    if (action != nullptr)
    {
        m_viewer->setActiveCamera(action->data().toInt());
    }
}

void YalnMainWin::onTogglePathPanel(bool enabled)
{
    if (m_pathDock != nullptr)
    {
        m_pathDock->setVisible(enabled);
    }
}

void YalnMainWin::onToggleFarRender(bool enabled)
{
    m_viewer->setFarRenderEnabled(enabled);
    showStatus(enabled
        ? QString::fromUtf8("远距跳过渲染已开启：缩小超阈值时只清屏不绘制场景")
        : QString::fromUtf8("远距跳过渲染已关闭"));
}

void YalnMainWin::onToggleDoubleClickFocus(bool enabled)
{
    m_viewer->setDoubleClickFocusEnabled(enabled);
    showStatus(enabled ? QString::fromUtf8("双击模型设视点已开启")
                       : QString::fromUtf8("双击模型设视点已关闭"));
}

void YalnMainWin::onPathPlaybackChanged(bool playing)
{
    if (m_pathPlayButton != nullptr)
    {
        m_pathPlayButton->setText(playing ? QString::fromUtf8("暂停")
                                          : QString::fromUtf8("播放"));
    }
    updatePathStatus();
    if (playing)
    {
        showStatus(QString::fromUtf8("路径漫游开始"));
    }
}

void YalnMainWin::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (m_splitEnabled)
    {
        layoutSplitHandle();
    }
}

void YalnMainWin::onDemoVertexPcn()
{
    if (!m_viewer->isInitialized())
    {
        showStatus("Vulkan 未初始化");
        return;
    }

    // 1. 加载村庄场景作为背景
    onLoadVillage();
    if (m_viewer->scene()->isEmpty())
    {
        showStatus("场景加载失败，无法演示 PCN 顶点格式");
        return;
    }

    // 2. 注册 PCN 网格（自定义顶点格式）到网格库
    const YalnMeshHandle pcnMesh = m_viewer->createMesh(std::make_unique<YalnPcnMesh>(2.0f, 3.0f));
    if (pcnMesh == YALN_INVALID_MESH)
    {
        showStatus("PCN 网格注册失败");
        return;
    }

    // 3. 自定义 shader program（location 0=pos 1=color 2=normal）
    m_pcnProgram = std::make_unique<YalnSpirvShaderProgram>(
        "../shaders/vertex_pcn.vert.spv",
        "../shaders/vertex_pcn.frag.spv");
    if (!m_pcnProgram->load(m_viewer->device()))
    {
        showStatus("PCN 着色器加载失败");
        return;
    }

    // 4. 管线配置：使用语义化顶点布局（PCN）
    YalnPipelineConfig config = m_viewer->pipeline().config();
    config.vertexLayout = YalnVertexPCN::layout();
    YalnPipelineHandle pso = m_viewer->createPipeline(config, *m_pcnProgram, "Vertex.PCN");
    if (pso == YALN_INVALID_PIPELINE)
    {
        showStatus("PCN 管线创建失败");
        return;
    }

    YalnMaterialDesc desc;
    desc.name = "Vertex.PCN.Material";
    desc.defaultPipeline = pso;
    YalnMaterialHandle material = m_viewer->createMaterial(desc);
    if (material == YALN_INVALID_MATERIAL)
    {
        showStatus("PCN 材质创建失败");
        return;
    }

    // 5. 挂到场景树：具名叶子节点 + 绘制项（材质随绘制项一起设置）
    auto leaf = std::make_shared<YalnLeafNode>("pcnDemo");
    auto drawable = std::make_shared<YalnMeshDrawable>(*m_viewer->meshLibrary(), pcnMesh);
    drawable->setMaterial(material);
    leaf->attachDrawable(std::move(drawable));
    m_viewer->scene()->modelRoot()->addChild(std::move(leaf));

    // 6. 上传网格 GPU 缓冲（rebuildScene 内部会先等待设备空闲）
    if (!m_viewer->rebuildScene())
    {
        showStatus("PCN 网格上传失败");
        return;
    }

    m_modeController->refreshScene();
    std::cout << "[VertexDemo] PCN mesh / layout / shader / PSO ready (material="
              << material << ")" << std::endl;
    showStatus("PCN 顶点格式演示已加载");
}

void YalnMainWin::applyRenderExtensionDemo()
{
    // 兼容旧的 --demo-render-extension：风车暖色（同管线不同材质）
    static YalnMaterialHandle tintMaterial = YALN_INVALID_MATERIAL;
    if (tintMaterial == YALN_INVALID_MATERIAL)
    {
        YalnMaterialDesc desc;
        desc.name = "WindmillTint";
        desc.baseColor = glm::vec4(1.0f, 0.78f, 0.42f, 1.0f);
        desc.defaultPipeline = YALN_DEFAULT_PIPELINE;
        tintMaterial = m_viewer->createMaterial(desc);
    }
    if (auto windmill = m_viewer->scene()->root()->find("windmill"))
    {
        windmill->setMaterialRecursive(tintMaterial);
    }
    std::cout << "[Demo] tintMaterial=" << tintMaterial.value() << std::endl;
}

bool YalnMainWin::initializeVulkan(std::string_view appName)
{
    show();

    // ---- 渲染器配置（必须在 initialize 之前注入）----
    YalnRenderPassConfig rpc = YalnRenderPassConfig::makeDefault();
    rpc.enableDepth = true;
    m_viewer->setRenderPassConfig(rpc);

    YalnPipelineConfig ppc = YalnPipelineConfig::makeDefault();
    ppc.depthTest = true;
    ppc.depthWrite = true;
    m_viewer->setPipelineConfig(ppc);

    YalnRendererConfig rc = YalnRendererConfig::makeDefault();
    rc.clearColor = { 0.53f, 0.81f, 0.92f, 1.0f };  // 天空蓝
    rc.shadow = m_shadowConfig;
    m_viewer->setRendererConfig(rc);

    if (!m_viewer->initialize(appName))
    {
        QMessageBox::critical(this, "Error", QString("Failed to initialize Vulkan!\n\n")
                              + QString::fromStdString(m_viewer->lastError()));
        return false;
    }

    // ---- 常驻主 root 灯光（太阳灯 + 环境光），先于任何模型加载建立 ----
    setupPersistentLighting();

    // ---- 相机 ----
    // QtViewer 构造时已注册全部相机（含初始姿态），不再另建游离相机，
    // 保证 m_viewer->camera() 始终指向注册表内当前激活项。
    m_viewer->setActiveCamera(0);

    // ---- 模式控制器（初始化后创建，才能注册线框 PSO）----
    m_modeController = std::make_unique<YalnRenderModeController>(*m_viewer);

    // ---- 命令行：自动加载场景 / 直接指定模式 ----
    const QStringList args = QApplication::arguments();
    if (args.contains("--demo-vertex-pcn"))
    {
        onDemoVertexPcn();
    }
    else if (args.contains("--demo-render-extension"))
    {
        onLoadVillage();
        if (!m_viewer->scene()->isEmpty())
        {
            applyRenderExtensionDemo();
            m_modeController->refreshScene();
        }
    }
    else if (args.contains("--load-village"))
    {
        onLoadVillage();
    }

    // --load-model=<path>：命令行直接加载模型（自动化/CI 用，与菜单同一入口）
    for (const QString& arg : args)
    {
        if (arg.startsWith("--load-model="))
        {
            loadModelFile(arg.mid(13));
            break;
        }
    }

    // --mode=0..4：Normal / WhiteModel / Wireframe / WhiteAndWire / NormalAndWire
    for (const QString& arg : args)
    {
        if (arg.startsWith("--mode="))
        {
            bool ok = false;
            int modeIndex = arg.mid(7).toInt(&ok);
            if (ok && modeIndex >= 0 && modeIndex <= 4)
            {
                const YalnRenderMode mode = static_cast<YalnRenderMode>(modeIndex);
                m_modeController->setMode(mode);
                for (QAction* a : m_modeGroup->actions())
                {
                    if (a->data().toInt() == modeIndex)
                    {
                        a->setChecked(true);
                        break;
                    }
                }
            }
            break;
        }
    }

    // --debug-view=<索引或名称>：启动时直接进入指定诊断视图（与菜单/按钮同一入口）
    for (const QString& arg : args)
    {
        if (arg.startsWith("--debug-view="))
        {
            const QString value = arg.mid(13);
            bool matched = false;
            for (const auto& info : kYalnDebugViewInfos)
            {
                const QString name = QString::fromUtf8(info.label);
                if (value == QString::number(static_cast<int>(info.view)) || value == name)
                {
                    applyDebugView(info.view);
                    matched = true;
                    break;
                }
            }
            if (!matched)
            {
                showStatus(QString::fromUtf8("未知诊断视图: %1（可用 0~6 或视图名称）").arg(value));
            }
            break;
        }
    }

    // --load-path=<file>：启动时导入 JSON 路径（与设置面板「导入路径」同一入口）
    for (const QString& arg : args)
    {
        if (arg.startsWith("--load-path="))
        {
            importPathFile(arg.mid(12));
            break;
        }
    }

    // --quit-after=秒：自动化/CI 用，调用与 ESC 相同的 onQuit() 关闭流程
    for (const QString& arg : args)
    {
        if (arg.startsWith("--quit-after="))
        {
            bool ok = false;
            int seconds = arg.mid(13).toInt(&ok);
            if (ok && seconds > 0)
            {
                QTimer::singleShot(seconds * 1000, this, &YalnMainWin::onQuit);
            }
            break;
        }
    }

    // ---- 模型编辑 UI 初始状态 ----
    refreshEditUi();

    m_viewer->startRenderLoop();
    return true;
}

// ============================================================================
//  模型编辑系统菜单 / 面板（完全数据驱动，新增工具/拾取器自动出现）
// ============================================================================

void YalnMainWin::buildEditMenu(QMenuBar* menuBar)
{
    QMenu* editMenu = menuBar->addMenu(QString::fromUtf8("编辑(&E)"));
    QAction* modeAction = editMenu->addAction(QString::fromUtf8("启用模型编辑(&M)"));
    modeAction->setCheckable(true);
    modeAction->setShortcut(QKeySequence("F2"));
    modeAction->setObjectName("editModeAction");

    QMenu* toolMenu = editMenu->addMenu(QString::fromUtf8("编辑工具"));
    m_editToolActionGroup = new QActionGroup(this);
    m_editToolActionGroup->setExclusive(true);
    const auto& tools = m_viewer->editSystem()->tools().tools();
    for (std::size_t i = 0; i < tools.size(); ++i)
    {
        const auto* tool = tools[i].get();
        QAction* action = toolMenu->addAction(QString::fromUtf8(tool->name().c_str()));
        action->setCheckable(true);
        action->setChecked(tool->id() == m_viewer->editSystem()->activeTool()->id());
        action->setData(QString::fromStdString(tool->id()));
        action->setToolTip(QString::fromUtf8(tool->hint().c_str()));
        m_editToolActionGroup->addAction(action);
    }

    editMenu->addSeparator();
    QAction* undoAction = editMenu->addAction(QString::fromUtf8("撤销(&U)"));
    undoAction->setObjectName("editUndoAction");
    QAction* redoAction = editMenu->addAction(QString::fromUtf8("重做(&D)"));
    redoAction->setObjectName("editRedoAction");
    QAction* deleteAction = editMenu->addAction(QString::fromUtf8("删除所选"));
    deleteAction->setObjectName("editDeleteAction");

    editMenu->addSeparator();
    QAction* panelAction = editMenu->addAction(QString::fromUtf8("模型编辑面板(&P)"));
    panelAction->setCheckable(true);
    panelAction->setObjectName("editPanelAction");
}

void YalnMainWin::buildEditPanel()
{
    m_editDock = new QDockWidget(QString::fromUtf8("模型编辑 · 工具"), this);
    m_editDock->setObjectName("editDock");
    m_editDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    QWidget* panel = new QWidget(m_editDock);
    QVBoxLayout* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    m_editModeButton = new QPushButton(QString::fromUtf8("启用模型编辑 (F2)"), panel);
    m_editModeButton->setCheckable(true);
    layout->addWidget(m_editModeButton);

    // ---- 拾取器（点 / 矩形 / 多边形）----
    QGroupBox* pickerBox = new QGroupBox(QString::fromUtf8("拾取器"), panel);
    QHBoxLayout* pickerRow = new QHBoxLayout(pickerBox);
    pickerRow->setContentsMargins(6, 4, 6, 4);
    m_editPickerGroup = new QButtonGroup(this);
    const auto& pickers = m_viewer->editSystem()->pickers().pickers();
    for (std::size_t i = 0; i < pickers.size(); ++i)
    {
        auto* button = new QPushButton(QString::fromUtf8(pickers[i]->name().c_str()), pickerBox);
        button->setCheckable(true);
        button->setChecked(i == 0);
        m_editPickerGroup->setId(button, static_cast<int>(i));
        pickerRow->addWidget(button);
    }
    layout->addWidget(pickerBox);

    // ---- 工具网格（由注册表生成）----
    QGroupBox* toolBox = new QGroupBox(QString::fromUtf8("编辑工具"), panel);
    QGridLayout* toolGrid = new QGridLayout(toolBox);
    toolGrid->setContentsMargins(6, 4, 6, 4);
    toolGrid->setSpacing(4);
    m_editToolGroup = new QButtonGroup(this);
    const auto& tools = m_viewer->editSystem()->tools().tools();
    for (std::size_t i = 0; i < tools.size(); ++i)
    {
        const auto* tool = tools[i].get();
        auto* button = new QPushButton(QString::fromUtf8(tool->name().c_str()), toolBox);
        button->setCheckable(true);
        button->setToolTip(QString::fromUtf8(tool->hint().c_str()));
        button->setChecked(tool->id() == m_viewer->editSystem()->activeTool()->id());
        m_editToolGroup->setId(button, static_cast<int>(i));
        toolGrid->addWidget(button, static_cast<int>(i / 3), static_cast<int>(i % 3));
    }
    layout->addWidget(toolBox);

    // ---- 可拾取元素（点/线/面/体/节点）----
    QGroupBox* targetBox = new QGroupBox(QString::fromUtf8("拾取数据"), panel);
    QHBoxLayout* targetRow = new QHBoxLayout(targetBox);
    targetRow->setContentsMargins(6, 4, 6, 4);
    const char* names[5] = { "点", "线", "面", "体", "节点" };
    for (int i = 0; i < 5; ++i)
    {
        m_editTargetChecks[i] = new QCheckBox(QString::fromUtf8(names[i]), targetBox);
        m_editTargetChecks[i]->setChecked(true);
        targetRow->addWidget(m_editTargetChecks[i]);
    }
    layout->addWidget(targetBox);

    QHBoxLayout* snapRow = new QHBoxLayout();
    snapRow->addWidget(new QLabel(QString::fromUtf8("吸附步长（0=关闭）"), panel));
    m_editSnapSpin = new QDoubleSpinBox(panel);
    m_editSnapSpin->setRange(0.0, 100.0);
    m_editSnapSpin->setSingleStep(0.1);
    m_editSnapSpin->setDecimals(2);
    snapRow->addWidget(m_editSnapSpin);
    layout->addLayout(snapRow);

    QHBoxLayout* actionRow = new QHBoxLayout();
    m_editUndoButton = new QPushButton(QString::fromUtf8("撤销"), panel);
    m_editRedoButton = new QPushButton(QString::fromUtf8("重做"), panel);
    m_editDeleteButton = new QPushButton(QString::fromUtf8("删除所选"), panel);
    m_editCancelButton = new QPushButton(QString::fromUtf8("取消"), panel);
    actionRow->addWidget(m_editUndoButton);
    actionRow->addWidget(m_editRedoButton);
    actionRow->addWidget(m_editDeleteButton);
    actionRow->addWidget(m_editCancelButton);
    layout->addLayout(actionRow);

    m_editToolHintLabel = new QLabel(panel);
    m_editToolHintLabel->setWordWrap(true);
    m_editToolHintLabel->setStyleSheet("QLabel { color: #a9d6ff; }");
    layout->addWidget(m_editToolHintLabel);

    m_editSelectionLabel = new QLabel(QString::fromUtf8("未选择"), panel);
    m_editSelectionLabel->setWordWrap(true);
    layout->addWidget(m_editSelectionLabel);

    addDockWidget(Qt::LeftDockWidgetArea, m_editDock);
    m_editDock->hide();
}

void YalnMainWin::refreshEditUi()
{
    if (m_updatingEditUi || m_viewer == nullptr || m_viewer->editSystem() == nullptr) return;
    m_updatingEditUi = true;

    auto* sys = m_viewer->editSystem();
    const bool enabled = m_viewer->isEditMode();
    if (m_editModeButton)
    {
        QSignalBlocker blocker(m_editModeButton);
        m_editModeButton->setChecked(enabled);
    }
    if (QAction* action = findChild<QAction*>("editModeAction"))
    {
        QSignalBlocker blocker(action);
        action->setChecked(enabled);
    }

    const std::string activeId = sys->activeTool() ? sys->activeTool()->id() : std::string();
    if (m_editToolActionGroup)
    {
        for (QAction* action : m_editToolActionGroup->actions())
        {
            QSignalBlocker blocker(action);
            action->setChecked(action->data().toString().toStdString() == activeId);
        }
    }
    if (m_editToolGroup)
    {
        for (QAbstractButton* button : m_editToolGroup->buttons())
        {
            const auto* tool = sys->tools().toolByIndex(
                static_cast<std::size_t>(m_editToolGroup->id(button)));
            QSignalBlocker blocker(button);
            button->setChecked(tool != nullptr && tool->id() == activeId);
        }
    }
    if (m_editPickerGroup)
    {
        const auto& pickers = sys->pickers().pickers();
        for (QAbstractButton* button : m_editPickerGroup->buttons())
        {
            const std::size_t idx = static_cast<std::size_t>(m_editPickerGroup->id(button));
            QSignalBlocker blocker(button);
            button->setChecked(idx < pickers.size() && pickers[idx]->shape() == sys->pickerShape());
        }
    }

    const bool canUndo = sys->commands().canUndo();
    const bool canRedo = sys->commands().canRedo();
    const QString undoText = canUndo
        ? QString::fromUtf8("撤销：%1").arg(QString::fromStdString(sys->commands().undoLabel()))
        : QString::fromUtf8("撤销");
    const QString redoText = canRedo
        ? QString::fromUtf8("重做：%1").arg(QString::fromStdString(sys->commands().redoLabel()))
        : QString::fromUtf8("重做");
    if (m_editUndoButton)
    {
        m_editUndoButton->setEnabled(canUndo);
        m_editUndoButton->setText(undoText);
    }
    if (m_editRedoButton)
    {
        m_editRedoButton->setEnabled(canRedo);
        m_editRedoButton->setText(redoText);
    }
    if (QAction* undoAction = findChild<QAction*>("editUndoAction"))
    {
        undoAction->setEnabled(canUndo);
        undoAction->setText(undoText);
    }
    if (QAction* redoAction = findChild<QAction*>("editRedoAction"))
    {
        redoAction->setEnabled(canRedo);
        redoAction->setText(redoText);
    }

    if (m_editToolHintLabel && sys->activeTool())
    {
        m_editToolHintLabel->setText(QString::fromUtf8(sys->activeTool()->hint().c_str()));
    }
    if (m_editSelectionLabel)
    {
        QString text = QString::fromStdString(sys->selection().describe());
        const int polyPts = m_viewer->editPolygonPointCount();
        if (polyPts > 0)
        {
            text += QString::fromUtf8("  |  多边形：%1 个顶点，Enter/双击闭合").arg(polyPts);
        }
        m_editSelectionLabel->setText(text);
    }

    m_updatingEditUi = false;
}

void YalnMainWin::onToggleEditMode(bool enabled)
{
    m_viewer->setEditMode(enabled);
    refreshEditUi();
    showStatus(enabled
        ? QString::fromUtf8("模型编辑已开启：左键使用工具，右键/滚轮仍可操作相机，F2 退出")
        : QString::fromUtf8("模型编辑已关闭"));
}

void YalnMainWin::onEditToolTriggered(int id)
{
    m_viewer->setEditToolByIndex(id);
    refreshEditUi();
}

void YalnMainWin::onEditPickerTriggered(int id)
{
    const auto& pickers = m_viewer->editSystem()->pickers().pickers();
    if (id >= 0 && static_cast<std::size_t>(id) < pickers.size())
    {
        m_viewer->setEditPickerShape(pickers[static_cast<std::size_t>(id)]->shape());
    }
    refreshEditUi();
}

void YalnMainWin::onEditTargetChanged()
{
    YalnPickElement mask = YalnPickElement::None;
    if (m_editTargetChecks[0] && m_editTargetChecks[0]->isChecked())
        mask = mask | YalnPickElement::Vertex;
    if (m_editTargetChecks[1] && m_editTargetChecks[1]->isChecked())
        mask = mask | YalnPickElement::Edge;
    if (m_editTargetChecks[2] && m_editTargetChecks[2]->isChecked())
        mask = mask | YalnPickElement::Face;
    if (m_editTargetChecks[3] && m_editTargetChecks[3]->isChecked())
        mask = mask | YalnPickElement::Volume;
    if (m_editTargetChecks[4] && m_editTargetChecks[4]->isChecked())
        mask = mask | YalnPickElement::Node;
    m_viewer->setEditTargetMask(mask);
}

void YalnMainWin::onEditStateChanged()
{
    refreshEditUi();
}

void YalnMainWin::onEditMessage(const QString& text)
{
    showStatus(text);
}
