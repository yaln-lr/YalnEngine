#version 450

// PCN 顶点格式演示：location 0=pos, 1=color, 2=normal
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec3 inNormal;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec3 worldPos;
layout(location = 2) out vec3 worldNormal;

struct Light {
    vec4 position;
    vec4 direction;
    vec4 color;
    vec4 params;
};

layout(binding = 0) uniform UniformBufferObject {
    mat4 proj_view_mat;
    vec4 camera_pos;
    vec4 ambient;
    ivec4 counts;
    Light lights[8];
} ubo;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color;
} pc;

void main() {
    vec4 world = pc.model * vec4(inPosition, 1.0);
    gl_Position = ubo.proj_view_mat * world;
    fragColor = inColor;
    worldPos = world.xyz;
    worldNormal = normalize(mat3(pc.model) * inNormal);
}
