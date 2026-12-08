#ifndef YALN_PCN_MESH_H
#define YALN_PCN_MESH_H

#include <glm/glm.hpp>

#include "yalnmesh.h"
#include "yalnvertex.h"

// ============================================================================
//  YalnPcnMesh —— 自定义顶点格式（YalnVertexPCN）全链路验证网格
//
//  数据驱动版：不再覆盖 getVertexLayout()/vertexView()——把 YalnVertexPCN
//  数组交给 YalnStaticMesh::setVertices()，布局自动跟随数据（V::layout()）。
//
//  全链路：setVertices(V) → V::layout() → YalnScene GPU 缓冲打包
//          → 管线 config.vertexLayout → 着色器输入匹配。
//  新增自定义格式只需两步：定义顶点 struct + layout() preset，然后 setVertices。
// ============================================================================
class YalnPcnMesh : public YalnStaticMesh
{
public:
    // 生成一个金字塔：底面 4 顶点 + 顶点，8 个三角形，带法线
    explicit YalnPcnMesh(float size = 1.5f, float height = 2.0f);

    bool getLocalBounds(glm::vec3& minB, glm::vec3& maxB) const override;

private:
    glm::vec3 m_min{ 0.0f };
    glm::vec3 m_max{ 0.0f };
};

#endif // YALN_PCN_MESH_H
