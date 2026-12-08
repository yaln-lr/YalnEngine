#include "../include/yalnpcnmesh.h"

#include <vector>

namespace
{
glm::vec3 faceNormal(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
{
    return glm::normalize(glm::cross(b - a, c - a));
}
}  // namespace

YalnPcnMesh::YalnPcnMesh(float size, float height)
{
    const float h = size * 0.5f;
    const glm::vec3 base[4] = {
        { -h, -h, 0.0f }, { h, -h, 0.0f }, { h, h, 0.0f }, { -h, h, 0.0f }
    };
    const glm::vec3 apex(0.0f, 0.0f, height);

    // 本地构建 PCN 顶点（位置 + 颜色 + 法线），一次性交存——布局自动跟随
    std::vector<YalnVertexPCN> verts;

    auto addFace = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                       const glm::vec3& color)
    {
        const glm::vec3 n = faceNormal(a, b, c);
        const std::uint32_t start = static_cast<std::uint32_t>(verts.size());
        verts.push_back({ a, color, n });
        verts.push_back({ b, color, n });
        verts.push_back({ c, color, n });
        m_indices.push_back(start);
        m_indices.push_back(start + 1);
        m_indices.push_back(start + 2);
    };

    const glm::vec3 sideColor(0.72f, 0.48f, 0.32f);
    const glm::vec3 baseColor(0.55f, 0.55f, 0.58f);
    for (int i = 0; i < 4; ++i)
    {
        const glm::vec3& a = base[i];
        const glm::vec3& b = base[(i + 1) % 4];
        addFace(a, b, apex, sideColor);
    }
    addFace(base[0], base[2], base[1], baseColor);
    addFace(base[0], base[3], base[2], baseColor);

    setVertices(verts);

    m_min = glm::vec3(-h, -h, 0.0f);
    m_max = glm::vec3(h, h, height);
}

bool YalnPcnMesh::getLocalBounds(glm::vec3& minB, glm::vec3& maxB) const
{
    minB = m_min;
    maxB = m_max;
    return true;
}
