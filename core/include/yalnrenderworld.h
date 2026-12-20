#ifndef YALN_RENDER_WORLD_H
#define YALN_RENDER_WORLD_H

// ============================================================================
//  YalnRenderWorld —— 场景的 GPU 驻留视图（"渲染世界"）
//
//  与 YalnScene 的分工：
//    YalnScene      纯 CPU：节点树、世界矩阵、可绘制实例（不依赖 Vulkan）
//    YalnRenderWorld GPU 驻留：网格去重 → 顶点/索引缓冲，并生成每帧绘制项
//
//  为什么拆：
//    1. 场景接口不再需要 vk::raii::CommandPool / YalnGpuMesh 等 Vulkan 类型，
//       场景树可脱离渲染器单测；
//    2. GPU 资源寿命（随设备/交换链）与场景图寿命（随应用逻辑）解耦，
//       clearScene() 不必再"顺手"释放显存；
//    3. 后续做增量上传（脏网格集合）只需改本类，场景层零改动。
//
//  线程/时序约束：sync() 会创建并上传缓冲，调用方需先 waitIdle；
//  buildFrame() 只读写 CPU 结构，可在每帧任意时刻调用。
// ============================================================================

#include <glm/glm.hpp>
#include <vulkan/vulkan_raii.hpp>

#include <unordered_map>
#include <vector>

#include "global_type.h"
#include "yalnfrustum.h"
#include "yalninterfaces.h"

class IYalnScene;
class IYalnDevice;
class YalnCamera;
class YalnMesh;

class YALN_CORE_EXPORT YalnRenderWorld
{
public:
    YalnRenderWorld() = default;
    ~YalnRenderWorld() = default;

    YalnRenderWorld(const YalnRenderWorld&)            = delete;
    YalnRenderWorld& operator=(const YalnRenderWorld&) = delete;

    // 全量重建：遍历场景实例收集唯一网格并上传 GPU 缓冲。
    // 调用方需保证设备空闲（YalnView::rebuildScene 已处理）。
    bool sync(const IYalnScene&           scene,
              const IYalnDevice&          device,
              const vk::raii::CommandPool& commandPool);

    // 每帧：由场景实例生成绘制项（绑定 GPU 缓冲 + 材质/Pass 快照）。
    // 场景需先 update() 以刷新世界矩阵。
    // camera 非空且开启剔除时，按相机视锥剔除包围盒在视锥外的实例；
    // 没有有效包围盒的实例一律保留（保守）。
    void buildFrame(const IYalnScene& scene, YalnCamera* camera = nullptr);

    const std::vector<YalnDrawItem>& drawItems() const { return m_drawItems; }

    // ---- 视锥剔除 ----
    void setFrustumCullingEnabled(bool enabled) { m_frustumCulling = enabled; }
    bool isFrustumCullingEnabled() const { return m_frustumCulling; }

    // 上一帧统计：提交绘制项数 / 被剔除数 / 场景实例总数
    std::size_t lastVisibleCount() const { return m_drawItems.size(); }
    std::size_t lastCulledCount() const { return m_lastCulled; }
    std::size_t lastInstanceCount() const { return m_lastInstances; }

    const std::vector<YalnGpuMesh>& gpuMeshes() const { return m_gpuMeshes; }
    const YalnGpuMesh* gpuMeshFor(const YalnMesh* mesh) const;

    // GPU 驻留是否就绪（至少一份缓冲且场景非空）
    bool isReady() const { return !m_gpuMeshes.empty(); }

    void clear();

private:
    std::vector<YalnGpuMesh> m_gpuMeshes;
    std::unordered_map<const YalnMesh*, std::size_t> m_meshToGpu;

    std::vector<YalnDrawItem> m_drawItems;   // buildFrame() 后有效

    bool        m_frustumCulling = true;      // 默认开启，可运行时关闭做对照
    std::size_t m_lastCulled = 0;
    std::size_t m_lastInstances = 0;
};

#endif // YALN_RENDER_WORLD_H
