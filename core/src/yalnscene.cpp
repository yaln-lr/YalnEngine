#include "../include/yalnscene.h"

#include <array>
#include <limits>

#include "../include/yalnlog.h"
#include "../include/yalnmesh.h"

namespace
{
constexpr const char* kModelRootName = "ModelRoot";
}

YalnScene::YalnScene()
{
    // 主 root 常驻，模型场景 root 作为其子节点挂载：
    // 换模型只替换 m_modelRoot，主 root 上的太阳灯等常驻节点不受影响。
    m_root = std::make_shared<YalnGroupNode>("Root");
    m_modelRoot = std::make_shared<YalnGroupNode>(kModelRootName);
    m_root->addChild(m_modelRoot);
}

void YalnScene::resetFrameData()
{
    m_instances.clear();
    m_lightFrameData = {};
}

// ======================== 场景树 ========================

void YalnScene::setRoot(std::shared_ptr<YalnNode> root)
{
    if (root == nullptr)
    {
        YalnLog::error() << "YalnScene::setRoot: 根节点不能为空，已忽略" << std::endl;
        return;
    }
    // 整体替换主 root 时，将当前模型场景 root 迁挂到新主 root 下，
    // 保持「主 root + 模型子 root」两级结构。
    m_root = std::move(root);
    m_root->removeChild(m_modelRoot->name());
    if (!m_root->addChild(m_modelRoot))
    {
        YalnLog::error() << "YalnScene::setRoot: 无法在新主 root 下挂载模型场景 root" << std::endl;
    }
    resetFrameData();
}

void YalnScene::setModelRoot(std::shared_ptr<YalnNode> root)
{
    if (root == nullptr)
    {
        clearModel();
        return;
    }

    // 卸载旧模型子根（连同其整棵模型场景树），再挂新的：
    // 固定容器名保证 m_root 下始终只有一个模型场景 root。
    m_root->removeChild(kModelRootName);
    auto container = std::make_shared<YalnGroupNode>(kModelRootName);
    if (!container->addChild(std::move(root)))
    {
        YalnLog::error() << "YalnScene::setModelRoot: 无法挂载模型场景树" << std::endl;
        m_root->addChild(container);
        resetFrameData();
        return;
    }
    m_root->addChild(container);
    m_modelRoot = std::move(container);
    resetFrameData();
}

void YalnScene::clearModel()
{
    // 仅清空模型场景树，保留主 root 及其上的太阳灯等常驻节点
    m_root->removeChild(kModelRootName);
    m_modelRoot = std::make_shared<YalnGroupNode>(kModelRootName);
    m_root->addChild(m_modelRoot);
    resetFrameData();
}

void YalnScene::update(const glm::vec3& cameraPosition)
{
    // 1. 自顶向下重算世界矩阵（从主 root 递归覆盖常驻节点与模型树；
    //    相机位置供公告板等行为节点使用，自旋太阳节点的世界矩阵也在此更新）
    m_root->updateWorld(glm::mat4(1.0f), cameraPosition);

    // 2. 收集可见绘制实例（世界矩阵在实例中，GPU 绑定由渲染世界负责）
    m_instances.clear();
    m_root->collectInstances(m_instances);

    // 3. 收集灯光（按场景树 DFS 顺序，应用各节点世界变换）
    m_lightFrameData = {};
    m_root->collectLights(m_lightFrameData);
}

bool YalnScene::worldBounds(glm::vec3& minB, glm::vec3& maxB) const
{
    minB = glm::vec3(std::numeric_limits<float>::max());
    maxB = glm::vec3(std::numeric_limits<float>::lowest());
    bool any = false;

    for (const auto& inst : m_instances)
    {
        if (!inst.drawable || !inst.drawable->mesh())
        {
            continue;
        }
        glm::vec3 localMin, localMax;
        if (!inst.drawable->mesh()->getLocalBounds(localMin, localMax))
        {
            continue;
        }
        // 变换局部包围盒 8 个角点到世界空间并合并
        const std::array<glm::vec3, 8> corners = {
            glm::vec3(localMin.x, localMin.y, localMin.z),
            glm::vec3(localMax.x, localMin.y, localMin.z),
            glm::vec3(localMin.x, localMax.y, localMin.z),
            glm::vec3(localMax.x, localMax.y, localMin.z),
            glm::vec3(localMin.x, localMin.y, localMax.z),
            glm::vec3(localMax.x, localMin.y, localMax.z),
            glm::vec3(localMin.x, localMax.y, localMax.z),
            glm::vec3(localMax.x, localMax.y, localMax.z)
        };
        for (const auto& c : corners)
        {
            const glm::vec3 w = glm::vec3(inst.world * glm::vec4(c, 1.0f));
            minB = glm::min(minB, w);
            maxB = glm::max(maxB, w);
        }
        any = true;
    }
    return any;
}

void YalnScene::addLight(std::shared_ptr<YalnLight> light)
{
    if (!light)
    {
        return;
    }
    // 兼容入口：包装成灯光节点挂到主 root 下，使其不随模型场景切换而丢失
    auto node = std::make_shared<YalnLightNode>(
        std::move(light), "__light_" + std::to_string(m_lightNodeSeq++));
    m_root->addChild(std::move(node));
}

void YalnScene::clear()
{
    // 全清：主 root 与模型子根一并重建（析构/彻底重置时用）
    m_root = std::make_shared<YalnGroupNode>("Root");
    m_modelRoot = std::make_shared<YalnGroupNode>(kModelRootName);
    m_root->addChild(m_modelRoot);
    resetFrameData();
    m_lightNodeSeq = 0;
}
