#include "../include/yalnscene.h"

#include "../include/yalnlog.h"

YalnScene::YalnScene()
{
    // 默认根节点：组节点（用户可 setRoot 整体替换）
    m_root = std::make_shared<YalnGroupNode>("Root");
}

// ======================== 场景树 ========================

void YalnScene::setRoot(std::shared_ptr<YalnNode> root)
{
    if (root == nullptr)
    {
        YalnLog::error() << "YalnScene::setRoot: 根节点不能为空，已忽略" << std::endl;
        return;
    }
    m_root = std::move(root);
    m_instances.clear();
    m_lightFrameData = {};
}

void YalnScene::update(const glm::vec3& cameraPosition)
{
    // 1. 自顶向下重算世界矩阵（相机位置供公告板等行为节点使用；
    //    灯光节点/自旋太阳节点的世界矩阵也在此步更新）
    m_root->updateWorld(glm::mat4(1.0f), cameraPosition);

    // 2. 收集可见绘制实例（世界矩阵在实例中，GPU 绑定由渲染世界负责）
    m_instances.clear();
    m_root->collectInstances(m_instances);

    // 3. 收集灯光（按场景树 DFS 顺序，应用各节点世界变换）
    m_lightFrameData = {};
    m_root->collectLights(m_lightFrameData);
}

void YalnScene::addLight(std::shared_ptr<YalnLight> light)
{
    if (!light)
    {
        return;
    }
    // 兼容入口：包装成灯光节点挂到根下，使旧调用方自动获得节点化灯光
    auto node = std::make_shared<YalnLightNode>(
        std::move(light), "__light_" + std::to_string(m_lightNodeSeq++));
    m_root->addChild(std::move(node));
}

void YalnScene::clear()
{
    m_root = std::make_shared<YalnGroupNode>("Root");
    m_instances.clear();
    m_lightFrameData = {};
    m_lightNodeSeq = 0;
}
