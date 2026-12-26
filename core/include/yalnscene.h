#ifndef YALN_SCENE_H
#define YALN_SCENE_H

#include <glm/glm.hpp>

#include <memory>
#include <vector>

#include "global_type.h"
#include "yalndrawable.h"     // YalnDrawableInstance
#include "yalninterfaces.h"   // IYalnScene / YalnLight
#include "yalnnode.h"

// ============================================================================
//  YalnScene —— IYalnScene 默认实现（纯 CPU 场景图）
//
//  两级根节点：
//    - m_root（主 root，常驻组节点）：承载与具体模型无关的常驻节点，
//      如太阳灯、环境光等；
//    - m_modelRoot（模型场景 root，主 root 的子节点）：承载具体模型/场景树。
//      加载/切换模型时只替换 m_modelRoot，主 root 上的太阳灯得以保留，
//      因此无论加载什么模型都能直接开启太阳与阴影。
//
//  update() 从 m_root 自顶向下统一遍历，世界矩阵与灯光覆盖整棵两级树；
//  instances() 供 YalnRenderWorld 生成绘制项 / 建 GPU 缓冲。
//
//  本类不依赖 Vulkan：网格驻留（顶点/索引缓冲）由 YalnRenderWorld 负责，
//  场景树因此可以脱离渲染器单测，也让"改树"与"改显存"两件事互不牵连。
// ============================================================================
class YALN_CORE_EXPORT YalnScene : public IYalnScene
{
public:
    YalnScene();
    ~YalnScene() override = default;

    YalnScene(const YalnScene&)            = delete;
    YalnScene& operator=(const YalnScene&) = delete;

    // ---- 场景树 ----
    void setRoot(std::shared_ptr<YalnNode> root) override;
    std::shared_ptr<YalnNode> root() override { return m_root; }
    std::shared_ptr<YalnNode> rootPtr() const { return m_root; }   // 兼容别名

    // 模型场景子根：替换/清空只影响模型树，保留主 root 上的常驻节点
    void setModelRoot(std::shared_ptr<YalnNode> root) override;
    std::shared_ptr<YalnNode> modelRoot() override { return m_modelRoot; }
    std::shared_ptr<YalnNode> modelRootPtr() const { return m_modelRoot; }
    void clearModel() override;

    void update(const glm::vec3& cameraPosition = glm::vec3(0.0f)) override;
    const std::vector<YalnDrawableInstance>& instances() const override { return m_instances; }
    bool worldBounds(glm::vec3& minB, glm::vec3& maxB) const override;

    void clear() override;

    // ---- 灯光（挂到主 root，随节点变换；兼容入口）----
    void addLight(std::shared_ptr<YalnLight> light) override;
    const YalnLightFrameData& lights() const override { return m_lightFrameData; }

    bool isEmpty() const override { return m_root->countDrawables() == 0; }

private:
    void resetFrameData();

    std::shared_ptr<YalnNode> m_root;       // 主根节点（常驻，默认组节点，永远非空）
    std::shared_ptr<YalnNode> m_modelRoot;  // 模型场景子根（挂在主 root 下，可整体替换）

    std::vector<YalnDrawableInstance> m_instances;   // update() 后有效
    YalnLightFrameData                m_lightFrameData;   // update() 后有效
    std::uint32_t                     m_lightNodeSeq = 0; // addLight 生成唯一节点名
};

#endif // YALN_SCENE_H
