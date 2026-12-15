#include "../include/yalnvillagetextures.h"

#include <algorithm>
#include <cmath>
#include <functional>

// ============================================================================
//  程序化纹理生成：全部为灰度细节图（亮度 [0.55,1.0]，无色相）。
//  算法：整数 hash + 双线性插值 value noise + 规则图案（砖缝/板条/瓦行）。
// ============================================================================
namespace
{
std::uint32_t hash2(std::uint32_t x, std::uint32_t y, std::uint32_t seed)
{
    std::uint32_t h = x * 374761393u + y * 668265263u + seed * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

float rand01(std::uint32_t x, std::uint32_t y, std::uint32_t seed)
{
    return static_cast<float>(hash2(x, y, seed)) / 4294967296.0f;
}

// 双线性插值 value noise（scale = 格子像素尺寸）
float valueNoise(float px, float py, float scale, std::uint32_t seed)
{
    const float gx = px / scale, gy = py / scale;
    const int x0 = static_cast<int>(std::floor(gx));
    const int y0 = static_cast<int>(std::floor(gy));
    const float fx = gx - x0, fy = gy - y0;
    const float s = rand01(static_cast<std::uint32_t>(x0),     static_cast<std::uint32_t>(y0),     seed);
    const float t = rand01(static_cast<std::uint32_t>(x0 + 1), static_cast<std::uint32_t>(y0),     seed);
    const float u = rand01(static_cast<std::uint32_t>(x0),     static_cast<std::uint32_t>(y0 + 1), seed);
    const float v = rand01(static_cast<std::uint32_t>(x0 + 1), static_cast<std::uint32_t>(y0 + 1), seed);
    const float a = s + (t - s) * fx;
    const float b = u + (v - u) * fx;
    return a + (b - a) * fy;
}

// 灰度图骨架：shade(x,y) 返回 [0,1] 亮度
YalnProcTexture makeGray(int size, std::uint32_t seed,
                         const std::function<float(int, int)>& shade)
{
    YalnProcTexture tex;
    tex.width  = size;
    tex.height = size;
    tex.rgba.resize(static_cast<std::size_t>(size) * size * 4);
    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            const float l = std::clamp(shade(x, y), 0.0f, 1.0f);
            const std::uint8_t g = static_cast<std::uint8_t>(l * 255.0f + 0.5f);
            const std::size_t i = (static_cast<std::size_t>(y) * size + x) * 4;
            tex.rgba[i + 0] = g;
            tex.rgba[i + 1] = g;
            tex.rgba[i + 2] = g;
            tex.rgba[i + 3] = 255;
        }
    }
    return tex;
}

// 基础颗粒：双尺度噪声，输出 [lo, hi] 亮度
float grain(float x, float y, float lo, float hi, std::uint32_t seed)
{
    const float n = 0.65f * valueNoise(x, y, 16.0f, seed)
                  + 0.35f * valueNoise(x, y, 64.0f, seed + 91);
    return lo + (hi - lo) * n;
}
}  // namespace

namespace yalnproc
{
// 墙面：细腻噪点 + 淡砖缝（水平缝 32px + 竖向错缝）
YalnProcTexture makePlaster()
{
    return makeGray(256, 11, [](int x, int y) {
        float l = grain(float(x), float(y), 0.80f, 0.98f, 11);
        if (y % 32 < 2) { l *= 0.72f; }
        if ((x + (y / 32) % 2 * 32) % 64 < 2) { l *= 0.78f; }
        return l;
    });
}

// 屋顶：陶瓦行叠（行间暗缝 + 行内圆弧瓦垄）
YalnProcTexture makeRoofTiles()
{
    return makeGray(256, 22, [](int x, int y) {
        float l = grain(float(x), float(y), 0.78f, 0.97f, 22);
        if (y % 24 < 3) { l *= 0.62f; }
        const float cx = float(x % 32) - 16.0f;
        l *= 0.86f + 0.14f * (1.0f - std::fabs(cx) / 16.0f);
        return l;
    });
}

// 草地：深浅斑驳 + 细草叶
YalnProcTexture makeGrass()
{
    return makeGray(256, 33, [](int x, int y) {
        float l = grain(float(x), float(y), 0.70f, 0.96f, 33);
        l *= 0.90f + 0.10f * valueNoise(float(x), float(y) * 3.0f, 6.0f, 34);
        return l;
    });
}

// 土路：车辙暗带 + 噪点
YalnProcTexture makeDirt()
{
    return makeGray(256, 44, [](int x, int y) {
        float l = grain(float(x), float(y), 0.72f, 0.95f, 44);
        l *= 0.84f + 0.16f * valueNoise(float(x) * 3.0f, float(y), 48.0f, 45);
        return l;
    });
}

// 木板：板条缝 + 木纹
YalnProcTexture makeWood()
{
    return makeGray(256, 55, [](int x, int y) {
        float l = grain(float(x), float(y), 0.76f, 0.96f, 55);
        if (y % 42 < 3) { l *= 0.60f; }
        l *= 0.88f + 0.12f * valueNoise(float(x) * 4.0f, float(y) * 0.5f, 20.0f, 56);
        return l;
    });
}

// 树皮：纵向深条纹
YalnProcTexture makeBark()
{
    return makeGray(256, 66, [](int x, int y) {
        float l = grain(float(x), float(y), 0.62f, 0.94f, 66);
        l *= 0.80f + 0.20f * valueNoise(float(x) * 6.0f, float(y) * 0.4f, 24.0f, 67);
        return l;
    });
}

// 山石/岩石：双尺度粗噪点 + 暗斑
YalnProcTexture makeStone()
{
    return makeGray(256, 77, [](int x, int y) {
        float l = grain(float(x), float(y), 0.64f, 0.95f, 77);
        l *= 0.88f + 0.12f * valueNoise(float(x), float(y), 96.0f, 78);
        return l;
    });
}

// 水面：横向波纹带（两组相位）
YalnProcTexture makeWater()
{
    return makeGray(256, 88, [](int x, int y) {
        float l = grain(float(x), float(y), 0.78f, 0.96f, 88);
        const float w = std::sin(float(y) * 0.55f + valueNoise(float(x), float(y), 48.0f, 89) * 6.0f);
        l *= 0.90f + 0.10f * (0.5f + 0.5f * w);
        return l;
    });
}

// 窗户：玻璃面（平滑微噪）+ 外框
YalnProcTexture makeGlass()
{
    return makeGray(256, 99, [](int x, int y) {
        const bool frame = x < 10 || x >= 246 || y < 10 || y >= 246;
        if (frame) { return 0.55f; }
        float l = grain(float(x), float(y), 0.86f, 0.98f, 99);
        const float gl = std::sin((float(x) + float(y)) * 0.18f);
        l *= 0.94f + 0.06f * (0.5f + 0.5f * gl);
        return l;
    });
}

// 树冠：叶簇斑点（团块噪声）
YalnProcTexture makeLeaf()
{
    return makeGray(256, 111, [](int x, int y) {
        float l = grain(float(x), float(y), 0.66f, 0.96f, 111);
        const float clump = valueNoise(float(x) * 0.7f, float(y) * 0.7f, 40.0f, 112);
        l *= 0.82f + 0.18f * clump;
        return l;
    });
}
}  // namespace yalnproc
