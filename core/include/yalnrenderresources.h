#ifndef YALN_RENDER_RESOURCES_H
#define YALN_RENDER_RESOURCES_H

// ============================================================================
//  YalnRenderResources —— 应用级渲染资源注册表
//
//  把原来散落在 YalnRenderer / YalnView 里的三个注册表收拢为一个聚合体：
//    - PSO 库（YalnPipelineLibrary）
//    - 材质库（YalnMaterialLibrary）
//    - 纹理库（YalnTextureLibrary）
//
//  生命周期：与交换链无关，跨 recreate 存活；随 Renderer / View 析构或 clear()。
//  与之相对，命令缓冲 / 同步对象 / UBO / 描述符集属于「交换链级」帧资源，
//  仍由 YalnRenderer 内部的帧资源部分管理（见 YalnRenderer::recreate）。
//
//  为什么独立成类：
//    1. 资源创建 API（createPso/createMaterial/createTexture）不再占用门面；
//    2. 帧资源重建时不会误伤资源库，重建逻辑可以放心清空帧资源；
//    3. 未来可整体替换为异步加载 / 资产数据库实现，调用方只依赖本类。
// ============================================================================

#include <vulkan/vulkan_raii.hpp>

#include <string>

#include "global_type.h"
#include "yalnmateriallibrary.h"
#include "yalnmeshlibrary.h"
#include "yalnpipelinelibrary.h"
#include "yalntexture.h"

class IYalnDevice;
class IYalnPipeline;
class IYalnShaderProgram;
struct YalnPipelineConfig;
struct YalnMaterialDesc;

class YALN_CORE_EXPORT YalnRenderResources
{
public:
    YalnRenderResources() = default;
    ~YalnRenderResources() = default;

    YalnRenderResources(const YalnRenderResources&)            = delete;
    YalnRenderResources& operator=(const YalnRenderResources&) = delete;

    // ---- 注册表访问 ----
    YalnPipelineLibrary&       psos()       { return m_psos; }
    const YalnPipelineLibrary& psos() const { return m_psos; }

    YalnMaterialLibrary&       materials()       { return m_materials; }
    const YalnMaterialLibrary& materials() const { return m_materials; }

    YalnTextureLibrary&       textures()       { return m_textures; }
    const YalnTextureLibrary& textures() const { return m_textures; }

    YalnMeshLibrary&       meshes()       { return m_meshes; }
    const YalnMeshLibrary& meshes() const { return m_meshes; }

    // ---- 创建 API ----
    // 用给定着色器程序创建一条 PSO 并登记（失败返回 YALN_INVALID_PIPELINE）。
    YalnPipelineHandle createPso(const IYalnDevice&        device,
                                 const vk::raii::RenderPass& renderPass,
                                 const YalnPipelineConfig& config,
                                 const IYalnShaderProgram& shaderProgram,
                                 std::string               name = {});

    // 登记外部 PSO（不接管所有权，调用方保证其生命周期覆盖本库）。
    YalnPipelineHandle registerExternalPso(const IYalnPipeline& pipeline,
                                           std::string          name = {});

    YalnMaterialHandle createMaterial(const YalnMaterialDesc& desc);

    // 确保句柄 0 为默认材质（已存在则直接返回 0）。
    YalnMaterialHandle ensureDefaultMaterial(YalnPipelineHandle defaultPso = YALN_DEFAULT_PIPELINE);

    // 创建 GPU 纹理并分配槽位；失败返回无效句柄。
    // 槽位消费方（描述符重写）由渲染器在成功返回后自行完成。
    YalnTextureHandle createTexture(const IYalnDevice&          device,
                                    const vk::raii::CommandPool& commandPool,
                                    const YalnTextureDesc&      desc);

    void clear();
    bool empty() const;

private:
    YalnPipelineLibrary m_psos;
    YalnMaterialLibrary m_materials;
    YalnTextureLibrary  m_textures;
    YalnMeshLibrary     m_meshes;
};

#endif // YALN_RENDER_RESOURCES_H
