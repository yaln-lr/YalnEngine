#ifndef YALN_MAIN_WIN_H
#define YALN_MAIN_WIN_H

#include <QMainWindow>
#include <QElapsedTimer>
#include <memory>
#include <string_view>

#include "yalninterfaces.h"
#include "yalnmath.h"
#include "yalnscenefactory.h"
#include "yalnrendermodecontroller.h"
#include "yalnvillagetextures.h"

class YalnPcnMesh;

class QLabel;
class QtViewer;
class QActionGroup;
class QButtonGroup;
class QDockWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QComboBox;
class QPushButton;
class QDoubleSpinBox;
class QCheckBox;
class QListWidget;
class QMenu;
class YalnSplitHandle;
class YalnSunLightNode;

// ============================================================================
//  YalnMainWin —— Viewer 的主窗口
//
//  把窗口/菜单/状态栏/信号连接/相机配置/Vulkan 初始化/场景加载/渲染模式切换
//  全部收敛到此类，main() 只负责创建 QApplication 和 YalnMainWin。
// ============================================================================
class YalnMainWin : public QMainWindow
{
    Q_OBJECT

public:
    explicit YalnMainWin(QWidget* parent = nullptr);
    ~YalnMainWin() override;

    // 完成渲染器配置、Vulkan 初始化、相机设置、可选命令行场景加载，并启动渲染循环。
    bool initializeVulkan(std::string_view appName = "Yaln Vulkan Viewer");

private slots:
    void onLoadVillage();
    void onLoadModel();
    void onDemoVertexPcn();
    void onRenderModeTriggered(QAction* action);
    void onToggleSplit(bool enabled);
    void onSplitMoved(float ratio);
    void onSplitModeChanged();
    void onAxisGizmoCornerChanged(QAction* action);
    void onToggleShadow(bool enabled);
    void onShadowResolutionChanged(QAction* action);
    void onDebugViewTriggered(QAction* action);
    void onDebugViewButtonClicked(int id);
    void onToggleDebugPanel(bool enabled);
    void onToggleAdaptiveShadow(bool enabled);
    void onTogglePauseSun(bool paused);
    void onCameraTriggered(QAction* action);
    void onTogglePathPanel(bool enabled);
    void onToggleFarRender(bool enabled);
    void onToggleDoubleClickFocus(bool enabled);
    void onPathPlaybackChanged(bool playing);
    void onToggleEditMode(bool enabled);
    void onEditToolTriggered(int id);
    void onEditPickerTriggered(int id);
    void onEditTargetChanged();
    void onEditStateChanged();
    void onEditMessage(const QString& text);
    void onConfigureSun();
    void onAbout();
    void onQuit();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void buildUi();
    void buildSplitPanel(QWidget* parent);
    void buildDebugPanel();
    void buildCameraMenu(QMenu* viewMenu);  // 由 QtViewer::cameras() 自动生成相机切换菜单
    void buildPathCameraPanel();       // 路径漫游相机设置停靠面板
    void buildEditMenu(QMenuBar* menuBar); // 由 YalnEditSystem 注册表生成编辑菜单
    void buildEditPanel();             // 模型编辑工具停靠面板
    void refreshEditUi();
    void refreshPathWaypointList();
    void refreshPathSettings();
    void updatePathStatus();
    void importPathFile(const QString& filePath);  // 导入 JSON 路径并应用到路径相机
    void showWaypointDialog(std::size_t index, bool insertMode);
    void connectSignals();
    void applySplitConfig();   // 把当前分屏状态注入帧管线
    void layoutSplitHandle();  // 手柄随容器尺寸/比例重新定位
    void applyRenderExtensionDemo();   // 兼容旧的 --demo-render-extension 演示
    void ensureVillageMaterials();     // 首次加载时创建村庄纹理/材质（幂等）
    void registerModelLoaders();       // 注册支持的模型加载器（OBJ 等）
    void loadModelFile(const QString& filePath);  // 加载指定模型文件（菜单/命令行共用）
    void setupPersistentLighting();    // 在常驻主 root 上创建太阳灯与环境光（只调一次）
    void attachAssetLights(const std::vector<std::shared_ptr<YalnLight>>& lights);
    void fitShadowToScene();           // 按当前场景包围盒自适应阴影正交范围
    void applyShadowConfig();          // 合成 extent 模式/总开关/分辨率/诊断偏置并下发
    void applyDebugView(YalnDebugView view);  // 切换诊断视图并同步菜单与按钮
    void updateDebugHint();            // 在诊断面板显示当前视图说明
    std::shared_ptr<YalnSunLightNode> findSunNode();  // 递归查找常驻太阳灯
    void showStatus(const QString& text);

private:
    QtViewer*  m_viewer = nullptr;
    QWidget*   m_viewerContainer = nullptr;
    QLabel*    m_statusLabel = nullptr;
    QActionGroup* m_modeGroup = nullptr;

