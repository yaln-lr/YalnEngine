#version 450

// 顶点位置
layout(location = 0) in vec3 inPosition;
// 顶点颜色
layout(location = 1) in vec3 inColor;
// 顶点 UV（纹理材质，与 YalnVertexPCUv 的 TexCoord 语义对应）
layout(location = 2) in vec2 inUV;

// 输出颜色到片段着色器
layout(location = 0) out vec3 fragColor;
// 输出世界坐标（片段着色器计算法线/光照方向用）
layout(location = 1) out vec3 worldPos;
// 输出 UV（贴图采样用，材质 params.w 缩放在片段侧做）
layout(location = 2) out vec2 fragUV;

// 光源的 GPU 表示（必须与 core/include/yalnlight.h 的 YalnGPULight 一致）
struct Light {
    vec4 position;   // xyz=世界坐标（点光/聚光） w=强度
    vec4 direction;  // xyz=光线传播方向（平行光/聚光）
    vec4 color;      // rgb=光色
    vec4 params;     // x=range, y=内锥余弦, z=外锥余弦, w=类型(1/2/3)
};

// UBO - 与 YalnFrameUniform（std140）一一对应
layout(binding = 0) uniform UniformBufferObject {
    mat4 proj_view_mat;
    vec4 camera_pos;      // xyz = 相机世界坐标
    vec4 ambient;         // rgb = 环境光色 × 强度
    ivec4 counts;         // x = 动态光源数量，y = 阴影光源索引(-1 表示无)
    Light lights[8];
    mat4 shadowMatrix;    // 光空间 VP（世界 -> 阴影贴图 NDC [0,1]）
    vec4 shadowParams;    // x=enabled, y=normalBias, z=pcfSpread, w=1/mapSize
    vec4 debugParams;     // x=YalnDebugView, yzw=诊断扩展参数（保留）
} ubo;

// Push Constants - 与 core/include/yalnrendertypes.h 的 YalnMaterialPushConstants 一致
layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color;
    // x=贴图槽位 y=高光强度 z=高光指数 w=UV 缩放
    vec4 params;
} pc;

void main() {
    vec4 world = pc.model * vec4(inPosition, 1.0);
    gl_Position = ubo.proj_view_mat * world;
    fragColor = inColor;
    worldPos = world.xyz;
    fragUV = inUV;
}
