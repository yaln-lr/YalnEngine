#include "../include/yalnrenderresources.h"

#include <memory>

#include "../include/yalngraphicspipeline.h"
#include "../include/yalninterfaces.h"
#include "../include/yalnlog.h"

YalnPipelineHandle YalnRenderResources::createPso(const IYalnDevice&          device,
                                                  const vk::raii::RenderPass& renderPass,
                                                  const YalnPipelineConfig&   config,
                                                  const IYalnShaderProgram&   shaderProgram,
                                                  std::string                 name)
{
    if (!shaderProgram.isValid())
    {
        YalnLog::error() << "[YalnRenderResources] createPso: 着色器程序尚未加载" << std::endl;
        return YALN_INVALID_PIPELINE;
    }

    auto pipeline = std::make_unique<YalnGraphicsPipeline>();
    if (!pipeline->create(device, renderPass, config, shaderProgram))
    {
        YalnLog::error() << "[YalnRenderResources] createPso: 管线创建失败" << std::endl;
        return YALN_INVALID_PIPELINE;
    }
    return m_psos.addPipeline(std::move(pipeline), std::move(name));
}

YalnPipelineHandle YalnRenderResources::registerExternalPso(const IYalnPipeline& pipeline,
                                                            std::string          name)
{
    return m_psos.addExternal(pipeline, std::move(name));
}

YalnMaterialHandle YalnRenderResources::createMaterial(const YalnMaterialDesc& desc)
{
    return m_materials.createMaterial(desc);
}

YalnMaterialHandle YalnRenderResources::ensureDefaultMaterial(YalnPipelineHandle defaultPso)
{
    return m_materials.ensureDefault(defaultPso);
}

YalnTextureHandle YalnRenderResources::createTexture(const IYalnDevice&          device,
                                                     const vk::raii::CommandPool& commandPool,
                                                     const YalnTextureDesc&      desc)
{
    return m_textures.createTexture(device, commandPool, desc);
}

void YalnRenderResources::clear()
{
    // 顺序：先材质（引用 PSO 句柄）后 PSO，语义上更符合依赖方向；
    // 句柄失效后调用方不得复用。
    m_materials.clear();
    m_psos.clear();
    m_textures.clear();
    m_meshes.clear();
}

bool YalnRenderResources::empty() const
{
    return m_psos.size() == 0 && m_materials.size() == 0 && m_textures.empty();
}
