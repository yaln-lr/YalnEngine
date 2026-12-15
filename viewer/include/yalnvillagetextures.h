// ============================================================================
//  村庄程序化纹理与材质集合
//
//  纹理生成策略：**灰度细节纹理**（亮度 0.55..1.0 的噪声/图案，无色相），
//  GPU 侧 albedo = 贴图 × 顶点色 × 材质乘色——色相完全由现有顶点色驱动，
//  贴图只提供表面细节（砖缝/瓦片/木板/波纹…），避免双重染色发暗。
//
//  句柄在首次加载场景时创建并常驻（渲染器生命周期），重复加载复用。
//  详见 docs/纹理材质系统设计说明.md。
// ============================================================================
#ifndef YALN_VILLAGE_TEXTURES_H
#define YALN_VILLAGE_TEXTURES_H

#include <cstdint>
#include <vector>

#include "yalnrendertypes.h"   // YalnMaterialHandle / YalnTextureHandle

// 单张程序化生成的 RGBA 纹理（4 字节/像素，行主序）
struct YalnProcTexture
{
    int width  = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

namespace yalnproc
{
// 各部位灰度细节纹理（256×256）
YalnProcTexture makePlaster();    // 墙面：细腻噪点 + 淡砖缝
YalnProcTexture makeRoofTiles();  // 屋顶：陶瓦行叠
YalnProcTexture makeGrass();      // 草地：深浅斑点
YalnProcTexture makeDirt();       // 土路：车辙暗带 + 噪点
YalnProcTexture makeWood();       // 木板：板条 + 木纹
YalnProcTexture makeBark();       // 树皮：纵向条纹
YalnProcTexture makeStone();      // 山石/岩石：粗噪点
YalnProcTexture makeWater();      // 水面：波纹带
YalnProcTexture makeGlass();      // 窗户：玻璃 + 边框
YalnProcTexture makeLeaf();       // 树冠：叶簇斑点
}  // namespace yalnproc

// ============================================================================
//  村庄材质集合：部位 → 材质句柄（含贴图槽位）
//  无贴图部位（电线/风车叶片/雪帽/灯泡等）不建材质，走默认白色兜底。
// ============================================================================
struct YalnVillageMaterials
{
    bool ready = false;   // 纹理/材质是否已创建（幂等复用）

    // ---- 贴图槽位（创建后不变化）----
    YalnTextureHandle plaster{};
    YalnTextureHandle roofTiles{};
    YalnTextureHandle grass{};
    YalnTextureHandle dirt{};
    YalnTextureHandle wood{};
    YalnTextureHandle bark{};
    YalnTextureHandle stone{};
    YalnTextureHandle water{};
    YalnTextureHandle glass{};
    YalnTextureHandle leaf{};

    // ---- 部位材质 ----
    YalnMaterialHandle groundMat{};   // 草地地面
    YalnMaterialHandle waterMat{};    // 湖面/河面
    YalnMaterialHandle wallMat{};     // 房屋墙面
    YalnMaterialHandle roofMat{};     // 尖顶屋顶
    YalnMaterialHandle flatRoofMat{}; // 平顶屋顶
    YalnMaterialHandle roadMat{};     // 道路
    YalnMaterialHandle woodMat{};     // 木桥/电线杆/横担/门
    YalnMaterialHandle barkMat{};     // 树干
    YalnMaterialHandle stoneMat{};    // 山体/岩石
    YalnMaterialHandle glassMat{};    // 窗户
    YalnMaterialHandle leafMat{};     // 树冠/灌木
};

#endif // YALN_VILLAGE_TEXTURES_H
