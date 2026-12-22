#ifndef YALN_MODEL_LOADER_H
#define YALN_MODEL_LOADER_H

#include "yalnscenefactory.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

// ============================================================================
//  模型加载子系统 —— 可扩展架构
//
//  设计目标：新增一种模型格式（OBJ / glTF / FBX / ...）只需继承
//  IYalnModelLoader，实现少数虚函数，并在模型管理器注册一次；
//  主窗口、场景接入、渲染模式、分屏对比等上层代码零改动。
//
//  分层：
//    IYalnModelLoader   抽象基类：格式无关的加载契约
//    YalnModelLoadContext  加载上下文：提供 View（网格/材质/纹理注册入口）+ 回调
//    YalnModelAsset    加载产出：场景树 + 灯光 + 建议相机 + 统计
//    YalnModelManager  注册表 + 统一入口（按扩展名分派 / 文件对话框过滤器）
//
//  为什么放在 viewer 层而不是 core：
//    加载器需要"注册网格/材质到应用级资源库 + 构造场景树 + 建议相机"，
//    这些是应用层编排职责；core 保持纯渲染机制，不感知文件格式。
// ============================================================================

// 加载产出：与 YalnSceneAsset 对齐，另带建议相机与统计信息
struct YalnModelAsset
{
    std::shared_ptr<YalnNode>               root;
    std::vector<std::shared_ptr<YalnLight>> lights;

    // 人类可读的显示名（用于状态栏）
    std::string displayName;

    // 建议相机（加载器可留空；主窗口据此自动取景）
    struct CameraHint
    {
        glm::vec3 position{ 2.0f, 2.0f, 2.0f };
        glm::vec3 target{ 0.0f, 0.0f, 0.0f };
        glm::vec3 up{ 0.0f, 0.0f, 1.0f };
        float nearPlane = 0.1f;
        float farPlane = 100.0f;
        bool  valid = false;
    } cameraHint;

    std::size_t meshCount = 0;
    std::size_t triangleCount = 0;

    bool empty() const { return root == nullptr; }
};

// 加载上下文：基类实现只依赖这些能力，不依赖 Qt/具体窗口
class YalnView;
struct YalnModelLoadContext
{
    YalnView& view;
    explicit YalnModelLoadContext(YalnView& viewRef) : view(viewRef) {}
};

// 模型加载器抽象基类
class IYalnModelLoader
{
public:
    virtual ~IYalnModelLoader() = default;

    // 格式名称（用于日志/状态栏）
    virtual std::string_view name() const = 0;

    // 支持的文件扩展名（含点，小写，如 ".obj"）
    virtual std::vector<std::string> extensions() const = 0;

    // 是否支持给定路径（默认：按扩展名，大小写不敏感）
    virtual bool supports(const std::filesystem::path& path) const;

    // 执行加载。失败时返回空 asset 并写入 error。
    // 实现应自行捕获异常，保证不向 UI 层抛出。
    virtual YalnModelAsset load(const std::filesystem::path& path,
                                YalnModelLoadContext&        context,
                                std::string&                 error) = 0;
};

// 模型加载管理器：注册表 + 统一分派入口（单例）
class YalnModelManager
{
public:
    static YalnModelManager& instance();

    // 注册加载器（同扩展名后注册的优先；返回是否成功）
    void registerLoader(std::unique_ptr<IYalnModelLoader> loader);

    // 按扩展名找一个支持的加载器（找不到返回 nullptr）
    IYalnModelLoader* loaderFor(const std::filesystem::path& path) const;

    // Qt 文件对话框过滤器，如 "OBJ 模型 (*.obj);;所有文件 (*.*)"
    std::string fileDialogFilter() const;

    // 默认搜索目录（用户模型库）；加载器注册不影响它
    void        setDefaultDirectory(std::filesystem::path dir) { m_defaultDir = std::move(dir); }
    const std::filesystem::path& defaultDirectory() const { return m_defaultDir; }

private:
    YalnModelManager() = default;
    std::vector<std::unique_ptr<IYalnModelLoader>> m_loaders;
    std::filesystem::path m_defaultDir;
};

#endif // YALN_MODEL_LOADER_H
