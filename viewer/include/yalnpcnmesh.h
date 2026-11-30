#ifndef YALN_PCN_MESH_H
#define YALN_PCN_MESH_H

#include <glm/glm.hpp>
#include <vector>

#include "yalnmesh.h"
#include "yalnvertex.h"

// ============================================================================
//  YalnPcnMesh —— 通用顶点格式的验证网格
//
//  使用 YalnVertexPCN（位置 + 颜色 + 法线），覆盖：
//    - getVertexLayout() → YalnVertexPCN::layout()
//    - vertexView()      → 指向 m_vertices 的类型化视图
//    - getVertices()     → 兼容接口返回空（新代码走 vertexView）
//
//  用途：验证自定义顶点格式从 mesh → layout → PSO → shader 的完整链路。
// ============================================================================
class YalnPcnMesh : public YalnMesh
{
public:
    // 生成一个金字塔：底面 4 顶点 + 顶点，8 个三角形，带法线
    explicit YalnPcnMesh(float size = 1.5f, float height = 2.0f);

    const std::vector<YalnVertexPC>& getVertices() const override { return m_empty; }
    const std::vector<std::uint32_t>& getIndices() const override { return m_indices; }

    const YalnVertexLayout& getVertexLayout() const override
    {
        return YalnVertexPCN::layout();
    }

    YalnVertexView vertexView() const override
    {
        return {
            reinterpret_cast<const std::byte*>(m_vertices.data()),
            m_vertices.size(),
            sizeof(YalnVertexPCN)
        };
    }

    glm::mat4 getModelMatrix() const override { return glm::mat4(1.0f); }
    bool isValid() const override { return !m_vertices.empty() && !m_indices.empty(); }
    std::size_t getCPUMemorySize() const override
    {
        return m_vertices.size() * sizeof(YalnVertexPCN) +
               m_indices.size() * sizeof(std::uint32_t);
    }
    bool getLocalBounds(glm::vec3& minB, glm::vec3& maxB) const override;

private:
    std::vector<YalnVertexPC>   m_empty;
    std::vector<YalnVertexPCN>  m_vertices;
    std::vector<std::uint32_t>  m_indices;
    glm::vec3 m_min{ 0.0f };
    glm::vec3 m_max{ 0.0f };
};

#endif // YALN_PCN_MESH_H
