#ifndef YALN_VERTEX_H
#define YALN_VERTEX_H

#include "global_type.h"

#include <vulkan/vulkan.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

// ============================================================================
//  通用顶点体系
//
//  设计要点：
//    - 顶点 struct 描述 CPU 端数据；
//    - YalnVertexLayout 描述 GPU 如何解释数据（stream + element）；
//    - 内置 preset 覆盖常见格式（P / PC / PN / PCN / PCNUV / PNUV / PCNUVT）；
//    - 每个 preset 内部 location 密集排列，layout 显式记录，不依赖全局硬编码。
//
//  兼容性：YalnVertexPC 的字段顺序、offset、stride 保持原样，
//  旧接口 getBindingDescription() / getAttributeDescriptions() 保留。
// ============================================================================

// 顶点属性语义
enum class YalnVertexSemantic : std::uint16_t
{
    Position,
    Color,
    Normal,
    TexCoord,
    Tangent,
    Bitangent,
    JointIndices,
    JointWeights,
    Custom
};

// 单个顶点属性描述
struct YALN_CORE_EXPORT YalnVertexElement
{
    YalnVertexSemantic semantic   = YalnVertexSemantic::Custom;
    std::uint32_t      semanticIndex = 0;   // 第几套语义（TexCoord0 / Color1 ...）

    std::uint32_t binding  = 0;             // vertex buffer binding
    std::uint32_t location = 0;             // shader location

    vk::Format    format = vk::Format::eR32G32B32Sfloat;
    std::uint32_t offset = 0;               // stream 内字节偏移
    std::uint32_t bytes  = 0;               // 占用字节数（用于校验）

    std::string   customName;               // Custom 语义时的标识
    std::uint32_t customId = 0;
};

// 一个顶点 buffer stream
struct YALN_CORE_EXPORT YalnVertexStream
{
    std::uint32_t       binding   = 0;
    std::uint32_t       stride    = 0;
    vk::VertexInputRate inputRate = vk::VertexInputRate::eVertex;
};

// 顶点布局：一组 stream + element，可生成 Vulkan 顶点输入描述
class YALN_CORE_EXPORT YalnVertexLayout
{
public:
    YalnVertexLayout() = default;
    YalnVertexLayout(std::vector<YalnVertexStream>  streams,
                     std::vector<YalnVertexElement> elements)
        : m_streams(std::move(streams))
        , m_elements(std::move(elements))
    {
    }

    [[nodiscard]] const std::vector<YalnVertexStream>&  streams()  const noexcept { return m_streams; }
    [[nodiscard]] const std::vector<YalnVertexElement>& elements() const noexcept { return m_elements; }
    [[nodiscard]] bool empty() const noexcept { return m_streams.empty() || m_elements.empty(); }

    // 生成 Vulkan 描述（返回的 vector 由调用方持有，足以覆盖 create 调用期）
    [[nodiscard]] std::vector<vk::VertexInputBindingDescription>   toVkBindings() const;
    [[nodiscard]] std::vector<vk::VertexInputAttributeDescription> toVkAttributes() const;

    // 查找属性；找不到返回 nullptr
    [[nodiscard]] const YalnVertexElement* find(
        YalnVertexSemantic semantic, std::uint32_t semanticIndex = 0) const noexcept;

    // 校验：binding 存在、offset+bytes 不超过 stride、location 不重复
    [[nodiscard]] bool validate(std::string* reason = nullptr) const noexcept;

    // 过滤出指定语义的子集（保留原 stream 与 location，不改布局语义）
    [[nodiscard]] YalnVertexLayout filter(
        const std::vector<YalnVertexSemantic>& semantics) const;

private:
    std::vector<YalnVertexStream>  m_streams;
    std::vector<YalnVertexElement> m_elements;
};

// ----------------------------------------------------------------------------
//  内置顶点 preset
// ----------------------------------------------------------------------------

// 仅位置（深度 prepass / 纯色无光照）
struct YALN_CORE_EXPORT YalnVertexP
{
    glm::vec3 pos;

    static const YalnVertexLayout& layout();
    static vk::VertexInputBindingDescription getBindingDescription();
    static std::array<vk::VertexInputAttributeDescription, 1> getAttributeDescriptions();
};

// 位置 + 颜色（默认顶点格式，保持原内存布局）
struct YALN_CORE_EXPORT YalnVertexPC
{
    glm::vec3 pos;
    glm::vec3 color;

    static const YalnVertexLayout& layout();
    static vk::VertexInputBindingDescription getBindingDescription();
    static std::array<vk::VertexInputAttributeDescription, 2> getAttributeDescriptions();
};

// 位置 + 法线（颜色来自材质）
struct YALN_CORE_EXPORT YalnVertexPN
{
    glm::vec3 pos;
    glm::vec3 normal;

    static const YalnVertexLayout& layout();
    static vk::VertexInputBindingDescription getBindingDescription();
    static std::array<vk::VertexInputAttributeDescription, 2> getAttributeDescriptions();
};

// 位置 + 颜色 + 法线
struct YALN_CORE_EXPORT YalnVertexPCN
{
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec3 normal;

    static const YalnVertexLayout& layout();
};

// 位置 + 法线 + UV（常见 glTF 子集）
struct YALN_CORE_EXPORT YalnVertexPNUv
{
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;

    static const YalnVertexLayout& layout();
};

// 位置 + 颜色 + 法线 + UV
struct YALN_CORE_EXPORT YalnVertexPCNUv
{
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec3 normal;
    glm::vec2 uv;

    static const YalnVertexLayout& layout();
};

// 位置 + 颜色 + UV（纹理材质默认格式；32B，法线走屏幕空间导数平面着色）
struct YALN_CORE_EXPORT YalnVertexPCUv
{
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec2 uv;

    static const YalnVertexLayout& layout();
    static vk::VertexInputBindingDescription getBindingDescription();
    static std::array<vk::VertexInputAttributeDescription, 3> getAttributeDescriptions();
};

// 默认前向顶点格式的单一事实来源。
// 网格基类兜底、管线默认顶点输入都引用这里；切换默认格式只改这一处。
[[nodiscard]] inline const YalnVertexLayout& defaultForwardVertexLayout()
{
    return YalnVertexPCUv::layout();
}

// 位置 + 颜色 + 法线 + UV + 切线（切线空间法线贴图）
struct YALN_CORE_EXPORT YalnVertexPCNUvT
{
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;   // xyz = 切线方向，w = 手性

    static const YalnVertexLayout& layout();
};

#endif // YALN_VERTEX_H
