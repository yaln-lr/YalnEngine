#version 450

// 阴影 Pass 只需顶点位置（与主前向管线共享 PCUv 顶点缓冲，声明子集即可）
layout(location = 0) in vec3 inPosition;

// 光源的 GPU 表示（与 core/include/yalnlight.h 的 YalnGPULight 一致）
struct Light {
    vec4 position;
    vec4 direction;
    vec4 color;
    vec4 params;
};

// UBO - 与 YalnFrameUniform（std140）一一对应；本阶段只用 shadowMatrix，
// 但必须完整声明以匹配 std140 偏移量。
layout(binding = 0) uniform UniformBufferObject {
    mat4 proj_view_mat;
    vec4 camera_pos;
    vec4 ambient;
    ivec4 counts;
    Light lights[8];
    mat4 shadowMatrix;   // 光空间 VP（世界 -> 阴影贴图 NDC [0,1]）
    vec4 shadowParams;
    vec4 debugParams;    // x=YalnDebugView, yzw=诊断扩展参数（保留）
} ubo;

// Push Constants - 与 YalnMaterialPushConstants 一致
layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color;
    vec4 params;
} pc;

void main() {
    gl_Position = ubo.shadowMatrix * pc.model * vec4(inPosition, 1.0);
}
