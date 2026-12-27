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

// 贴图采样器数组（binding 1）：槽位由推常量 params.x 索引（推常量对 GPU 动态均匀，合规）。
// N 必须与 core/include/yalntexture.h 的 YALN_MAX_TEXTURE_SLOTS 一致；
// 空槽由渲染器写入槽 0 的白色兜底纹理，保证所有槽位始终有效。
layout(binding = 1) uniform sampler2D u_albedo[60];

// 阴影深度贴图（binding 2）：硬件比较采样器（compareEnable + eLinear => 2x2 PCF）
layout(binding = 2) uniform sampler2DShadow u_shadowMap;

// 诊断视图 id（与 core/include/yalninterfaces.h 的 YalnDebugView 严格一致）
const int kDebugNone           = 0;
const int kDebugShadowVis      = 1;
const int kDebugShadowCoverage = 2;
const int kDebugShadowNoBias   = 3;
const int kDebugShadowHard     = 4;
const int kDebugWorldNormal    = 5;
const int kDebugDirectOnly     = 6;

// 片段是否落在光空间阴影贴图覆盖范围内（UV ∈ [0,1] 且深度 ∈ [0,1]）
bool shadowCovered(vec3 ndc) {
    vec2 uv = ndc.xy * 0.5 + 0.5;
    return uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0 &&
           ndc.z >= 0.0 && ndc.z <= 1.0;
}

// 阴影因子：返回 [0,1]，1 = 完全受光，0 = 完全在阴影中。
// ndc = shadowMatrix * worldPos 的透视除法结果：xy ∈ [-1,1]（光空间 NDC），z ∈ [0,1]。
// constBias=0 / spread=0 分别对应「无偏置」「硬阴影」诊断模式。
float shadowVisibility(vec3 ndc, float constBias, float spread) {
    // NDC xy -> 阴影贴图 UV [0,1]；光空间 Y 已按 Vulkan 向下翻转，与贴图 V 方向一致
    vec2 uv = ndc.xy * 0.5 + 0.5;
    // 超出光空间正交范围视为受光（避免阴影贴图边界外出现硬黑边）
    if (!shadowCovered(ndc)) {
        return 1.0;
    }
    float texel = ubo.shadowParams.w;   // 1 / mapSize
    // 常量深度偏置，抑制自阴影条纹；与光栅化 depthBias、normalBias 协同
    float refZ = ndc.z - constBias;
    if (spread <= 0.0) {
        return texture(u_shadowMap, vec3(uv, refZ));   // 单次采样：硬阴影
    }

    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 sampleUv = uv + vec2(float(x), float(y)) * texel * spread;
            sum += texture(u_shadowMap, vec3(sampleUv, refZ));
        }
    }
    return sum / 9.0;
}

// 诊断视图输出：返回 true 表示由诊断视图接管最终颜色。
// 新增诊断视图只需在此追加 case；采样参数的变化在 main() 中按 mode 决定。
bool debugViewOutput(int mode, vec3 normal, vec3 ambientTerm, vec3 litColor,
                     float visibility, bool covered, out vec3 color) {
    switch (mode) {
        case kDebugShadowVis:
            color = vec3(visibility);
            return true;
        case kDebugShadowCoverage:
            color = covered ? vec3(0.10, 0.85, 0.30) : vec3(0.95, 0.18, 0.18);
            return true;
        case kDebugWorldNormal:
            color = normal * 0.5 + 0.5;
            return true;
        case kDebugDirectOnly:
            color = clamp(litColor - ambientTerm, 0.0, 1.0);
            return true;
        default:
            // kDebugNone / kDebugShadowNoBias / kDebugShadowHard 走正常着色
            color = litColor;
            return false;
    }
}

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

    // dFdx/dFdy 叉积得到当前三角形的世界空间法线。
    // Vulkan 帧缓冲 y 向下，故用 cross(dFdy, dFdx) 使朝上面法线为 +Z。
    vec3 N = normalize(cross(dFdy(worldPos), dFdx(worldPos)));
    // 视线方向（片段 → 相机）
    vec3 V = normalize(ubo.camera_pos.xyz - worldPos);

    // 诊断视图参数：无偏置/硬阴影只改变采样方式，不增加 Pass 或描述符
    const int   debugView   = int(ubo.debugParams.x + 0.5);
    const bool  noBias      = (debugView == kDebugShadowNoBias);
    const float normalBias  = noBias ? 0.0 : ubo.shadowParams.y;
    const float constBias   = noBias ? 0.0 : 0.0015;
    const float spread      = (debugView == kDebugShadowHard) ? 0.0 : ubo.shadowParams.z;

    // 环境光底色
    vec3 ambientTerm = albedo * ubo.ambient.rgb;
    vec3 result = ambientTerm;

    // 外层 visibility 仅保存「投影平行光的阴影因子」供诊断视图输出，不参与非投影光源衰减
    float visibility = 1.0;
    bool  covered    = (ubo.shadowParams.x > 0.5);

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

        // 仅对投射阴影的平行光（ubo.counts.y 指定）施加阴影衰减；
        // 每轮用独立局部变量，避免阴影因子泄漏到后续点光/聚光
        float lightVisibility = 1.0;
        if (ubo.shadowParams.x > 0.5 && i == ubo.counts.y) {
            // 沿法线偏移采样点，抑制斜面上的 shadow acne
            vec3 samplePos = worldPos + N * normalBias;
            vec4 sc = ubo.shadowMatrix * vec4(samplePos, 1.0);
            vec3 ndc = sc.xyz / sc.w;
            covered    = shadowCovered(ndc);
            visibility = shadowVisibility(ndc, constBias, spread);
            lightVisibility = visibility;
        }

        // Blinn-Phong：漫反射 + 半程向量高光（强度/指数来自材质参数）
        float diff = max(dot(N, Ldir), 0.0);
        vec3  H    = normalize(Ldir + V);
        float spec = pow(max(dot(N, H), 0.0), max(pc.params.z, 1.0));

        // 高光用固定中性色 × 材质高光强度，避免把贴图色过度提亮
        // 环境光不受阴影影响，仅衰减该光源的直射贡献
        result += L.color.rgb * intensity * atten * spotF * lightVisibility *
                  (albedo * diff + vec3(0.30, 0.29, 0.27) * spec * pc.params.y);
    }

    vec3 debugColor;
    outColor = vec4(debugViewOutput(debugView, N, ambientTerm, result,
                                    visibility, covered, debugColor)
                        ? debugColor : result, 1.0);
}