    // ---- 分屏对比 ----
    QPushButton*     m_splitToggle = nullptr;
    QTreeWidget*     m_splitTree = nullptr;
    QComboBox*       m_leftModeCombo = nullptr;
    QComboBox*       m_rightModeCombo = nullptr;
    YalnSplitHandle* m_splitHandle = nullptr;
    bool             m_splitEnabled = false;
    float            m_splitRatio = 0.5f;


    // ---- 坐标轴指示器（渲染器内绘制，仅需记住菜单组）----
    QActionGroup*     m_axisCornerGroup = nullptr;

    // ---- 方向光阴影 ----
    QActionGroup*   m_shadowResGroup = nullptr;
    YalnShadowConfig m_shadowConfig;          // 用户基础配置（开关/分辨率/默认偏置）；合成结果由 applyShadowConfig 下发
    YalnShadowConfig m_fittedShadowConfig;    // 按场景包围盒自适应版本
    YalnShadowConfig m_fixedShadowConfig;     // 固定 orthoExtent=30 的对照版本
    bool             m_adaptiveShadow = true; // 自适应范围开关（关闭可复现大模型阴影丢失）
    bool             m_sunPaused = false;     // 暂停太阳旋转，便于固定角度 A/B 对比
    float            m_sunPeriodBackup = 60.0f;

    // ---- 渲染诊断开关（菜单与按钮面板共用 kYalnDebugViewInfos 数据源）----
    QActionGroup*      m_debugViewGroup = nullptr;
    QButtonGroup*      m_debugButtonGroup = nullptr;
    QDockWidget*       m_debugDock = nullptr;
    QLabel*            m_debugHintLabel = nullptr;
    QPushButton*       m_shadowToggleButton = nullptr;
    QPushButton*       m_adaptiveShadowButton = nullptr;
    QPushButton*       m_pauseSunButton = nullptr;
    YalnDebugView      m_debugView = YalnDebugView::None;

    // ---- 相机切换与路径漫游设置 ----
    QActionGroup*      m_cameraGroup = nullptr;
    QDockWidget*       m_pathDock = nullptr;
    QListWidget*       m_waypointList = nullptr;
    QPushButton*       m_pathPlayButton = nullptr;
    QPushButton*       m_pathResetButton = nullptr;
    QPushButton*       m_pathCaptureButton = nullptr;
    QPushButton*       m_pathPickButton = nullptr;
    QPushButton*       m_pathInsertButton = nullptr;
    QPushButton*       m_pathEditButton = nullptr;
    QPushButton*       m_pathRemoveButton = nullptr;
    QPushButton*       m_pathUpButton = nullptr;
    QPushButton*       m_pathDownButton = nullptr;
    QPushButton*       m_pathClearButton = nullptr;
    QPushButton*       m_pathImportButton = nullptr;
    QPushButton*       m_pathExportButton = nullptr;
    QCheckBox*         m_pathLoopCheck = nullptr;
    QDoubleSpinBox*    m_pathLinearSpeedSpin = nullptr;
    QDoubleSpinBox*    m_pathAngularSpeedSpin = nullptr;
    QDoubleSpinBox*    m_angVelSpins[4] = {};   // w, x, y, z（每秒旋转增量四元数）
    QLabel*            m_pathStatusLabel = nullptr;
    bool               m_updatingPathUi = false;

    // ---- 模型编辑系统 UI（工具/拾取器按钮由注册表自动生成）----
    QActionGroup*      m_editModeActionGroup = nullptr;
    QActionGroup*      m_editToolActionGroup = nullptr;
    QDockWidget*       m_editDock = nullptr;
    QPushButton*       m_editModeButton = nullptr;
    QButtonGroup*      m_editToolGroup = nullptr;
    QButtonGroup*      m_editPickerGroup = nullptr;
    QCheckBox*         m_editTargetChecks[5] = {};
    QDoubleSpinBox*    m_editSnapSpin = nullptr;
    QPushButton*       m_editUndoButton = nullptr;
    QPushButton*       m_editRedoButton = nullptr;
    QPushButton*       m_editDeleteButton = nullptr;
    QPushButton*       m_editCancelButton = nullptr;
    QLabel*            m_editToolHintLabel = nullptr;
    QLabel*            m_editSelectionLabel = nullptr;
    bool               m_updatingEditUi = false;

    std::unique_ptr<YalnRenderModeController> m_modeController;

    // 村庄纹理/材质句柄（首次创建后常驻渲染器，重复加载复用）
    YalnVillageMaterials m_villageMats;

    // --demo-vertex-pcn 的自定义着色器程序（网格已注册到 YalnView 的网格库）
    std::unique_ptr<YalnSpirvShaderProgram> m_pcnProgram;

    QElapsedTimer m_fpsTimer;
    int           m_lastFrameCount = 0;
};

#endif // YALN_MAIN_WIN_H
