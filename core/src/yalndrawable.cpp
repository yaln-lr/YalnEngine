#include "../include/yalndrawable.h"

#include "../include/yalnmeshlibrary.h"

YalnMesh* YalnMeshDrawable::mesh() const
{
    return m_library != nullptr ? m_library->get(m_meshHandle) : nullptr;
}
