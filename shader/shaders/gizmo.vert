#version 450 core

layout(location = 0) in vec3 aAxis;    // 单位轴向量（世界坐标，如 (1,0,0)）
layout(location = 1) in vec3 aColor;   // 轴颜色
layout(location = 2) in vec2 aParam;   // x = 沿轴位置(0/1)，y = 横向偏移(-1/+1)

layout(push_constant) uniform Push {
    mat3 uViewRot;   // 相机视图矩阵旋转部分（世界 -> 相机）；std140 占 3*vec4 = 48B
    vec4 uCorner;    // xy = 角落中心 NDC；zw = 轴长 NDC（x/y 分别按像素等比换算）
    vec4 uWidth;     // xy = 半宽 NDC（x/y 分别按像素等比换算），保证条宽为等宽像素
} pc;

layout(location = 0) out vec3 vColor;

void main()
{
    // 世界轴 -> 相机空间，只取 xy 投影
    // （Vulkan NDC y 向下：相机空间 y 向上，故取 -y 方向）
    vec3 cam = pc.uViewRot * aAxis;
    vec2 cam2 = vec2(cam.x, -cam.y);          // 像素等比的屏幕平面方向
    vec2 dirNdc = cam2 * pc.uCorner.zw;       // 轴端到中心的 NDC 位移

    // 垂直于轴方向的单位向量（像素空间），用于生成等宽矩形条
    float len = length(cam2);
    vec2 perpPx = len > 1e-5 ? vec2(-cam2.y, cam2.x) / len : vec2(0.0, 1.0);

    vec2 ndc = pc.uCorner.xy
             + dirNdc * aParam.x
             + perpPx * pc.uWidth.xy * aParam.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vColor = aColor;
}
