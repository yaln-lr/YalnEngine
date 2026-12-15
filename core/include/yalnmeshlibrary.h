#ifndef YALN_MESH_LIBRARY_H
#define YALN_MESH_LIBRARY_H

// ============================================================================
//  YalnMeshLibrary —— 网格资源注册表（应用级，与材质/纹理/PSO 同层）
//
//  解决的问题：此前网格所有权散落在调用方的 asset 结构里，场景树只持裸指针，
//  析构顺序一旦写错就是悬空引用（mainwin 里曾用注释约定"必须先 clearScene"）。
//  现在网格所有权统一归库：
//    - YalnMeshDrawable 只保存「库引用 + 句柄」，mesh() 时解析；
//    - 场景树 / 渲染世界看到的都是库内稳定地址（unique_ptr 不搬迁）；
//    - 库的生命周期由 YalnRenderResources 管理（比 scene 长），
//      因此清空场景不会让绘制项悬空，反之亦然。
//
//  句柄在 clear() 前稳定；clear() 使全部旧句柄失效。
// ============================================================================

#include <cstddef>
#include <memory>
#include <vector>

#include "global_type.h"
#include "yalnrendertypes.h"

class YalnMesh;

class YALN_CORE_EXPORT YalnMeshLibrary
{
public:
    YalnMeshLibrary() = default;
    ~YalnMeshLibrary();

    YalnMeshLibrary(const YalnMeshLibrary&)            = delete;
    YalnMeshLibrary& operator=(const YalnMeshLibrary&) = delete;

    // 接管网格所有权并返回句柄（nullptr 返回无效句柄）
    YalnMeshHandle add(std::unique_ptr<YalnMesh> mesh);

    YalnMesh*       get(YalnMeshHandle handle) noexcept;
    const YalnMesh* get(YalnMeshHandle handle) const noexcept;

    [[nodiscard]] bool contains(YalnMeshHandle handle) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return m_meshes.size(); }
    [[nodiscard]] bool empty() const noexcept { return m_meshes.empty(); }

    void clear();

private:
    std::vector<std::unique_ptr<YalnMesh>> m_meshes;
};

#endif // YALN_MESH_LIBRARY_H
