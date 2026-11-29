#ifndef PROCEDURAL_TEXTURE_H
#define PROCEDURAL_TEXTURE_H

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <cmath>
#include <vector>

// =============================================================================
//  程序化纹理：作业禁止任何外部图片，墙纸/地毯/天花板/灯管亮斑
//  全部在运行时用"周期函数 + 值噪声 + 哈希随机 + 网格"算出来
//  尺寸 256x256，带 mipmap（核显友好，远处不会闪）
// =============================================================================
namespace proc
{
constexpr int TEX_SIZE = 256;

inline unsigned int hashInt(int x, int y, unsigned int seed)
{
    unsigned int h = (unsigned int)x * 374761393u
                   + (unsigned int)y * 668265263u
                   + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float hashFloat(int x, int y, unsigned int seed)
{
    return float(hashInt(x, y, seed) & 0x00FFFFFFu) / float(0x01000000u);
}

inline float smoothstep01(float t) { return t * t * (3.0f - 2.0f * t); }

// 二维值噪声：格点随机值 + 双线性平滑插值
inline float valueNoise(float x, float y, unsigned int seed)
{
    int xi = (int)std::floor(x), yi = (int)std::floor(y);
    float tx = smoothstep01(x - (float)xi);
    float ty = smoothstep01(y - (float)yi);

    float v00 = hashFloat(xi,     yi,     seed);
    float v10 = hashFloat(xi + 1, yi,     seed);
    float v01 = hashFloat(xi,     yi + 1, seed);
    float v11 = hashFloat(xi + 1, yi + 1, seed);

    return glm::mix(glm::mix(v00, v10, tx), glm::mix(v01, v11, tx), ty);
}

// 分形噪声：多倍频叠加，得到自然的斑块感
inline float fbm(float x, float y, unsigned int seed, int octaves)
{
    float sum = 0.0f, amp = 0.5f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i)
    {
        sum += amp * valueNoise(x * freq, y * freq, seed + 131u * (unsigned int)i);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.0f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

inline unsigned char toByte(float v)
{
    v = glm::clamp(v, 0.0f, 1.0f);
    return (unsigned char)(v * 255.0f + 0.5f);
}

inline GLuint uploadTexture(int w, int h, const std::vector<unsigned char>& pixels)
{
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}

// ---------------------------------------------------------------- 墙纸
// 泛黄米色 + 竖向条纹（周期函数）+ 纸纤维 + 大块洇湿污渍 + 底部踢脚线
inline GLuint makeWallpaper(unsigned int seed)
{
    std::vector<unsigned char> px(TEX_SIZE * TEX_SIZE * 3);

    for (int y = 0; y < TEX_SIZE; ++y)
    {
        for (int x = 0; x < TEX_SIZE; ++x)
        {
            float u = (x + 0.5f) / TEX_SIZE;
            float v = (y + 0.5f) / TEX_SIZE;

            float stripe = 0.5f + 0.5f * std::sin(u * 6.2831853f * 16.0f);   // 壁纸竖条
            float weave  = 0.5f + 0.5f * std::sin(v * 6.2831853f * 96.0f);   // 细织纹
            float paper  = fbm(u * 48.0f, v * 48.0f, seed + 1u, 2);          // 纸纤维
            float blot   = fbm(u * 3.0f,  v * 3.0f,  seed + 2u, 4);          // 大块洇湿
            float damp   = glm::smoothstep(0.58f, 0.78f, blot);

            glm::vec3 base(0.760f, 0.700f, 0.480f);
            glm::vec3 stain(0.330f, 0.285f, 0.190f);

            glm::vec3 c = base
                * (0.93f + 0.07f * stripe)
                * (0.92f + 0.10f * paper)
                * (0.97f + 0.03f * weave);

            c = glm::mix(c, stain, damp * 0.62f);

            // 踢脚线：墙脚 v<0.06 压暗
            if (v < 0.062f)
            {
                float edge = glm::smoothstep(0.052f, 0.062f, v);
                c = glm::mix(glm::vec3(0.230f, 0.210f, 0.170f), c, edge);
            }

            int i = (y * TEX_SIZE + x) * 3;
            px[i + 0] = toByte(c.r);
            px[i + 1] = toByte(c.g);
            px[i + 2] = toByte(c.b);
        }
    }
    return uploadTexture(TEX_SIZE, TEX_SIZE, px);
}

// ---------------------------------------------------------------- 地毯
// 脏橄榄色 + 高频短绒 + 中频磨损 + 低频大片污渍
inline GLuint makeCarpet(unsigned int seed)
{
    std::vector<unsigned char> px(TEX_SIZE * TEX_SIZE * 3);

    for (int y = 0; y < TEX_SIZE; ++y)
    {
        for (int x = 0; x < TEX_SIZE; ++x)
        {
            float u = (x + 0.5f) / TEX_SIZE;
            float v = (y + 0.5f) / TEX_SIZE;

            float fib  = fbm(u * 150.0f, v * 150.0f, seed + 3u, 2);   // 短绒
            float pile = fbm(u * 26.0f,  v * 26.0f,  seed + 4u, 3);   // 踩踏痕
            float dirt = glm::smoothstep(0.55f, 0.78f, fbm(u * 2.2f, v * 2.2f, seed + 5u, 4));

            glm::vec3 c = glm::vec3(0.300f, 0.268f, 0.190f) * (0.80f + 0.36f * fib);
            c = glm::mix(c, glm::vec3(0.145f, 0.130f, 0.098f), dirt * 0.55f);
            c *= 0.92f + 0.16f * pile;

            int i = (y * TEX_SIZE + x) * 3;
            px[i + 0] = toByte(c.r);
            px[i + 1] = toByte(c.g);
            px[i + 2] = toByte(c.b);
        }
    }
    return uploadTexture(TEX_SIZE, TEX_SIZE, px);
}

// ---------------------------------------------------------------- 天花板
// 2x2 吸音板 + 深色接缝 + 冲孔 + 轻微泛黄
inline GLuint makeCeiling(unsigned int seed)
{
    std::vector<unsigned char> px(TEX_SIZE * TEX_SIZE * 3);

    for (int y = 0; y < TEX_SIZE; ++y)
    {
        for (int x = 0; x < TEX_SIZE; ++x)
        {
            float u = (x + 0.5f) / TEX_SIZE;
            float v = (y + 0.5f) / TEX_SIZE;

            float fx = u * 2.0f - std::floor(u * 2.0f);
            float fy = v * 2.0f - std::floor(v * 2.0f);
            float dx = std::min(fx, 1.0f - fx);
            float dy = std::min(fy, 1.0f - fy);
            float seam = std::min(dx, dy);
            float isSeam = 1.0f - glm::smoothstep(0.004f, 0.013f, seam);   // 板缝

            float holes = (fbm(u * 160.0f, v * 160.0f, seed + 6u, 1) > 0.87f) ? 1.0f : 0.0f;

            glm::vec3 c = glm::vec3(0.800f, 0.780f, 0.700f)
                * (0.94f + 0.10f * fbm(u * 8.0f, v * 8.0f, seed + 7u, 3));

            c = glm::mix(c, glm::vec3(0.400f, 0.390f, 0.350f), isSeam);
            c = glm::mix(c, glm::vec3(0.560f, 0.545f, 0.490f), holes * 0.50f);

            int i = (y * TEX_SIZE + x) * 3;
            px[i + 0] = toByte(c.r);
            px[i + 1] = toByte(c.g);
            px[i + 2] = toByte(c.b);
        }
    }
    return uploadTexture(TEX_SIZE, TEX_SIZE, px);
}

// ---------------------------------------------------------------- 灯管发光面
// 中心亮、边缘暗的径向衰减 + 两根灯管的条纹 + 老化黄斑
inline GLuint makeLightPanel(unsigned int seed)
{
    std::vector<unsigned char> px(TEX_SIZE * TEX_SIZE * 3);

    for (int y = 0; y < TEX_SIZE; ++y)
    {
        for (int x = 0; x < TEX_SIZE; ++x)
        {
            float u = (x + 0.5f) / TEX_SIZE;
            float v = (y + 0.5f) / TEX_SIZE;

            float cx = (u - 0.5f) * 2.0f;
            float cy = (v - 0.5f) * 2.0f;
            float glow = 1.0f - glm::clamp(cx * cx * 0.80f + cy * cy * 0.55f, 0.0f, 1.0f);

            float tube = 0.5f + 0.5f * std::cos(v * 6.2831853f * 2.0f);     // 两根灯管

            glm::vec3 c = glm::vec3(1.000f, 0.975f, 0.900f) * (0.60f + 0.55f * glow);
            c = glm::mix(c, glm::vec3(0.950f, 0.930f, 0.850f), tube * 0.18f);
            c *= 0.97f + 0.05f * fbm(u * 22.0f, v * 22.0f, seed + 8u, 2);

            int i = (y * TEX_SIZE + x) * 3;
            px[i + 0] = toByte(c.r);
            px[i + 1] = toByte(c.g);
            px[i + 2] = toByte(c.b);
        }
    }
    return uploadTexture(TEX_SIZE, TEX_SIZE, px);
}

struct TextureSet
{
    GLuint wall = 0;
    GLuint floor = 0;
    GLuint ceiling = 0;
    GLuint panel = 0;
};

inline TextureSet createAll(unsigned int seed)
{
    TextureSet t;
    t.wall    = makeWallpaper(seed);
    t.floor   = makeCarpet(seed);
    t.ceiling = makeCeiling(seed);
    t.panel   = makeLightPanel(seed);
    return t;
}

} // namespace proc

#endif
