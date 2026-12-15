#ifndef YALN_SCENE_FACTORY_H
#define YALN_SCENE_FACTORY_H

#include <memory>
#include <vector>

#include "yalnmesh.h"
#include "yalnmeshlibrary.h"
#include "yalnlight.h"
#include "yalnnode.h"
#include "yalnvillagetextures.h"

// ============================================================================
//  YalnSceneAsset —— 工厂产出物
//
//  网格所有权已上移到 YalnMeshLibrary（应用级资源，由 YalnRenderResources 持有），
//  绘制项只保存「库引用 + 句柄」。因此 asset 只负责场景树与灯光：
//    - asset 可以随意移动/销毁，场景树中的网格引用不受影响；
//    - 调用方不再需要"先清空场景再销毁网格"的析构顺序约定。
// ============================================================================
struct YalnSceneAsset
{
    std::unique_ptr<YalnNode>                 root;
    std::vector<std::unique_ptr<YalnLight>>   lights;

    bool empty() const { return root == nullptr; }
};

// ============================================================================
//  YalnSceneFactory —— 场景构建工厂
//
//  把 View 层从"具体场景怎么搭"中解耦：工厂只产出场景树 + 灯光，
//  网格通过传入的库注册（工厂不接管库的生命周期）。
//  调用方负责 setRoot / addLight / rebuildScene。
// ============================================================================
class YalnSceneFactory
{
public:
    // meshes：网格注册表（通常来自 YalnView::meshLibrary()）；
    // mats 非空时为各部位 drawable 挂纹理材质（见 yalnvillagetextures.h），
    // 为 nullptr 时走默认白色兜底（与无纹理时代观感一致）。
    static YalnSceneAsset createVillage(YalnMeshLibrary& meshes,
                                        const YalnVillageMaterials* mats = nullptr);

    static YalnSceneAsset createEmpty();
};

#endif // YALN_SCENE_FACTORY_H
