#include "../include/yalnscene.h"

#include "../include/yalnlog.h"

YalnScene::YalnScene()
{
    // 默认根节点：组节点（用户可 setRoot 整体替换）
    m_root = std::make_unique<YalnGroupNode>("Root");
}

// ======================== 场景树 ========================

void YalnScene::setRoot(std::unique_ptr<YalnNode> root)
{
    if (root == nullptr)
    {
        YalnLog::error() << "YalnScene::setRoot: 根节点不能为空，已忽略" << std::endl;
        return;
    }
    m_root = std::move(root);
    m_instances.clear();
}

void YalnScene::update(const glm::vec3& cameraPosition)
{
    // 1. 自顶向下重算世界矩阵（相机位置供公告板等行为节点使用）
    m_root->updateWorld(glm::mat4(1.0f), cameraPosition);

    // 2. 收集可见绘制实例（世界矩阵在实例中，GPU 绑定由渲染世界负责）
    m_instances.clear();
    m_root->collectInstances(m_instances);
}

void YalnScene::clear()
{
    m_root = std::make_unique<YalnGroupNode>("Root");
    m_instances.clear();
    m_lights.clear();
}
