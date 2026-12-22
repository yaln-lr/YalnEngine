#ifndef YALN_OBJ_LOADER_H
#define YALN_OBJ_LOADER_H

#include "yalnmodelloader.h"

// ============================================================================
//  YalnObjModelLoader —— Wavefront OBJ 加载器
//
//  基于 vendored rapidobj（header-only）。把 OBJ 面索引展开为引擎默认的
//  YalnVertexPCUv（位置+顶点色+UV）三角列表，挂到场景树。
//  顶点色取材质 Kd（无 MTL 时用中性灰），UV 取 vt（无 UV 时补 0），
//  顶点位置做 Y-up → Z-up 转换以匹配引擎轴向约定。
// ============================================================================
class YalnObjModelLoader : public IYalnModelLoader
{
public:
    std::string_view name() const override { return "Wavefront OBJ"; }
    std::vector<std::string> extensions() const override { return { ".obj" }; }

    YalnModelAsset load(const std::filesystem::path& path,
                        YalnModelLoadContext&        context,
                        std::string&                 error) override;

    // 顶点位置坐标转换：OBJ(Y-up, 高度 Y) → 引擎(Z-up, 高度 Z)
    static glm::vec3 toEngineSpace(const glm::vec3& objPosition);
};

#endif // YALN_OBJ_LOADER_H
