#version 450 core

layout(location = 0) in vec3 aAxis;    // 单位轴向量（世界坐标，如 (1,0,0)）；太阳图元未使用
layout(location = 1) in vec3 aColor;   // 基础颜色
layout(location = 2) in vec2 aParam;   // 轴条：(沿轴 0/1, 横向 -1/+1)；太阳图标：局部单位坐标 [-1,1]
layout(location = 3) in float aKind;   // 0 = 坐标轴矩形条，1 = 太阳图标

layout(push_constant) uniform Push {
    mat3 uViewRot;   // 相机视图矩阵旋转部分（世界 -> 相机）；std140 占 3*vec4 = 48B
    vec4 uCorner;    // xy = 角落中心 NDC；zw = 轴长 NDC（x/y 分别按像素等比换算）
    vec4 uWidth;     // xy = 半宽 NDC（x/y 分别按像素等比换算），保证条宽为等宽像素
    vec4 uSun;       // xy = 太阳图标中心 NDC；zw = 图标半径 NDC（x/y 分别按像素等比换算）
    vec4 uSunTint;   // rgb = 太阳色调×亮度（白天暖黄、夜间暗蓝）
} pc;

layout(location = 0) out vec3 vColor;

void main()
{
    vec2 ndc;
    if (aKind > 0.5)
    {
        // 太阳图标：局部单位圆坐标按像素等比缩放，落到环绕中心的目标位置
        ndc = pc.uSun.xy + aParam * pc.uSun.zw;
        vColor = aColor * pc.uSunTint.rgb;
    }
    else
    {
        // 世界轴 -> 相机空间，只取 xy 投影
        // （Vulkan NDC y 向下：相机空间 y 向上，故取 -y 方向）
        vec3 cam = pc.uViewRot * aAxis;
        vec2 cam2 = vec2(cam.x, -cam.y);          // 像素等比的屏幕平面方向
        vec2 dirNdc = cam2 * pc.uCorner.zw;       // 轴端到中心的 NDC 位移

        // 垂直于轴方向的单位向量（像素空间），用于生成等宽矩形条
        float len = length(cam2);
        vec2 perpPx = len > 1e-5 ? vec2(-cam2.y, cam2.x) / len : vec2(0.0, 1.0);

        ndc = pc.uCorner.xy
            + dirNdc * aParam.x
            + perpPx * pc.uWidth.xy * aParam.y;
        vColor = aColor;
    }
    gl_Position = vec4(ndc, 0.0, 1.0);
}
