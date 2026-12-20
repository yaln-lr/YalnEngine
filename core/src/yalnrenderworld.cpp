#include "../include/yalnrenderworld.h"

#include <algorithm>
#include <array>
#include <limits>

#include "../include/yalnbuffer.h"
#include "../include/yalncamera.h"
#include "../include/yalnlog.h"
#include "../include/yalnmesh.h"
#include "../include/yalnscene.h"
#include "../include/yalndrawable.h"

bool YalnRenderWorld::sync(const IYalnScene&           scene,
                           const IYalnDevice&          device,
                           const vk::raii::CommandPool& commandPool)
{
    m_gpuMeshes.clear();
    m_meshToGpu.clear();

    // 1. 收集唯一网格（同一网格多处引用只建一份缓冲）
    std::vector<const YalnMesh*> uniqueMeshes;
    for (const YalnDrawableInstance& instance : scene.instances())
    {
        const YalnMesh* mesh = instance.drawable != nullptr ? instance.drawable->mesh() : nullptr;
        if (mesh == nullptr || !mesh->isValid())
        {
            continue;
        }
        if (m_meshToGpu.find(mesh) != m_meshToGpu.end())
        {
            continue;
        }
        m_meshToGpu.emplace(mesh, uniqueMeshes.size());
        uniqueMeshes.push_back(mesh);
    }

    if (uniqueMeshes.empty())
    {
        YalnLog::error() << "YalnRenderWorld::sync: 场景中没有可绘制的网格" << std::endl;
        return false;
    }

    // 2. 上传
    m_gpuMeshes.reserve(uniqueMeshes.size());
    for (std::size_t i = 0; i < uniqueMeshes.size(); ++i)
    {
        const YalnMesh* mesh = uniqueMeshes[i];
        const std::vector<std::uint32_t>& indices = mesh->getIndices();
        const YalnVertexView vertices = mesh->vertexView();

        if (vertices.empty() || vertices.stride == 0 || indices.empty())
        {
            continue;
        }

        YalnGpuMesh gpuMesh;
        gpuMesh.indexCount = static_cast<std::uint32_t>(indices.size());

        const vk::DeviceSize vertexSize = vertices.stride * vertices.count;
        if (!YalnBuffer::uploadDeviceLocal(device, commandPool,
                                           vertices.data, vertexSize,
                                           vk::BufferUsageFlagBits::eVertexBuffer,
                                           gpuMesh.vertexBuffer))
        {
            m_meshToGpu.erase(mesh);   // 失败项不能留在映射里，否则 buildFrame 越界
            continue;
        }

        const vk::DeviceSize indexSize = sizeof(indices[0]) * indices.size();
        if (!YalnBuffer::uploadDeviceLocal(device, commandPool,
                                           indices.data(), indexSize,
                                           vk::BufferUsageFlagBits::eIndexBuffer,
                                           gpuMesh.indexBuffer))
        {
            m_meshToGpu.erase(mesh);
            continue;
        }

        // 去重表需指向最终下标：上传失败的网格从映射中剔除
        m_meshToGpu[mesh] = m_gpuMeshes.size();
        m_gpuMeshes.push_back(std::move(gpuMesh));

        YalnLog::info() << "YalnRenderWorld: mesh buffer created [" << i << "] (vertices: "
                        << vertices.count << ", indices: " << indices.size() << ")" << std::endl;
    }

    return !m_gpuMeshes.empty();
}

void YalnRenderWorld::buildFrame(const IYalnScene& scene, YalnCamera* camera)
{
    m_drawItems.clear();
    m_lastCulled = 0;

    const std::vector<YalnDrawableInstance>& instances = scene.instances();
    m_lastInstances = instances.size();
    m_drawItems.reserve(instances.size());

    // 视锥剔除：从相机 viewProj 提取平面。camera 为空或关闭剔除时退化为全量提交。
    const bool doCull = m_frustumCulling && camera != nullptr;
    YalnFrustum frustum;
    if (doCull)
    {
        frustum.setFromViewProjection(camera->getMatrix());
    }

    for (const YalnDrawableInstance& instance : instances)
    {
        const YalnDrawable* drawable = instance.drawable;
        if (drawable == nullptr)
        {
            continue;
        }

        const YalnMesh* mesh = drawable->mesh();
        const auto it = m_meshToGpu.find(mesh);
        if (it == m_meshToGpu.end())
        {
            // GPU 缓冲未构建（改树后忘了 sync）：跳过该项而不是崩溃
            continue;
        }

        YalnDrawItem item;
        item.gpuMesh            = &m_gpuMeshes[it->second];
        item.world              = instance.world;
        item.material           = drawable->material();
        item.passMask           = drawable->passMask();

        // 定长拷贝叠加材质（每帧无堆分配）；超出上限的部分忽略
        const std::vector<YalnMaterialHandle>& overlays = drawable->overlayMaterials();
        const std::size_t overlayCount =
            std::min<std::size_t>(overlays.size(), YALN_MAX_OVERLAY_MATERIALS);
        for (std::size_t i = 0; i < overlayCount; ++i)
        {
            item.overlayMaterials[i] = overlays[i];
        }
        item.overlayCount = static_cast<std::uint8_t>(overlayCount);

        item.pipelineOverride   = drawable->pipelineOverride();
        item.mesh               = mesh;

        glm::vec3 localMin(0.0f);
        glm::vec3 localMax(0.0f);
        if (mesh != nullptr && mesh->getLocalBounds(localMin, localMax))
        {
            const std::array<glm::vec3, 8> corners = {
                glm::vec3(localMin.x, localMin.y, localMin.z),
                glm::vec3(localMax.x, localMin.y, localMin.z),
                glm::vec3(localMin.x, localMax.y, localMin.z),
                glm::vec3(localMax.x, localMax.y, localMin.z),
                glm::vec3(localMin.x, localMin.y, localMax.z),
                glm::vec3(localMax.x, localMin.y, localMax.z),
                glm::vec3(localMin.x, localMax.y, localMax.z),
                glm::vec3(localMax.x, localMax.y, localMax.z)
            };

            item.boundsMin = glm::vec3(std::numeric_limits<float>::max());
            item.boundsMax = glm::vec3(std::numeric_limits<float>::lowest());

            for (const glm::vec3& corner : corners)
            {
                const glm::vec3 worldCorner =
                    glm::vec3(instance.world * glm::vec4(corner, 1.0f));
                item.boundsMin = glm::min(item.boundsMin, worldCorner);
                item.boundsMax = glm::max(item.boundsMax, worldCorner);
            }
            item.boundsValid = true;
        }

        // 视锥剔除：仅对有有效包围盒的实例生效；无包围盒一律保留（保守）
        if (doCull && item.boundsValid &&
            !frustum.intersectsAABB(item.boundsMin, item.boundsMax))
        {
            ++m_lastCulled;
            continue;
        }

        m_drawItems.push_back(std::move(item));
    }
}

const YalnGpuMesh* YalnRenderWorld::gpuMeshFor(const YalnMesh* mesh) const
{
    const auto it = m_meshToGpu.find(mesh);
    return it != m_meshToGpu.end() ? &m_gpuMeshes[it->second] : nullptr;
}

void YalnRenderWorld::clear()
{
    m_drawItems.clear();
    m_meshToGpu.clear();
    m_gpuMeshes.clear();
}
