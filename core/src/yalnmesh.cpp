#include "../include/YalnMesh.h"
#include <cmath>
#include <cstring>

// ==================== YalnStaticMesh：通用静态网格实现 ====================

glm::mat4 YalnStaticMesh::getModelMatrix() const {
    glm::mat4 model = glm::identity<glm::mat4>();
    model = glm::translate(model, m_position);
    model = glm::rotate(model, m_rotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
    model = glm::rotate(model, m_rotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
    model = glm::rotate(model, m_rotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
    model = glm::scale(model, m_scale);
    return model;
}

// 检查是否有效
bool YalnStaticMesh::isValid() const {
    return m_vertexCount > 0 && !m_indices.empty();
}

// 获取内存占用（字节）
size_t YalnStaticMesh::getCPUMemorySize() const {
    return m_vertexBytes.size() + m_indices.size() * sizeof(uint32_t);
}

// 清空数据
void YalnStaticMesh::clear() {
    m_vertexBytes.clear();
    m_vertexBytes.shrink_to_fit();
    m_indices.clear();
    m_indices.shrink_to_fit();
    m_vertexCount  = 0;
    m_vertexStride = 0;
    m_layout       = &YalnVertexPCUv::layout();
}

// 计算包围盒（数据驱动：按布局查找 Position 语义的偏移，逐顶点步进读取）
void YalnStaticMesh::calculateBounds(glm::vec3& minBounds, glm::vec3& maxBounds) const {
    const auto* posElem = m_layout->find(YalnVertexSemantic::Position);
    if (m_vertexCount == 0 || posElem == nullptr ||
        posElem->format != vk::Format::eR32G32B32Sfloat)
    {
        return;
    }

    const std::size_t posOffset = posElem->offset;
    const std::byte* base = m_vertexBytes.data();
    auto posAt = [&](std::size_t i) {
        glm::vec3 p;
        std::memcpy(&p, base + i * m_vertexStride + posOffset, sizeof(glm::vec3));
        return p;
    };

    minBounds = maxBounds = posAt(0);
    for (std::size_t i = 1; i < m_vertexCount; ++i) {
        const glm::vec3 p = posAt(i);
        minBounds = glm::min(minBounds, p);
        maxBounds = glm::max(maxBounds, p);
    }
}

bool YalnStaticMesh::getLocalBounds(glm::vec3& minBounds, glm::vec3& maxBounds) const {
    if (m_vertexCount == 0) {
        return false;
    }
    calculateBounds(minBounds, maxBounds);
    return true;
}

bool YalnStaticMesh::setVertexPosition(std::uint32_t index, const glm::vec3& position) {
    const auto* posElem = m_layout->find(YalnVertexSemantic::Position);
    if (index >= m_vertexCount || posElem == nullptr ||
        posElem->format != vk::Format::eR32G32B32Sfloat ||
        m_vertexStride < posElem->offset + sizeof(glm::vec3))
    {
        return false;
    }
    std::byte* dst = m_vertexBytes.data() + static_cast<std::size_t>(index) * m_vertexStride
                   + posElem->offset;
    std::memcpy(dst, &position, sizeof(glm::vec3));
    return true;
}

// ==================== YalnCube ====================

// 立方体构造函数
YalnCube::YalnCube(float l, float w, float h, const glm::vec3& color) {
    // 轴向约定（Z 轴向上）：l → X（长），w → Y（宽/深），h → Z（高）
    // 顶点分量顺序 (x, y, z)：x=±hl, y=±hw, z=±hh
    float hl = l * 0.5f;
    float hw = w * 0.5f;
    float hh = h * 0.5f;

    // 每面 4 个独立顶点（贴图需要逐面 UV 0..1；顶点色保持彩虹风格按面分配），
    // 索引含义与旧版 8 顶点布局一致，只是共享角点拆分为逐面副本。
    const glm::vec2 uvq[4] = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}
    };
    // 每面基准色（对应旧版各面角点色系的代表色）
    const glm::vec3 faceColor[6] = {
        {1.0f, 0.25f, 0.25f},   // 前面 (Z+)
        {0.25f, 1.0f, 1.0f},    // 右面
        {0.60f, 0.25f, 1.0f},   // 后面 (Z-)
        {1.0f, 0.60f, 0.25f},   // 左面
        {1.0f, 1.0f, 0.25f},    // 上面
        {0.25f, 1.0f, 0.25f}    // 下面
    };

    // 本地构建（PCUv），末尾经 setVertices 一次性交存（布局自动跟随）
    std::vector<YalnVertexPCUv> verts;

    // 每面顶点生成辅助：positions[4] 为该面四角
    auto addFace = [&](const glm::vec3 (&positions)[4], int face) {
        for (int i = 0; i < 4; i++)
        {
            verts.push_back({positions[i], faceColor[face], uvq[i]});
        }
    };

    const glm::vec3 front[4] = {
        {-hl, -hw,  hh}, { hl, -hw,  hh}, { hl,  hw,  hh}, {-hl,  hw,  hh}};
    const glm::vec3 right[4] = {
        { hl, -hw,  hh}, { hl, -hw, -hh}, { hl,  hw, -hh}, { hl,  hw,  hh}};
    const glm::vec3 back[4] = {
        { hl, -hw, -hh}, {-hl, -hw, -hh}, {-hl,  hw, -hh}, { hl,  hw, -hh}};
    const glm::vec3 left[4] = {
        {-hl, -hw, -hh}, {-hl, -hw,  hh}, {-hl,  hw,  hh}, {-hl,  hw, -hh}};
    const glm::vec3 top[4] = {
        {-hl,  hw,  hh}, { hl,  hw,  hh}, { hl,  hw, -hh}, {-hl,  hw, -hh}};
    const glm::vec3 bottom[4] = {
        {-hl, -hw, -hh}, { hl, -hw, -hh}, { hl, -hw,  hh}, {-hl, -hw,  hh}};

    addFace(front, 0);    //  0- 3
    addFace(right, 1);    //  4- 7
    addFace(back, 2);     //  8-11
    addFace(left, 3);     // 12-15
    addFace(top, 4);      // 16-19
    addFace(bottom, 5);   // 20-23

    // 12个三角形，36个索引
    std::vector<uint32_t> cubeIndices = {
        // 前面
        0, 1, 2,  2, 3, 0,
        // 右面
        4, 5, 6,  6, 7, 4,
        // 后面
        8, 9, 10,  10, 11, 8,
        // 左面
        12, 13, 14,  14, 15, 12,
        // 上面
        16, 17, 18,  18, 19, 16,
        // 下面
        20, 21, 22,  22, 23, 20
    };

    m_indices = std::move(cubeIndices);

    // 实色模式：color 任一分量非负时覆盖全部顶点色
    if (color.r >= 0.0f || color.g >= 0.0f || color.b >= 0.0f)
    {
        for (auto& v : verts) { v.color = color; }
    }

    setVertices(verts);
}

// ==================== YalnPyramid ====================

// 四棱锥：底面矩形（w×l）中心在原点、位于 z=-h/2，顶点在 z=+h/2
YalnPyramid::YalnPyramid(float w, float l, float h, const glm::vec3& color) {
    const float hw = w * 0.5f;
    const float hl = l * 0.5f;
    const float hh = h * 0.5f;

    // 逐面独立顶点（贴图 UV）；底角色沿用原配色，侧面共享同一顶点色
    const glm::vec3 cSW{1.00f, 0.55f, 0.25f};
    const glm::vec3 cSE{0.95f, 0.45f, 0.20f};
    const glm::vec3 cNE{0.90f, 0.40f, 0.18f};
    const glm::vec3 cNW{1.00f, 0.50f, 0.22f};
    const glm::vec3 cApex{1.00f, 0.75f, 0.35f};

    const glm::vec3 pSW{-hw, -hl, -hh};
    const glm::vec3 pSE{ hw, -hl, -hh};
    const glm::vec3 pNE{ hw,  hl, -hh};
    const glm::vec3 pNW{-hw,  hl, -hh};
    const glm::vec3 pApex{0.0f, 0.0f, hh};

    std::vector<YalnVertexPCUv> verts;

    auto addTri = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                      const glm::vec3& ca, const glm::vec3& cb, const glm::vec3& cc,
                      const glm::vec2& ua, const glm::vec2& ub, const glm::vec2& uc) {
        verts.push_back({a, ca, ua});
        verts.push_back({b, cb, ub});
        verts.push_back({c, cc, uc});
    };

    // 侧面 UV：底边两角 (0,0)(1,0)，锥顶 (0.5,1)——屋顶贴图沿斜面自然铺开
    // 南面 (y=-hl)
    addTri(pSW, pSE, pApex, cSW, cSE, cApex, {0,0}, {1,0}, {0.5f,1});
    // 东面 (x=+hw)
    addTri(pSE, pNE, pApex, cSE, cNE, cApex, {0,0}, {1,0}, {0.5f,1});
    // 北面 (y=+hl)
    addTri(pNE, pNW, pApex, cNE, cNW, cApex, {0,0}, {1,0}, {0.5f,1});
    // 西面 (x=-hw)
    addTri(pNW, pSW, pApex, cNW, cSW, cApex, {0,0}, {1,0}, {0.5f,1});

    // 底面 (z=-hh，法向 -Z)：四角独立 UV
    verts.push_back({pSW, cSW, {0,0}});
    verts.push_back({pSE, cSE, {1,0}});
    verts.push_back({pNE, cNE, {1,1}});
    verts.push_back({pNW, cNW, {0,1}});

    // 索引（外看逆时针）：四个侧面 + 底面两三角
    std::vector<uint32_t> pyramidIndices = {
        // 南面 (y=-hl)
        0, 1, 2,
        // 东面 (x=+hw)
        3, 4, 5,
        // 北面 (y=+hl)
        6, 7, 8,
        // 西面 (x=-hw)
        9, 10, 11,
        // 底面 (z=-hh，法向 -Z)
        12, 14, 13,
        12, 15, 14
    };

    m_indices = std::move(pyramidIndices);

    // 实色模式：color 任一分量非负时覆盖全部顶点色
    if (color.r >= 0.0f || color.g >= 0.0f || color.b >= 0.0f)
    {
        for (auto& v : verts) { v.color = color; }
    }

    setVertices(verts);
}

