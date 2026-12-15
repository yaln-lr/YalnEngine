#ifndef YALN_CONFIG_VALIDATOR_H
#define YALN_CONFIG_VALIDATOR_H

// ============================================================================
//  YalnConfigValidator —— 跨子系统配置组合校验
//
//  只覆盖"错误组合会导致运行期崩溃 / 校验层报错"的常见项，
//  并一次性报告全部问题（而非首个即停），方便调用方一次改完。
//
//  从 YalnView 抽出的原因：
//    - 校验规则属于"配置之间的关系"，不属于门面的生命周期职责；
//    - 门面因此减少约 150 行，新增子系统时校验逻辑可就近扩展；
//    - 校验函数只依赖设备/交换链/三份配置，可独立单测（无需窗口）。
//
//  规则清单：
//    1. 着色器文件可读、非空、大小是 4 字节倍数（SPIR-V 要求）
//    2. 推常量范围合法且不超过设备上限
//    3. 描述符绑定不重复，渲染器的 UBO 绑定位必须存在
//    4. 采样数被设备支持，且管线与渲染通道一致
//    5. 深度格式可用；管线启用深度时渲染通道必须启用深度附件
//    6. 顶点布局语义合法
//    7. 同时飞行帧数 ∈ [1, 交换链图像数]
//    8. 非 Fill 拓扑 / 宽线需要对应设备特性
//    9. 清除色必须是有限值
// ============================================================================

#include <string>
#include <vector>

#include "global_type.h"
#include "yalninterfaces.h"

class IYalnDevice;
class IYalnSwapChain;

class YALN_CORE_EXPORT YalnConfigValidator
{
public:
    // 返回 issues.empty()；issues 收集全部问题（已按自然顺序排列）。
    static bool validate(const IYalnDevice&          device,
                         const IYalnSwapChain&       swapChain,
                         const YalnRenderPassConfig& renderPassConfig,
                         const YalnPipelineConfig&   pipelineConfig,
                         const YalnRendererConfig&   rendererConfig,
                         std::vector<std::string>&   issues);
};

#endif // YALN_CONFIG_VALIDATOR_H
