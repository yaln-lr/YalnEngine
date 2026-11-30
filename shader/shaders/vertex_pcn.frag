#version 450

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec3 worldPos;
layout(location = 2) in vec3 worldNormal;

layout(location = 0) out vec4 outColor;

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
    vec3 albedo = fragColor * pc.base_color.rgb;
    vec3 N = normalize(worldNormal);
    vec3 V = normalize(ubo.camera_pos.xyz - worldPos);

    vec3 result = albedo * ubo.ambient.rgb;
    for (int i = 0; i < ubo.counts.x && i < 8; ++i) {
        Light L = ubo.lights[i];
        int type = int(L.params.w + 0.5);
        float intensity = L.position.w;
        vec3 Ldir;
        float atten = 1.0;
        float spotF = 1.0;

        if (type == 1) {
            Ldir = normalize(-L.direction.xyz);
        } else {
            vec3 toLight = L.position.xyz - worldPos;
            float d = length(toLight);
            if (d < 1e-4 || d > L.params.x) continue;
            Ldir = toLight / d;
            float f = clamp(1.0 - d / L.params.x, 0.0, 1.0);
            atten = f * f;
            if (type == 3) {
                float cosA = dot(normalize(L.direction.xyz), -Ldir);
                float t = clamp((cosA - L.params.z) / max(L.params.y - L.params.z, 1e-4), 0.0, 1.0);
                spotF = t * t;
                if (spotF <= 0.0) continue;
            }
        }

        float diff = max(dot(N, Ldir), 0.0);
        vec3 H = normalize(Ldir + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0);
        result += L.color.rgb * intensity * atten * spotF *
                  (albedo * diff + vec3(0.30, 0.29, 0.27) * spec);
    }
    outColor = vec4(result, 1.0);
}
