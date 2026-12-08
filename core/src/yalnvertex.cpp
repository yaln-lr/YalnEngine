#include "../include/yalnvertex.h"

#include <algorithm>
#include <set>
#include <utility>

namespace
{
// 构造一个单 stream 的布局（binding 0，交错顶点，按顶点步进）
YalnVertexLayout makeSingleStream(std::size_t stride,
                                  std::vector<YalnVertexElement> elements)
{
    std::vector<YalnVertexStream> streams;
    streams.push_back(YalnVertexStream{
        0u, static_cast<std::uint32_t>(stride), vk::VertexInputRate::eVertex });
    return YalnVertexLayout(std::move(streams), std::move(elements));
}

YalnVertexElement elem(YalnVertexSemantic semantic,
                       std::uint32_t location,
                       vk::Format format,
                       std::size_t offset,
                       std::size_t bytes,
                       std::uint32_t semanticIndex = 0u)
{
    YalnVertexElement e;
    e.semantic      = semantic;
    e.semanticIndex = semanticIndex;
    e.binding       = 0u;
    e.location      = location;
    e.format        = format;
    e.offset        = static_cast<std::uint32_t>(offset);
    e.bytes         = static_cast<std::uint32_t>(bytes);
    return e;
}

constexpr vk::Format kVec3Format = vk::Format::eR32G32B32Sfloat;
constexpr vk::Format kVec2Format = vk::Format::eR32G32Sfloat;
constexpr vk::Format kVec4Format = vk::Format::eR32G32B32A32Sfloat;
}  // namespace

// ============================================================================
//  YalnVertexLayout
// ============================================================================

std::vector<vk::VertexInputBindingDescription> YalnVertexLayout::toVkBindings() const
{
    std::vector<vk::VertexInputBindingDescription> out;
    out.reserve(m_streams.size());
    for (const auto& s : m_streams)
    {
        out.emplace_back(s.binding, s.stride, s.inputRate);
    }
    return out;
}

std::vector<vk::VertexInputAttributeDescription> YalnVertexLayout::toVkAttributes() const
{
    std::vector<vk::VertexInputAttributeDescription> out;
    out.reserve(m_elements.size());
    for (const auto& e : m_elements)
    {
        out.emplace_back(e.location, e.binding, e.format, e.offset);
    }
    return out;
}

const YalnVertexElement* YalnVertexLayout::find(
    YalnVertexSemantic semantic, std::uint32_t semanticIndex) const noexcept
{
    for (const auto& e : m_elements)
    {
        if (e.semantic == semantic && e.semanticIndex == semanticIndex)
        {
            return &e;
        }
    }
    return nullptr;
}

bool YalnVertexLayout::validate(std::string* reason) const noexcept
{
    auto fail = [reason](const char* msg) noexcept
    {
        if (reason != nullptr)
        {
            *reason = msg;
        }
        return false;
    };

    if (m_streams.empty() || m_elements.empty())
    {
        return fail("顶点布局为空");
    }

    std::set<std::uint32_t> bindings;
    for (const auto& s : m_streams)
    {
        if (!bindings.insert(s.binding).second)
        {
            return fail("顶点 binding 重复");
        }
    }

    std::set<std::uint32_t> locations;
    for (const auto& e : m_elements)
    {
        if (bindings.count(e.binding) == 0)
        {
            return fail("顶点属性的 binding 不存在");
        }
        if (!locations.insert(e.location).second)
        {
            return fail("顶点 location 重复");
        }

        const auto it = std::find_if(m_streams.begin(), m_streams.end(),
                                     [&e](const YalnVertexStream& s)
                                     { return s.binding == e.binding; });
        if (it == m_streams.end() || e.offset + e.bytes > it->stride)
        {
            return fail("顶点属性超出 stream stride");
        }
    }
    return true;
}

YalnVertexLayout YalnVertexLayout::filter(
    const std::vector<YalnVertexSemantic>& semantics) const
{
    std::vector<YalnVertexElement> kept;
    for (const auto& e : m_elements)
    {
        if (std::find(semantics.begin(), semantics.end(), e.semantic) != semantics.end())
        {
            kept.push_back(e);
        }
    }
    return YalnVertexLayout(m_streams, std::move(kept));
}

