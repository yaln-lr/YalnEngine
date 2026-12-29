// CPU端的网格数据
#ifndef YALN_MESH_H
#define YALN_MESH_H

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "yalnvertex.h"
#include "global_type.h"

// 类型化顶点数据视图：替代裸 const void* + 分离的 stride/count 参数。
struct YALN_CORE_EXPORT YalnVertexView
{
    const std::byte* data   = nullptr;
    std::size_t      count  = 0;
    std::size_t      stride = 0;

    [[nodiscard]] bool empty() const noexcept { return data == nullptr || count == 0; }
};

// ============================================================================
//  YalnMesh —— 网格抽象接口（纯虚，不含数据与实现）
//
//  变化点：不同场景的网格来源不同——程序化几何（Cube/Sphere）、文件加载
//  （obj/gltf）、程序生成（地形/噪声）、甚至 GPU 直供顶点流。
//  YalnScene / YalnRenderer 只依赖本接口，新增网格 = 新增派生类，上层零改动。
// ============================================================================
class YALN_CORE_EXPORT YalnMesh {
public:
    virtual ~YalnMesh() = default;

    // 顶点与索引（YalnScene 据此创建 GPU 缓冲）
    virtual const std::vector<uint32_t>& getIndices() const = 0;

    // 顶点布局语义。默认取 defaultForwardVertexLayout()（内置网格兜底）；
    // YalnStaticMesh 派生类无需覆盖——布局在 setVertices<V>() 时自动跟随数据。
    virtual const YalnVertexLayout& getVertexLayout() const
    {
        return defaultForwardVertexLayout();
    }

    // 类型化顶点数据视图（data/count/stride）。默认空视图；
    // 具体网格必须覆盖 vertexView() 提供自己的顶点字节。
    virtual YalnVertexView vertexView() const
    {
        return { nullptr, 0, 0 };
    }

    // 模型矩阵（YalnRenderer 每帧经 Push Constants 上传）
    virtual glm::mat4 getModelMatrix() const = 0;

    // 是否包含可渲染数据
    virtual bool isValid() const = 0;

    // CPU 端内存占用（字节）
    virtual size_t getCPUMemorySize() const = 0;

    // 局部空间包围盒；默认实现不支持（返回 false）。
    // 场景 update() 用它生成绘制项的世界空间包围盒，供后续剔除/排序使用。
    virtual bool getLocalBounds([[maybe_unused]] glm::vec3& minBounds,
                                [[maybe_unused]] glm::vec3& maxBounds) const
    {
        return false;
    }

    // 编辑扩展点：修改单个顶点的局部空间位置（Position 语义为 float3）。
    // 默认不支持；YalnStaticMesh 按顶点布局写入字节缓冲。
    // 修改后调用方需通过 YalnView::rebuildScene() 重新上传 GPU 缓冲。
    virtual bool setVertexPosition([[maybe_unused]] std::uint32_t index,
                                   [[maybe_unused]] const glm::vec3& position)
    {
        return false;
    }
};

// ============================================================================
//  YalnStaticMesh —— 通用静态网格实现（数据驱动顶点格式）
//
//  顶点以字节缓冲存储，布局在 setVertices<V>() 时自动取自 V::layout()。
//  顶点类型的单一事实来源 = 类型自身，网格类不硬编码任何顶点格式；
//  切换顶点格式 = 只改填充处传入的 V（生成代码本来就要跟着变），
//  网格类/接口零改动。管线 config 引用相同布局 + 着色器输入匹配，
//  属着色器侧固有的耦合，无法（也不应）由网格消除。
//
//  绝大多数静态网格都可继承它，子类在构造时 setVertices + 填索引
//  （如 YalnCube / YalnSphere / YalnPcnMesh）。
//  动态网格（每帧改顶点）或 GPU 侧网格可实现 YalnMesh 接口另起炉灶。
// ============================================================================
class YALN_CORE_EXPORT YalnStaticMesh : public YalnMesh {
public:
    YalnStaticMesh() = default;
    virtual ~YalnStaticMesh() = default;

    // ---- YalnMesh 接口实现 ----
    const std::vector<uint32_t>& getIndices() const override { return m_indices; }
    const YalnVertexLayout& getVertexLayout() const override { return *m_layout; }
    YalnVertexView vertexView() const override
    {
        return { m_vertexBytes.data(), m_vertexCount, m_vertexStride };
    }
    glm::mat4 getModelMatrix() const override;
    bool isValid() const override;
    size_t getCPUMemorySize() const override;
    bool getLocalBounds(glm::vec3& minBounds, glm::vec3& maxBounds) const override;

    // ---- 数据驱动顶点填充：布局跟随数据 ----
    // V 必须提供 static const YalnVertexLayout& layout()（内置 preset 均满足）。
    template <class V>
    void setVertices(const std::vector<V>& vertices)
    {
        m_layout       = &V::layout();
        m_vertexStride = sizeof(V);
        m_vertexCount  = vertices.size();
        const auto* first = reinterpret_cast<const std::byte*>(vertices.data());
        m_vertexBytes.assign(first, first + vertices.size() * sizeof(V));
    }

    // ---- 数据操作 ----
    void clear();
    void calculateBounds(glm::vec3& minBounds, glm::vec3& maxBounds) const;
    bool setVertexPosition(std::uint32_t index, const glm::vec3& position) override;
    void setIndices(std::vector<uint32_t> indices) { m_indices = std::move(indices); }

    // 变换参数（保持原有公共字段用法）
    glm::vec3 m_position{0.0f, 0.0f, 0.0f};   // 位置偏移
    glm::vec3 m_rotation{0.0f, 0.0f, 0.0f};   // 旋转角度（弧度）
    glm::vec3 m_scale{1.0f, 1.0f, 1.0f};      // 缩放

protected:
    std::vector<std::byte>  m_vertexBytes;                 // 类型无关的顶点字节
    std::size_t             m_vertexCount  = 0;
    std::size_t             m_vertexStride = 0;
    const YalnVertexLayout* m_layout = &defaultForwardVertexLayout(); // 默认前向格式
    std::vector<uint32_t>   m_indices;
};

// 立方体网格类
class YALN_CORE_EXPORT YalnCube : public YalnStaticMesh
{
public:
    // 立方体网格。轴向约定（Z 轴向上）：l → X（长），w → Y（宽/深），h → Z（高）
    // color：实色填充；负分量（默认）表示使用经典彩虹顶点色
    YalnCube(float l = 1.0f, float w = 1.0f, float h = 1.0f,
             const glm::vec3& color = glm::vec3(-1.0f));
};

// 球体网格类
class YALN_CORE_EXPORT YalnSphere : public YalnStaticMesh
{
public:
    // color：实色填充；负分量（默认）表示使用法线渐变顶点色
    YalnSphere(float radius = 0.5f, int segments = 32,
               const glm::vec3& color = glm::vec3(-1.0f));

    float getRadius() const { return m_radius; }
    int getSegments() const { return m_segments; }

private:
    float m_radius;
    int m_segments;
};

// 四棱锥网格类（底面 w×l 居中于原点，顶点朝 +Z，整体沿 Z 居中）——适合做屋顶
class YALN_CORE_EXPORT YalnPyramid : public YalnStaticMesh
{
public:
    // color：实色填充；负分量（默认）表示使用经典暖色渐变顶点色
    YalnPyramid(float w = 1.0f, float l = 1.0f, float h = 1.0f,
                const glm::vec3& color = glm::vec3(-1.0f));
};

#endif // YALN_MESH_H
