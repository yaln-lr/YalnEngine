#include "../include/yalnobjloader.h"

#include "yalnview.h"
#include "yalnvertex.h"
#include "yalnmesh.h"
#include "yalndrawable.h"
#include "yalnnode.h"
#include "yalnlight.h"
#include "yalnmateriallibrary.h"
#include "yalntexture.h"
#include "yalnlog.h"

#include <rapidobj/rapidobj.hpp>

#include <QImage>

#include <algorithm>
#include <filesystem>
#include <unordered_map>
#include <utility>

namespace {

// rapidobj 的面索引用 (position, texcoord, normal) 三元组表达。
// 引擎默认顶点格式是 PCUv，法线由 shader 的 dFdx/dFdy 屏幕空间导数求得，
// 不读取任何 normal 属性——因此去重键只取 (position, texcoord)，忽略 normal。
// 目标模型有 115 万个各不相同的法线索引，若纳入去重键会把 178 万个位置
// 膨胀成 832 万个顶点；忽略后顶点数回落到位置数级别，显存与帧率大幅改善。
struct VertexIndexKey
{
    int position;
    int texcoord;

    bool operator==(const VertexIndexKey& other) const noexcept
    {
        return position == other.position && texcoord == other.texcoord;
    }
};

struct VertexIndexKeyHash
{
    std::size_t operator()(const VertexIndexKey& k) const noexcept
    {
        std::size_t h = std::hash<int>{}(k.position);
        h ^= std::hash<int>{}(k.texcoord) + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h;
    }
};

// 承载导入网格：仅暴露索引写入（基类只提供模板顶点填充）
class ImportedObjMesh : public YalnStaticMesh
{
public:
    void setIndexData(std::vector<std::uint32_t> indices)
    {
        m_indices = std::move(indices);
    }
};

inline glm::vec3 readVec3(const float* p)
{
    return glm::vec3(p[0], p[1], p[2]);
}

} // namespace

glm::vec3 YalnObjModelLoader::toEngineSpace(const glm::vec3& p)
{
    // OBJ 约定：+Y 向上；引擎约定：+Z 向上。
    // 映射 (x, y, z)_obj → (x, -z, y)_engine，保持右手系与朝向一致。
    return glm::vec3(p.x, -p.z, p.y);
}

