#ifndef YALN_MAIN_WIN_H
#define YALN_MAIN_WIN_H

#include <QMainWindow>
#include <QElapsedTimer>
#include <memory>
#include <string_view>

#include "yalninterfaces.h"
#include "yalnscenefactory.h"
#include "yalnrendermodecontroller.h"
#include "yalnvillagetextures.h"

class YalnPcnMesh;

class QLabel;
class QtViewer;
class QActionGroup;
class QTreeWidget;
class QTreeWidgetItem;
class QComboBox;
class QPushButton;
class YalnSplitHandle;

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
    void onConfigureSun();
    void onAbout();
    void onQuit();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void buildUi();
    void buildSplitPanel(QWidget* parent);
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
    YalnShadowConfig m_shadowConfig;

    std::unique_ptr<YalnRenderModeController> m_modeController;

    // 村庄纹理/材质句柄（首次创建后常驻渲染器，重复加载复用）
    YalnVillageMaterials m_villageMats;

    // --demo-vertex-pcn 的自定义着色器程序（网格已注册到 YalnView 的网格库）
    std::unique_ptr<YalnSpirvShaderProgram> m_pcnProgram;

    QElapsedTimer m_fpsTimer;
    int           m_lastFrameCount = 0;
};

#endif // YALN_MAIN_WIN_H
