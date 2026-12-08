#version 450

// 从顶点着色器接收颜色、世界坐标与 UV
layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec3 worldPos;
layout(location = 2) in vec2 fragUV;

// 输出颜色到帧缓冲区
layout(location = 0) out vec4 outColor;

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
    ivec4 counts;         // x = 动态光源数量
    Light lights[8];
} ubo;

// Push Constants - 与 core/include/yalnrendertypes.h 的 YalnMaterialPushConstants 一致
layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 base_color;
    // x=贴图槽位 y=高光强度 z=高光指数 w=UV 缩放
    vec4 params;
} pc;

// 贴图采样器数组（binding 1）：槽位由推常量 params.x 索引（推常量对 GPU 动态均匀，合规）。
// N 必须与 core/include/yalntexture.h 的 YALN_MAX_TEXTURE_SLOTS 一致；
// 空槽由渲染器写入槽 0 的白色兜底纹理，保证所有槽位始终有效。
layout(binding = 1) uniform sampler2D u_albedo[16];

// ============================================================================
//  Blinn-Phong 光照 + 纹理材质
//  法线：屏幕空间导数求面法线（平面着色）——网格无需携带法线属性，
//        三角形内部法线恒定，天然契合低多边形美术风格
// ============================================================================
void main() {
    // 材质贴图：UV 缩放（贴图平铺密度）→ 采样 → 与顶点色/材质乘色三者相乘
    vec2  uv     = fragUV * pc.params.w;
    vec3  texel  = texture(u_albedo[int(pc.params.x + 0.5)], uv).rgb;
    vec3  albedo = texel * fragColor * pc.base_color.rgb;

    // dFdx/dFdy 叉积得到当前三角形的世界空间法线
    vec3 N = normalize(cross(dFdx(worldPos), dFdy(worldPos)));
    // 视线方向（片段 → 相机）
    vec3 V = normalize(ubo.camera_pos.xyz - worldPos);

    // 环境光底色
    vec3 result = albedo * ubo.ambient.rgb;

    for (int i = 0; i < ubo.counts.x && i < 8; ++i) {
        Light L = ubo.lights[i];
        int   type      = int(L.params.w + 0.5);
        float intensity = L.position.w;
        vec3  Ldir;
        float atten = 1.0;
        float spotF = 1.0;

        if (type == 1) {
            // 平行光：direction.xyz = 光线传播方向，无衰减
            Ldir = normalize(-L.direction.xyz);
        } else {
            // 点光 / 聚光：position.xyz = 光源世界坐标
            vec3 toLight = L.position.xyz - worldPos;
            float d = length(toLight);
            if (d < 1e-4 || d > L.params.x) {
                continue;   // 超出作用半径
            }
            Ldir = toLight / d;
            // 平滑距离衰减：(1 - d/range)^2
            float f = clamp(1.0 - d / L.params.x, 0.0, 1.0);
            atten = f * f;

            if (type == 3) {
                // 聚光：direction.xyz = 光轴方向；与"光源→片段"方向的夹角余弦
                float cosA = dot(normalize(L.direction.xyz), -Ldir);
                // 内锥全亮 → 外锥线性过渡 → 外锥外熄灭（平方软化边缘）
                float t = clamp((cosA - L.params.z) / max(L.params.y - L.params.z, 1e-4), 0.0, 1.0);
                spotF = t * t;
                if (spotF <= 0.0) {
                    continue;
                }
            }
        }

        // Blinn-Phong：漫反射 + 半程向量高光（强度/指数来自材质参数）
        float diff = max(dot(N, Ldir), 0.0);
        vec3  H    = normalize(Ldir + V);
        float spec = pow(max(dot(N, H), 0.0), max(pc.params.z, 1.0));

        // 高光用固定中性色 × 材质高光强度，避免把贴图色过度提亮
        result += L.color.rgb * intensity * atten * spotF *
                  (albedo * diff + vec3(0.30, 0.29, 0.27) * spec * pc.params.y);
    }

    outColor = vec4(result, 1.0);
}