YalnModelAsset YalnObjModelLoader::load(const std::filesystem::path& path,
                                        YalnModelLoadContext&        context,
                                        std::string&                 error)
{
    YalnModelAsset asset;
    try
    {
        auto result = rapidobj::ParseFile(path, rapidobj::MaterialLibrary::Default());
        if (result.error)
        {
            error = "rapidobj 解析失败: " + result.error.code.message() +
                    " (第 " + std::to_string(result.error.line_num) + " 行)";
            return asset;
        }

        rapidobj::Triangulate(result);

        const auto& attributes = result.attributes;
        if (attributes.positions.empty())
        {
            error = "OBJ 文件没有顶点数据";
            return asset;
        }

        const bool hasUv = attributes.texcoords.size() > 0;

        // 全局包围盒（引擎空间），用于自动取景
        glm::vec3 boundsMin(1e30f);
        glm::vec3 boundsMax(-1e30f);
        for (std::size_t i = 0; i + 2 < attributes.positions.size(); i += 3)
        {
            const glm::vec3 p = toEngineSpace(readVec3(&attributes.positions[i]));
            boundsMin = glm::min(boundsMin, p);
            boundsMax = glm::max(boundsMax, p);
        }

        // 统计每个材质（按 material_id）的面数，便于分材质建网格
        std::unordered_map<int, std::size_t> faceCountByMaterial;
        std::size_t totalFaces = 0;
        for (const auto& shape : result.shapes)
        {
            const auto& mesh = shape.mesh;
            const std::size_t faceCount = mesh.num_face_vertices.size();
            for (std::size_t f = 0; f < faceCount; ++f)
            {
                const int materialId = mesh.material_ids.empty() ? -1 : mesh.material_ids[f];
                ++faceCountByMaterial[materialId];
                ++totalFaces;
            }
        }

        if (totalFaces == 0)
        {
            error = "OBJ 文件没有三角面";
            return asset;
        }

        auto root = std::make_shared<YalnGroupNode>("OBJ:" + path.stem().string());
        asset.displayName = path.stem().string();

        YalnView& view = context.view;
        YalnMeshLibrary& meshes = *view.meshLibrary();

        // MTL 的 map_Kd 是相对路径（相对 OBJ/MTL 所在目录）。同一张贴图被
        // 多个材质引用时只解码上传一次，避免占满纹理槽位（YALN_MAX_TEXTURE_SLOTS）。
        std::unordered_map<std::string, YalnTextureHandle> textureCache;
        const std::filesystem::path baseDir = path.parent_path();

        auto loadDiffuseTexture = [&](const std::string& texname) -> YalnTextureHandle
        {
            if (texname.empty())
            {
                return YalnTextureHandle{};
            }

            // 缓存键用规范化后的路径字符串（相对路径统一拼到 OBJ 目录）
            std::filesystem::path texPath(texname);
            if (texPath.is_relative())
            {
                texPath = baseDir / texPath;
            }
            texPath = texPath.lexically_normal();
            const std::string key = texPath.string();

            auto cached = textureCache.find(key);
            if (cached != textureCache.end())
            {
                return cached->second;
            }

            YalnTextureHandle handle;
            QImage image(QString::fromStdString(key));
            if (!image.isNull())
            {
                image = image.convertToFormat(QImage::Format_RGBA8888);
                YalnTextureDesc desc;
                desc.width = static_cast<std::uint32_t>(image.width());
                desc.height = static_cast<std::uint32_t>(image.height());
                desc.pixels = image.constBits();
                desc.pixelByteSize = static_cast<std::size_t>(image.width()) *
                                     static_cast<std::uint32_t>(image.height()) * 4;
                handle = view.createTexture(desc);
            }
            if (!handle.valid())
            {
                YalnLog::info() << "[OBJ] 贴图加载失败: " << key;
            }
            textureCache.emplace(key, handle);
            return handle;
        };

        // 每个材质一个网格 / drawable（引擎单网格单材质；多材质 OBJ 拆成多个子网格）
        for (const auto& [materialId, faceCount] : faceCountByMaterial)
        {
            std::unordered_map<VertexIndexKey, std::uint32_t, VertexIndexKeyHash> vertexMap;
            vertexMap.reserve(faceCount * 3);

            std::vector<YalnVertexPCUv> vertices;
            vertices.reserve(faceCount * 3);
            std::vector<std::uint32_t> indices;
            indices.reserve(faceCount * 3);

            // 材质颜色与贴图：shader 的 albedo = 贴图 × 顶点色 × baseColor。
            // 无贴图时：Kd 写入顶点色（baseColor 保持白），维持原有观感；
            // 有贴图时：贴图已含颜色，顶点色改白、Kd 移到 baseColor，避免 Kd 被乘两次。
            glm::vec3 materialColor(0.68f, 0.68f, 0.68f);
            glm::vec4 materialBaseColor(1.0f);
            YalnTextureHandle materialTexture;
            if (materialId >= 0 &&
                static_cast<std::size_t>(materialId) < result.materials.size())
            {
                const auto& mtl = result.materials[static_cast<std::size_t>(materialId)];
                glm::vec3 kd(0.68f);
                const float sum = mtl.diffuse[0] + mtl.diffuse[1] + mtl.diffuse[2];
                if (sum > 1e-4f)
                {
                    kd = glm::vec3(mtl.diffuse[0], mtl.diffuse[1], mtl.diffuse[2]);
                }

                materialTexture = loadDiffuseTexture(mtl.diffuse_texname);
                if (materialTexture.valid())
                {
                    materialColor = glm::vec3(1.0f);
                    materialBaseColor = glm::vec4(kd, 1.0f);
                }
                else
                {
                    materialColor = kd;
                }
            }

            auto emitIndex = [&](const rapidobj::Index& index)
            {
                const VertexIndexKey key{ index.position_index,
                                          index.texcoord_index };
                auto it = vertexMap.find(key);
                if (it != vertexMap.end())
                {
                    indices.push_back(it->second);
                    return;
                }

                if (index.position_index < 0 ||
                    static_cast<std::size_t>(index.position_index) * 3 + 2 >= attributes.positions.size())
                {
                    return; // 跳过非法索引
                }

                YalnVertexPCUv vertex;
                vertex.pos = toEngineSpace(
                    readVec3(&attributes.positions[static_cast<std::size_t>(index.position_index) * 3]));
                vertex.color = materialColor;

                if (hasUv && index.texcoord_index >= 0 &&
                    static_cast<std::size_t>(index.texcoord_index) * 2 + 1 < attributes.texcoords.size())
                {
                    const float* uv = &attributes.texcoords[static_cast<std::size_t>(index.texcoord_index) * 2];
                    vertex.uv = glm::vec2(uv[0], 1.0f - uv[1]); // Vulkan UV 原点在左上
                }
                else
                {
                    vertex.uv = glm::vec2(0.0f);
                }

                const std::uint32_t newIndex = static_cast<std::uint32_t>(vertices.size());
                vertices.push_back(vertex);
                vertexMap.emplace(key, newIndex);
                indices.push_back(newIndex);
            };

            for (const auto& shape : result.shapes)
            {
                const auto& mesh = shape.mesh;
                std::size_t indexCursor = 0;
                for (std::size_t f = 0; f < mesh.num_face_vertices.size(); ++f)
                {
                    const int faceMaterial = mesh.material_ids.empty() ? -1 : mesh.material_ids[f];
                    const std::size_t n = static_cast<std::size_t>(mesh.num_face_vertices[f]);
                    if (faceMaterial == materialId)
                    {
                        for (std::size_t c = 0; c < n && indexCursor + c < mesh.indices.size(); ++c)
                        {
                            emitIndex(mesh.indices[indexCursor + c]);
                        }
                    }
                    indexCursor += n;
                }
            }

            if (vertices.empty() || indices.empty())
            {
                continue;
            }

            auto mesh = std::make_unique<ImportedObjMesh>();
            mesh->setVertices(vertices);
            mesh->setIndexData(std::move(indices));

            const YalnMeshHandle meshHandle = meshes.add(std::move(mesh));
            if (!meshHandle.valid())
            {
                continue;
            }

            YalnMaterialDesc materialDesc;
            materialDesc.name = "OBJ:" + asset.displayName + ":M" + std::to_string(materialId);
            materialDesc.baseColor = materialBaseColor;
            materialDesc.albedoTexture = materialTexture.valid()
                ? materialTexture : YALN_WHITE_TEXTURE;
            if (materialTexture.valid())
            {
                materialDesc.specularStrength = 0.3f;
                materialDesc.shininess = 16.0f;
            }
            const YalnMaterialHandle materialHandle = view.createMaterial(materialDesc);

            auto drawable = std::make_shared<YalnMeshDrawable>(meshes, meshHandle);
            drawable->setMaterial(materialHandle);

            auto leaf = std::make_shared<YalnLeafNode>(
                asset.displayName + ":M" + std::to_string(materialId));
            leaf->attachDrawable(std::move(drawable));
            root->addChild(std::move(leaf));

            ++asset.meshCount;
        }

        if (asset.meshCount == 0)
        {
            error = "OBJ 文件未生成有效网格";
            return asset;
        }

        asset.triangleCount = totalFaces;

        // 默认灯光：环境光 + 平行光，保证导入模型立即可见
        auto ambient = std::make_shared<YalnAmbientLight>();
        ambient->setColor(glm::vec3(0.55f, 0.60f, 0.68f));
        ambient->setIntensity(0.55f);
        asset.lights.push_back(std::move(ambient));

        auto sun = std::make_shared<YalnDirectionalLight>();
        sun->setDirection(glm::vec3(0.35f, 0.45f, -1.0f));
        sun->setColor(glm::vec3(1.0f, 0.96f, 0.90f));
        sun->setIntensity(1.1f);
        asset.lights.push_back(std::move(sun));

        // 建议相机：包围盒中心 + 斜上方视点，半径按对角线自适应。
        // 高度分量取 1.8×radius 保证俯视角足够（多数导入模型是 X/Y 平面上的薄片，
        // 高度过低会因背面剔除/掠射角而看不见面）。
        const glm::vec3 center = (boundsMin + boundsMax) * 0.5f;
        const float radius = std::max(0.5f, glm::length(boundsMax - boundsMin) * 0.5f);
        asset.cameraHint.position = center + glm::vec3(radius * 1.2f, -radius * 1.5f, radius * 1.8f);
        asset.cameraHint.target = center;
        asset.cameraHint.up = glm::vec3(0.0f, 0.0f, 1.0f);

        // 投影深度范围随模型尺度自适应：默认相机 near=0.1/far=100 只够
        // 村庄级（~10 单位）场景；米制城市模型跨度数百米，视点在 ~2.7×radius
        // 处，far 必须覆盖到最远角点（约 3.7×radius），否则整场景被远裁剪面
        // 切掉且被视锥剔除（Draw: 0/N）。
        asset.cameraHint.nearPlane = std::max(0.01f, radius * 0.01f);
        asset.cameraHint.farPlane = std::max(100.0f, radius * 8.0f);
        asset.cameraHint.valid = true;

        asset.root = std::move(root);
        return asset;
    }
    catch (const std::exception& ex)
    {
        error = std::string("OBJ 加载异常: ") + ex.what();
        return asset;
    }
    catch (...)
    {
        error = "OBJ 加载发生未知异常";
        return asset;
    }
}
