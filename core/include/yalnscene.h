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
//  持有一棵以 root 为根的节点树（根默认是组节点）：
//    - update()：每帧自顶向下重算世界矩阵，收集可见绘制实例（instances）；
//    - instances()：供 YalnRenderWorld 生成绘制项 / 建 GPU 缓冲。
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

    void update(const glm::vec3& cameraPosition = glm::vec3(0.0f)) override;
    const std::vector<YalnDrawableInstance>& instances() const override { return m_instances; }

    void clear() override;

    // ---- 灯光（挂到场景树，随节点变换；兼容入口）----
    void addLight(std::shared_ptr<YalnLight> light) override;
    const YalnLightFrameData& lights() const override { return m_lightFrameData; }

    bool isEmpty() const override { return m_root->countDrawables() == 0; }

private:
    std::shared_ptr<YalnNode> m_root;   // 根节点（默认组节点，永远非空）

    std::vector<YalnDrawableInstance> m_instances;   // update() 后有效
    YalnLightFrameData                m_lightFrameData;   // update() 后有效
    std::uint32_t                     m_lightNodeSeq = 0; // addLight 生成唯一节点名
};

#endif // YALN_SCENE_H