// ==================== YalnSphere ====================

// 球体构造函数 (经纬度法)
YalnSphere::YalnSphere(float radius, int segments, const glm::vec3& color)
    : m_radius(radius), m_segments(segments) {

    std::vector<YalnVertexPCUv> verts;

    for (int y = 0; y <= segments; y++) {
        float theta = glm::pi<float>() * y / segments;
        float sinTheta = std::sin(theta);
        float cosTheta = std::cos(theta);

        for (int x = 0; x <= segments; x++) {
            float phi = 2.0f * glm::pi<float>() * x / segments;
            float sinPhi = std::sin(phi);
            float cosPhi = std::cos(phi);

            // 计算位置
            glm::vec3 pos = glm::vec3(
                cosPhi * sinTheta,
                cosTheta,
                sinPhi * sinTheta
            ) * radius;

            // 计算法线 (= 归一化位置)
            glm::vec3 normal = glm::normalize(pos);

            // 颜色基于法线
            glm::vec3 color = (normal + 1.0f) * 0.5f;

            // 经纬 UV：u 沿经度、v 沿纬度（v=0 北极）
            glm::vec2 uv = { static_cast<float>(x) / segments,
                             static_cast<float>(y) / segments };

            verts.push_back({pos, color, uv});
        }
    }

    // 实色模式：color 任一分量非负时覆盖全部顶点色
    if (color.r >= 0.0f || color.g >= 0.0f || color.b >= 0.0f)
    {
        for (auto& v : verts) { v.color = color; }
    }

    setVertices(verts);

    // 生成索引
    for (int y = 0; y < segments; y++) {
        for (int x = 0; x < segments; x++) {
            int i0 = y * (segments + 1) + x;
            int i1 = i0 + 1;
            int i2 = (y + 1) * (segments + 1) + x;
            int i3 = i2 + 1;

            // 两个三角形组成一个四边形
            m_indices.push_back(i0);
            m_indices.push_back(i1);
            m_indices.push_back(i2);

            m_indices.push_back(i1);
            m_indices.push_back(i3);
            m_indices.push_back(i2);
        }
    }
}
