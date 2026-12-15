#include "../include/yalnmeshlibrary.h"

#include "../include/yalnmesh.h"

YalnMeshLibrary::~YalnMeshLibrary() = default;

YalnMeshHandle YalnMeshLibrary::add(std::unique_ptr<YalnMesh> mesh)
{
    if (mesh == nullptr)
    {
        return YALN_INVALID_MESH;
    }
    m_meshes.push_back(std::move(mesh));
    return YalnMeshHandle(static_cast<std::uint32_t>(m_meshes.size() - 1));
}

YalnMesh* YalnMeshLibrary::get(YalnMeshHandle handle) noexcept
{
    if (!handle.valid() || handle.value() >= m_meshes.size())
    {
        return nullptr;
    }
    return m_meshes[handle.value()].get();
}

const YalnMesh* YalnMeshLibrary::get(YalnMeshHandle handle) const noexcept
{
    if (!handle.valid() || handle.value() >= m_meshes.size())
    {
        return nullptr;
    }
    return m_meshes[handle.value()].get();
}

bool YalnMeshLibrary::contains(YalnMeshHandle handle) const noexcept
{
    return handle.valid() && handle.value() < m_meshes.size();
}

void YalnMeshLibrary::clear()
{
    m_meshes.clear();
}