// ============================================================================
//  内置 preset layout
// ============================================================================

const YalnVertexLayout& YalnVertexP::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexP), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexP, pos), sizeof(glm::vec3))
    });
    return l;
}

vk::VertexInputBindingDescription YalnVertexP::getBindingDescription()
{
    return layout().toVkBindings().front();
}

std::array<vk::VertexInputAttributeDescription, 1> YalnVertexP::getAttributeDescriptions()
{
    const auto attrs = layout().toVkAttributes();
    return { attrs[0] };
}

const YalnVertexLayout& YalnVertexPC::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPC), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPC, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Color, 1, kVec3Format,
             offsetof(YalnVertexPC, color), sizeof(glm::vec3))
    });
    return l;
}

vk::VertexInputBindingDescription YalnVertexPC::getBindingDescription()
{
    return layout().toVkBindings().front();
}

std::array<vk::VertexInputAttributeDescription, 2> YalnVertexPC::getAttributeDescriptions()
{
    const auto attrs = layout().toVkAttributes();
    return { attrs[0], attrs[1] };
}

const YalnVertexLayout& YalnVertexPN::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPN), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPN, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Normal, 1, kVec3Format,
             offsetof(YalnVertexPN, normal), sizeof(glm::vec3))
    });
    return l;
}

vk::VertexInputBindingDescription YalnVertexPN::getBindingDescription()
{
    return layout().toVkBindings().front();
}

std::array<vk::VertexInputAttributeDescription, 2> YalnVertexPN::getAttributeDescriptions()
{
    const auto attrs = layout().toVkAttributes();
    return { attrs[0], attrs[1] };
}

const YalnVertexLayout& YalnVertexPCN::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPCN), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPCN, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Color, 1, kVec3Format,
             offsetof(YalnVertexPCN, color), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Normal, 2, kVec3Format,
             offsetof(YalnVertexPCN, normal), sizeof(glm::vec3))
    });
    return l;
}

const YalnVertexLayout& YalnVertexPNUv::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPNUv), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPNUv, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Normal, 1, kVec3Format,
             offsetof(YalnVertexPNUv, normal), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::TexCoord, 2, kVec2Format,
             offsetof(YalnVertexPNUv, uv), sizeof(glm::vec2))
    });
    return l;
}

const YalnVertexLayout& YalnVertexPCNUv::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPCNUv), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPCNUv, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Color, 1, kVec3Format,
             offsetof(YalnVertexPCNUv, color), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Normal, 2, kVec3Format,
             offsetof(YalnVertexPCNUv, normal), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::TexCoord, 3, kVec2Format,
             offsetof(YalnVertexPCNUv, uv), sizeof(glm::vec2))
    });
    return l;
}

const YalnVertexLayout& YalnVertexPCUv::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPCUv), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPCUv, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Color, 1, kVec3Format,
             offsetof(YalnVertexPCUv, color), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::TexCoord, 2, kVec2Format,
             offsetof(YalnVertexPCUv, uv), sizeof(glm::vec2))
    });
    return l;
}

vk::VertexInputBindingDescription YalnVertexPCUv::getBindingDescription()
{
    return layout().toVkBindings().front();
}

std::array<vk::VertexInputAttributeDescription, 3> YalnVertexPCUv::getAttributeDescriptions()
{
    const auto attrs = layout().toVkAttributes();
    return { attrs[0], attrs[1], attrs[2] };
}

const YalnVertexLayout& YalnVertexPCNUvT::layout()
{
    static const YalnVertexLayout l = makeSingleStream(sizeof(YalnVertexPCNUvT), {
        elem(YalnVertexSemantic::Position, 0, kVec3Format,
             offsetof(YalnVertexPCNUvT, pos), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Color, 1, kVec3Format,
             offsetof(YalnVertexPCNUvT, color), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::Normal, 2, kVec3Format,
             offsetof(YalnVertexPCNUvT, normal), sizeof(glm::vec3)),
        elem(YalnVertexSemantic::TexCoord, 3, kVec2Format,
             offsetof(YalnVertexPCNUvT, uv), sizeof(glm::vec2)),
        elem(YalnVertexSemantic::Tangent, 4, kVec4Format,
             offsetof(YalnVertexPCNUvT, tangent), sizeof(glm::vec4))
    });
    return l;
}
