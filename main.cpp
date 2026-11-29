#define _CRT_SECURE_NO_WARNINGS
#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Shader.h"
#include "Camera.h"
#include "SceneGenerator.h"
#include "ProceduralTexture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// =============================================================================
//  Backrooms —— 程序化"后室"第一人称场景
//  C++ / OpenGL 3.3 core / GLFW / GLAD / GLM，无任何外部图片、模型、音频
// =============================================================================

const unsigned int SCR_WIDTH  = 1280;
const unsigned int SCR_HEIGHT = 720;

const float EYE_HEIGHT      = 1.62f;
const float PLAYER_RADIUS   = 0.32f;
const float WALK_SPEED      = 3.0f;
const float FIGURE_FADE_DIST = 4.5f;    // 走到这个距离内，人影就消失（不追逐、不突脸）

Camera camera(glm::vec3(0.0f, 2.0f, 0.0f));
SceneGenerator scene;

float lastX = SCR_WIDTH / 2.0f;
float lastY = SCR_HEIGHT / 2.0f;
bool  firstMouse = true;

// =============================================================================
//  一、荧光灯闪烁
//  目的：让"照明"这件事本身不可靠，制造不安；只做变暗，绝不做强闪
// =============================================================================
struct LampFlicker
{
    float phase = 0.0f;
    float rate  = 6.5f;      // 每秒判定次数：太高会变成"硬闪"，读作 bug
    bool  dying = false;

    // 灯的类型：走廊荧光灯 / 书房那只很暗又不稳的灯泡 / 摇篮上方那只吊灯。
    // 三种灯闪法完全不同，混在一起用一套参数就全变成"乱闪"。
    int   kind  = 0;         // 0 走廊 / 1 书房 / 2 婴儿房
    float power = 2.6f;      // 满亮度时的强度（走廊 2.6，书房很暗，婴儿房中等）

    // 当前实际亮度。目标值由 flickerTarget 给出，这里做一阶低通跟随，
    // 让"掉电"是灯丝余温衰减的渐变，而不是每帧硬切。
    float value = 1.0f;
};

static float hash11(float x)
{
    float v = std::sin(x * 127.1f) * 43758.5453f;
    return v - std::floor(v);
}

// 返回这一瞬间的"目标亮度"。真实的亮度由主循环做时间平滑跟随这个值。
// 关键：这里只写"想要多亮"，不直接写"现在多亮"——否则每帧硬切就是闪烁 bug 的观感来源。
static float flickerTarget(const LampFlicker& L, float t)
{
    // 镇流器低频呼吸：周期约 4 秒，幅度 4%，属于"看着有点不稳"而不是"在闪"
    float breathe = 0.96f + 0.04f * std::sin(t * 1.6f + L.phase);

    float slot = std::floor(t * L.rate + L.phase * 9.7f);
    float r1 = hash11(slot + L.phase * 13.7f);
    float r2 = hash11(slot * 3.1f + L.phase * 5.3f);

    // 书房的灯泡：本来就只给一点点光，而且接触不良 —— 每十几秒就要断一次，
    // 断的时候整间屋子的书架会一起沉到黑里。这是"昏暗、一闪一闪"的那盏。
    if (L.kind == 1)
    {
        float dim = 0.80f + 0.10f * std::sin(t * 1.10f + L.phase)
                           + 0.06f * std::sin(t * 4.30f + L.phase * 2.1f);
        if (r1 < 0.15f) return 0.03f + 0.10f * r2;      // 断了
        if (r1 < 0.30f) return 0.26f + 0.22f * r2;      // 半亮，像是在挣扎
        return dim * 0.72f;
    }

    // 婴儿房的吊灯：稳得多，只有很慢的呼吸。它不能也乱闪 ——
    // 那盏灯的全部意义是"稳定地照着摇篮"，闪起来就变成和走廊一样的噪音了。
    if (L.kind == 2)
    {
        if (r1 < 0.004f) return 0.55f;
        return 0.94f + 0.06f * std::sin(t * 0.90f + L.phase);
    }

    if (L.dying)                                                        // 快坏的那盏：大部分时间暗着
    {
        if (r1 < 0.52f) return 0.04f + 0.05f * r2;                      // 灭
        if (r1 < 0.74f) return 0.48f + 0.38f * r2;                      // 挣扎一下
        return 0.03f;
    }
    // 偶发掉电：概率从 6% 降到 3.5%，且不再是"跳到底"而是掉到一半左右
    if (r1 < 0.015f) return 0.30f + 0.25f * r2;
    return breathe;
}

// =============================================================================
//  二、HUD：小地图 + 点阵字体（程序化绘制，不用任何字体文件）
// =============================================================================
struct HudVertex
{
    glm::vec2 pos;
    glm::vec4 color;
};

struct HudBatch
{
    std::vector<HudVertex> v;

    void rect(float x0, float y0, float x1, float y1, const glm::vec4& c)
    {
        v.push_back({ glm::vec2(x0, y0), c });
        v.push_back({ glm::vec2(x1, y0), c });
        v.push_back({ glm::vec2(x1, y1), c });
        v.push_back({ glm::vec2(x0, y0), c });
        v.push_back({ glm::vec2(x1, y1), c });
        v.push_back({ glm::vec2(x0, y1), c });
    }

    void tri(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec4& col)
    {
        v.push_back({ a, col });
        v.push_back({ b, col });
        v.push_back({ c, col });
    }
};

// 5x7 点阵字模：每位一行，bit4 是最左侧像素
struct Glyph { char c; unsigned char rows[7]; };

static const Glyph FONT[] =
{
    { '0', { 0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110 } },
    { '1', { 0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110 } },
    { '2', { 0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111 } },
    { '3', { 0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110 } },
    { '4', { 0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010 } },
    { '5', { 0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110 } },
    { '6', { 0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110 } },
    { '7', { 0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000 } },
    { '8', { 0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110 } },
    { '9', { 0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100 } },
    { 'A', { 0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 } },
    { 'B', { 0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110 } },
    { 'C', { 0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110 } },
    { 'D', { 0b11110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b11110 } },
    { 'E', { 0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111 } },
    { 'F', { 0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000 } },
    { 'H', { 0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001 } },
    { 'M', { 0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001 } },
    { 'N', { 0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001, 0b10001 } },
    { 'O', { 0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110 } },
    { 'P', { 0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000 } },
    { 'R', { 0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001 } },
    { 'S', { 0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110 } },
    { 'T', { 0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100 } },
    { 'U', { 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110 } },
    { 'X', { 0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001 } },
    { 'Y', { 0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100, 0b00100 } },
    { 'Z', { 0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111 } },
    { '.', { 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b01100, 0b01100 } },
    { '-', { 0b00000, 0b00000, 0b00000, 0b11111, 0b00000, 0b00000, 0b00000 } },
    { ':', { 0b00000, 0b01100, 0b01100, 0b00000, 0b01100, 0b01100, 0b00000 } },
};

static const Glyph* findGlyph(char c)
{
    for (const Glyph& g : FONT) if (g.c == c) return &g;
    return nullptr;
}

static void drawText(HudBatch& hud, const char* text, float x, float y, float px, const glm::vec4& color)
{
    float cx = x;
    for (const char* p = text; *p; ++p)
    {
        const Glyph* g = findGlyph(*p);
        if (g)
        {
            for (int row = 0; row < 7; ++row)
            {
                for (int col = 0; col < 5; ++col)
                {
                    if (g->rows[row] & (1 << (4 - col)))
                    {
                        float px0 = cx + col * px;
                        float py0 = y + (6 - row) * px;
                        hud.rect(px0, py0, px0 + px * 0.86f, py0 + px * 0.86f, color);
                    }
                }
            }
        }
        cx += 6.0f * px;
    }
}

// 右上角俯视小地图：只显示"已走过"的区域（未知区域一片黑）
static void buildMinimap(HudBatch& hud, float size)
{
    const float margin = 14.0f;
    float x0 = (float)SCR_WIDTH - margin - size;
    float y0 = (float)SCR_HEIGHT - margin - size;

    hud.rect(x0 - 2.0f, y0 - 2.0f, x0 + size + 2.0f, y0 + size + 2.0f, glm::vec4(0.05f, 0.05f, 0.05f, 0.85f));
    hud.rect(x0, y0, x0 + size, y0 + size, glm::vec4(0.02f, 0.02f, 0.02f, 0.90f));

    float cs = size / (float)GRID_W;

    for (int j = 0; j < GRID_H; ++j)
    {
        for (int i = 0; i < GRID_W; ++i)
        {
            if (!scene.explored[j][i]) continue;

            float cx0 = x0 + i * cs;
            float cy0 = y0 + j * cs;

            glm::vec4 c;
            if (scene.solid[j][i]) c = glm::vec4(0.16f, 0.15f, 0.13f, 0.90f);
            else                   c = glm::vec4(0.72f, 0.66f, 0.44f, 0.55f);

            hud.rect(cx0 + 0.5f, cy0 + 0.5f, cx0 + cs - 0.5f, cy0 + cs - 0.5f, c);
        }
    }

    // 玩家：一个指向朝向的小三角
    float px = x0 + (camera.Position.x / (GRID_W * CELL_SIZE)) * size;
    float py = y0 + (camera.Position.z / (GRID_H * CELL_SIZE)) * size;

    glm::vec2 fwd(camera.Front.x, camera.Front.z);
    float fl = glm::length(fwd);
    fwd = (fl > 1e-4f) ? fwd / fl : glm::vec2(0.0f, 1.0f);
    glm::vec2 perp(-fwd.y, fwd.x);

    glm::vec4 red(0.90f, 0.22f, 0.18f, 1.0f);
    hud.tri(glm::vec2(px, py) + fwd * 7.0f,
            glm::vec2(px, py) - fwd * 4.0f + perp * 3.5f,
            glm::vec2(px, py) - fwd * 4.0f - perp * 3.5f, red);
}

// =============================================================================
//  三、回调
// =============================================================================
static void framebufferSizeCallback(GLFWwindow*, int width, int height)
{
    glViewport(0, 0, width, height);
}

static void mouseCallback(GLFWwindow*, double xposIn, double yposIn)
{
    float xpos = (float)xposIn;
    float ypos = (float)yposIn;

    if (firstMouse)
    {
        lastX = xpos;
        lastY = ypos;
        firstMouse = false;
    }

    float xoffset = xpos - lastX;
    float yoffset = lastY - ypos;
    lastX = xpos;
    lastY = ypos;

    camera.ProcessMouseMovement(xoffset, yoffset);
}

static bool g_screenshotRequest = false;
static int  g_screenshotIndex = 0;

static void keyCallback(GLFWwindow* w, int key, int, int action, int)
{
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
        glfwSetWindowShouldClose(w, GLFW_TRUE);
    if (key == GLFW_KEY_F2 && action == GLFW_PRESS)
        g_screenshotRequest = true;
}

// ---- 截图：直接读帧缓冲写成 BMP，避免窗口标题栏进图 ----
static void saveScreenshot(int w, int h)
{
    std::vector<unsigned char> px((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());

    int rowSize = (w * 3 + 3) & ~3;
    int dataSize = rowSize * h;
    int fileSize = 54 + dataSize;

    unsigned char header[54] = { 0 };
    header[0] = 'B'; header[1] = 'M';
    std::memcpy(&header[2], &fileSize, 4);
    int offset = 54;      std::memcpy(&header[10], &offset, 4);
    int infoSize = 40;    std::memcpy(&header[14], &infoSize, 4);
    std::memcpy(&header[18], &w, 4);
    std::memcpy(&header[22], &h, 4);
    short planes = 1;     std::memcpy(&header[26], &planes, 2);
    short bpp = 24;       std::memcpy(&header[28], &bpp, 2);
    std::memcpy(&header[34], &dataSize, 4);

    char name[64];
    std::snprintf(name, sizeof(name), "screenshot_%02d.bmp", ++g_screenshotIndex);

    FILE* f = std::fopen(name, "wb");
    if (!f) { std::printf("screenshot failed: %s\n", name); return; }

    std::fwrite(header, 1, 54, f);

    // glReadPixels 与 BMP 都是自下而上的行序，但 BMP 存 BGR
    std::vector<unsigned char> row(rowSize, 0);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            size_t s = ((size_t)y * w + x) * 3;
            row[x * 3 + 0] = px[s + 2];
            row[x * 3 + 1] = px[s + 1];
            row[x * 3 + 2] = px[s + 0];
        }
        std::fwrite(row.data(), 1, rowSize, f);
    }
    std::fclose(f);
    std::printf("saved %s\n", name);
}

static void focusCallback(GLFWwindow* w, int focused)
{
    if (focused)
    {
        glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        firstMouse = true;
    }
}

// =============================================================================
//  四、出图机位（--selftest 用：离屏渲染 10 个机位并存成 BMP）
// =============================================================================
struct CameraPose
{
    glm::vec3 pos;
    float yaw;
    float pitch;
};

static float yawFromDir(const glm::vec3& d)
{
    return glm::degrees(std::atan2(d.z, d.x));
}

// 出生时该朝哪儿看：优先正前方（-z），被墙挡住就依次试 +x / -x / +z。
// 出图机位 1 和游戏实际开局都用它，保证"截到的第一帧"就是"开局看到的第一帧"。
static glm::vec3 spawnLookDir(const SceneGenerator& s)
{
    return s.SpawnForward();
}

static std::vector<CameraPose> buildShowcasePoses(const SceneGenerator& s)
{
    std::vector<CameraPose> poses;

    // 1) 出生点：朝走廊深处看（与游戏开局朝向一致）
    {
        poses.push_back({ glm::vec3(s.spawnPoint.x, s.spawnPoint.y + EYE_HEIGHT, s.spawnPoint.z),
                          yawFromDir(spawnLookDir(s)), -4.0f });
    }

    // 2) 荧光灯与走廊：从上游走廊看过去，同时看到灯管几何和它的光照范围
    if (!s.lights.empty())
    {
        int ci = s.lightCells[0].x, cj = s.lightCells[0].y;
        int sx = 0, sz = 0;
        if (!s.solid[cj][ci + 1])      sx = 1;
        else if (!s.solid[cj][ci - 1]) sx = -1;
        else if (!s.solid[cj + 1][ci]) sz = 1;
        else                           sz = -1;

        int i = ci, j = cj, steps = 0;
        for (int k = 0; k < 2; ++k)
        {
            int ni = i + sx, nj = j + sz;
            if (s.solid[nj][ni]) break;
            i = ni; j = nj; ++steps;
        }

        if (steps >= 1)
        {
            float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc),
                              yawFromDir(s.lights[0] - glm::vec3(xc, 0.0f, zc)), 12.0f });
        }
    }

    // 3) 坡道：取连续 6 米内有最大高差的一段，沿走廊方向看
    {
        bool found = false;
        float bestGrad = 0.0f;
        CameraPose best{ glm::vec3(0.0f), 0.0f, 0.0f };

        for (int j = 1; j < GRID_H - 3; ++j)
            for (int i = 1; i < GRID_W - 1; ++i)
            {
                if (s.solid[j][i] || s.solid[j + 1][i] || s.solid[j + 2][i]) continue;

                float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                float h0 = s.GroundHeight(xc, zc);
                float h2 = s.GroundHeight(xc, zc + 2.0f * CELL_SIZE);
                float g = std::fabs(h2 - h0);

                if (g > bestGrad)
                {
                    bestGrad = g;
                    best = { glm::vec3(xc, h0 + EYE_HEIGHT, zc), 90.0f, -4.0f };
                    found = true;
                }
            }

        if (found) poses.push_back(best);
    }

    // 4) 被封死的尽端：站在开口那一格朝端墙看，画面正中就是那块板
    {
        int bi = -1, bj = -1;

        if (!s.boardCells.empty())                  // 优先拍真正钉了板的尽端
        {
            bi = s.boardCells[0].x;
            bj = s.boardCells[0].y;
        }
        else
        {
            float bestD = -1.0f;
            for (int j = 1; j < GRID_H - 1; ++j)
                for (int i = 1; i < GRID_W - 1; ++i)
                {
                    if (s.solid[j][i]) continue;
                    int n = 0;
                    if (!s.solid[j - 1][i]) ++n;
                    if (!s.solid[j + 1][i]) ++n;
                    if (!s.solid[j][i - 1]) ++n;
                    if (!s.solid[j][i + 1]) ++n;
                    if (n != 1) continue;

                    float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                    float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                    float d = (xc - s.spawnPoint.x) * (xc - s.spawnPoint.x)
                            + (zc - s.spawnPoint.z) * (zc - s.spawnPoint.z);
                    if (d > bestD) { bestD = d; bi = i; bj = j; }
                }
        }
        if (bi >= 0)
        {
            // dir = 从尽端格指向"唯一开口"的方向
            glm::vec3 dir(0.0f, 0.0f, 0.0f);
            if      (!s.solid[bj - 1][bi]) dir = glm::vec3(0, 0, -1);
            else if (!s.solid[bj + 1][bi]) dir = glm::vec3(0, 0, 1);
            else if (!s.solid[bj][bi - 1]) dir = glm::vec3(-1, 0, 0);
            else                           dir = glm::vec3(1, 0, 0);

            // 站在开口那一格、朝端墙看：画面正中就是"本该是出口、却被封死了"的那面墙。
            // 直接站在尽端格中心会贴到墙上，什么都拍不到。
            float px = (bi + dir.x) * CELL_SIZE + CELL_SIZE * 0.5f;
            float pz = (bj + dir.z) * CELL_SIZE + CELL_SIZE * 0.5f;

            poses.push_back({ glm::vec3(px, s.GroundHeight(px, pz) + EYE_HEIGHT, pz),
                              yawFromDir(-dir), -1.0f });
        }
    }

    // 5) 能看见人影的机位：沿走廊后退 3 格（9 米），保证视线不被墙挡
    if (s.silhouetteCell.x >= 0)
    {
        int ci = s.silhouetteCell.x, cj = s.silhouetteCell.y;
        int sx = 0, sz = 0;
        if (!s.solid[cj][ci + 1])      sx = 1;
        else if (!s.solid[cj][ci - 1]) sx = -1;
        else if (!s.solid[cj + 1][ci]) sz = 1;
        else                           sz = -1;

        int i = ci, j = cj, steps = 0;
        for (int k = 0; k < 3; ++k)
        {
            int ni = i + sx, nj = j + sz;
            if (s.solid[nj][ni]) break;
            i = ni; j = nj; ++steps;
        }

        if (steps >= 2)
        {
            float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc),
                              yawFromDir(s.figureCenter - glm::vec3(xc, 0.0f, zc)), 0.0f });
        }
    }

    // 6) 高台回望：体现高低差
    {
        int row = (int)(GRID_H * 0.63f);
        for (int j = row; j < GRID_H - 1; ++j)
        {
            int i = -1;
            for (int k = 1; k < GRID_W - 1; ++k) if (!s.solid[j][k]) { i = k; break; }
            if (i < 0) continue;

            float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc), 90.0f, -6.0f });
            break;
        }
    }

    // 7) 地面痕迹：站在痕迹旁边低头看，让"人形压痕 + 拖痕"占满下半屏
    if (s.stainCell.x >= 0)
    {
        int ci = s.stainCell.x, cj = s.stainCell.y;

        // 人形长轴沿 z 摆放，所以机位要优先从 z 方向看，才能看到完整的正面轮廓；
        // 站在 x 侧只能看到一堆侧面压扁的黑块。
        int sx = 0, sz = 0;
        if      (!s.solid[cj - 1][ci]) sz = -1;
        else if (!s.solid[cj + 1][ci]) sz =  1;
        else if (!s.solid[cj][ci - 1]) sx = -1;
        else                           sx =  1;

        int i = ci + sx, j = cj + sz;
        if (!s.solid[j][i])
        {
            float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
            float tx = ci * CELL_SIZE + CELL_SIZE * 0.5f;
            float tz = cj * CELL_SIZE + CELL_SIZE * 0.5f;

            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc),
                              yawFromDir(glm::vec3(tx - xc, 0.0f, tz - zc)), -42.0f });
        }
    }

    // 8) 小猪玩偶：站在它上游一格，稍微低头 —— 它只占画面很小一块，
    //    这正是想要的效果：要"看见它在那儿"，而不是"被它怼在脸上"。
    if (s.hasDoll)
    {
        int ci = s.dollCell.x, cj = s.dollCell.y;
        int sx = 0, sz = 0;
        if      (!s.solid[cj][ci - 1]) sx = -1;
        else if (!s.solid[cj][ci + 1]) sx =  1;
        else if (!s.solid[cj - 1][ci]) sz = -1;
        else                           sz =  1;

        int i = ci + sx, j = cj + sz;
        if (!s.solid[j][i])
        {
            glm::vec3 dir((float)sx, 0.0f, (float)sz);
            float xc = s.dollStart.x + dir.x * 2.2f;
            float zc = s.dollStart.z + dir.z * 2.2f;
            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc),
                              yawFromDir(-dir), -30.0f });
        }
    }

    // 9) 手机：站在旁边低头看，屏幕是画面里唯一的冷色光源
    if (s.hasPhone)
    {
        int ci = s.phoneCell.x, cj = s.phoneCell.y;
        int sx = 0, sz = 0;
        if      (!s.solid[cj][ci - 1]) sx = -1;
        else if (!s.solid[cj][ci + 1]) sx =  1;
        else if (!s.solid[cj - 1][ci]) sz = -1;
        else                           sz =  1;

        int i = ci + sx, j = cj + sz;
        if (!s.solid[j][i])
        {
            glm::vec3 dir((float)sx, 0.0f, (float)sz);
            float xc = s.phonePos.x + dir.x * 1.0f;
            float zc = s.phonePos.z + dir.z * 1.0f;
            poses.push_back({ glm::vec3(xc, s.GroundHeight(xc, zc) + EYE_HEIGHT, zc),
                              yawFromDir(-dir), -55.0f });
        }
    }

    // 10) 走廊人影：站在最长那条走廊的首格朝里看，人影正站在前方
    if (!s.shadeCorridors.empty())
    {
        const auto* best = &s.shadeCorridors[0];
        for (const auto& c : s.shadeCorridors)
            if (c.span > best->span) best = &c;

        glm::vec3 axis = best->alongX ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);

        float x = best->alongX ? best->t0 : best->center;
        float z = best->alongX ? best->center : best->t0;

        poses.push_back({ glm::vec3(x, s.GroundHeight(x, z) + EYE_HEIGHT, z),
                          yawFromDir(axis), 0.0f });
    }

    // 11) 书房：站在门口朝里看 —— 书架占一面墙，桌子在中间，一盏很暗的灯
    if (s.studyRoom.exists)
    {
        const auto& r = s.studyRoom;
        float x = (r.doorInside.x + 0.5f) * CELL_SIZE;
        float z = (r.doorInside.y + 0.5f) * CELL_SIZE;
        poses.push_back({ glm::vec3(x, s.GroundHeight(x, z) + EYE_HEIGHT, z),
                          yawFromDir(glm::vec3(r.tablePos.x - x, 0.0f, r.tablePos.z - z)), -6.0f });
    }

    // 12) 婴儿房：站在门口朝摇篮看，正上方那盏灯在画面里
    if (s.nurseryRoom.exists)
    {
        const auto& r = s.nurseryRoom;
        float x = (r.doorInside.x + 0.5f) * CELL_SIZE;
        float z = (r.doorInside.y + 0.5f) * CELL_SIZE;
        poses.push_back({ glm::vec3(x, s.GroundHeight(x, z) + EYE_HEIGHT, z),
                          yawFromDir(glm::vec3(r.tablePos.x - x, 0.0f, r.tablePos.z - z)), -12.0f });

        // 13) 回头：站在摇篮侧后方朝门口看 —— 玩偶正站在那儿
        // 不能站在 away 轴的正线上：那把守夜椅就在摇篮后面 1.95 米处，
        // 加了家具碰撞之后，这个点玩家已经站不进去了，机位也得往旁边让开。
        glm::vec3 dc(x, 0.0f, z);
        glm::vec3 away = r.center - dc;
        away.y = 0.0f;
        if (glm::length(away) < 1e-3f) away = glm::vec3(1.0f, 0.0f, 0.0f);
        away = glm::normalize(away);

        glm::vec3 side = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), away));

        glm::vec3 cp = r.center + away * 2.05f + side * 0.95f;
        cp.x = glm::clamp(cp.x, r.x0 + 0.5f, r.x1 - 0.5f);
        cp.z = glm::clamp(cp.z, r.z0 + 0.5f, r.z1 - 0.5f);

        poses.push_back({ glm::vec3(cp.x, s.GroundHeight(cp.x, cp.z) + EYE_HEIGHT, cp.z),
                          yawFromDir(glm::vec3(dc.x - cp.x, 0.0f, dc.z - cp.z)), -14.0f });
    }

    return poses;
}

// =============================================================================
//  五、小猪玩偶的行走
//  规则很简单：沿着走廊"从一格中心走到下一格中心"，不追人、不加速、不发声。
//  走到一格会停一下（22% 概率歇 1~4 秒），像一只被拖着走的玩偶。
//  玩家靠近到 2.6 米以内 → 完全静止，变回一只不会动的玩偶。
//  这是它唯一的设计：动，是因为没人看；不动，是因为被看着。
// =============================================================================
struct DollWalker
{
    glm::ivec2 cell{ 0, 0 };
    glm::ivec2 next{ 0, 0 };
    glm::ivec2 prev{ -1, -1 };
    glm::vec3  pos{ 0.0f };
    float      yaw = 0.0f;
    float      phase = 0.0f;
    float      speed = 0.42f;       // 米/秒：比人慢很多，慢到不敢肯定它在动
    float      pauseTimer = 0.0f;
    bool       moving = false;

    // ---- 婴儿房事件 ----
    // 一旦被派了"去门口站着"这个任务，就不再随机游走：一路走到指定的那一格然后停住。
    // 任务期间也暂时不受"被看着就不动"的约束 —— 否则它会在半路上冻在你面前。
    glm::ivec2 doorHoldCell{ -1, -1 };
    bool       hold = false;
};

static glm::ivec2 pickDollNext(const SceneGenerator& s, glm::ivec2 c, glm::ivec2 prev, std::mt19937& rng)
{
    static const int DX[4] = { 1, -1, 0, 0 };
    static const int DZ[4] = { 0, 0, 1, -1 };

    glm::ivec2 cand[4];
    int n = 0;
    for (int k = 0; k < 4; ++k)
    {
        int i = c.x + DX[k], j = c.y + DZ[k];
        if (i < 0 || j < 0 || i >= GRID_W || j >= GRID_H) continue;
        if (s.solid[j][i]) continue;
        if (s.IsSpecialRoomCell(i, j)) continue;             // 房间不进去，否则门口那件事就提前穿了
        if (i == prev.x && j == prev.y) continue;            // 尽量不走回头路
        cand[n++] = glm::ivec2(i, j);
    }
    if (n > 0) return cand[rng() % (unsigned)n];

    // 死胡同：只能原路返回（同样不进房间）
    for (int k = 0; k < 4; ++k)
    {
        int i = c.x + DX[k], j = c.y + DZ[k];
        if (i < 0 || j < 0 || i >= GRID_W || j >= GRID_H) continue;
        if (s.solid[j][i] || s.IsSpecialRoomCell(i, j)) continue;
        return glm::ivec2(i, j);
    }
    return c;
}

static void updateDoll(DollWalker& d, const SceneGenerator& s, float dt,
                       const glm::vec3& player, std::mt19937& rng)
{
    // 已经站到门口：不再挪动。它不是"停下来休息"，是"到了"。
    if (d.hold)
    {
        d.moving = false;
        d.pos.y = s.GroundHeight(d.pos.x, d.pos.z);
        return;
    }

    glm::vec3 target((d.next.x + 0.5f) * CELL_SIZE, 0.0f, (d.next.y + 0.5f) * CELL_SIZE);
    glm::vec2 to(target.x - d.pos.x, target.z - d.pos.z);
    float dist = glm::length(to);

    float dp = glm::length(glm::vec2(player.x - d.pos.x, player.z - d.pos.z));

    // 被看着 → 不动。但"去门口"这种有目的的动作不受这条约束，
    // 否则它会永远冻在房间中间，玩家永远看不到它站在门口。
    bool onMission = (d.doorHoldCell.x >= 0);
    bool frozen = (dp < 2.6f) && !onMission;

    if (d.pauseTimer > 0.0f) d.pauseTimer -= dt;

    d.moving = false;
    if (!frozen && d.pauseTimer <= 0.0f && dist > 0.02f)
    {
        float step = d.speed * dt;
        if (step > dist) step = dist;

        d.pos.x += to.x / dist * step;
        d.pos.z += to.y / dist * step;

        // 朝向平滑转到"要去的方向"，不做瞬间转身
        float want = std::atan2(to.x, to.y);                 // 局部 +z 为正面
        float diff = want - d.yaw;
        while (diff >  3.14159265f) diff -= 6.28318531f;
        while (diff < -3.14159265f) diff += 6.28318531f;
        d.yaw += diff * std::min(1.0f, dt * 4.0f);

        d.phase += dt * 8.0f;
        d.moving = true;
    }

    if (dist <= 0.02f)                                       // 到达下一格中心
    {
        d.prev = d.cell;
        d.cell = d.next;

        // 到门口那一格了就站住。位置再往门口挪 1.25 米 —— 格子中心离墙还有 1.5 米，
        // 站在格子中心只是"站在房间边上"，挪到门口才真的是"堵在门框里"。
        if (d.doorHoldCell.x >= 0 && d.cell.x == d.doorHoldCell.x && d.cell.y == d.doorHoldCell.y)
        {
            d.hold = true;
            d.next = d.cell;

            glm::vec3 toDoor((float)(s.nurseryRoom.doorOutside.x - s.nurseryRoom.doorInside.x),
                             0.0f,
                             (float)(s.nurseryRoom.doorOutside.y - s.nurseryRoom.doorInside.y));
            float len = glm::length(toDoor);
            if (len > 1e-4f)
            {
                d.pos += (toDoor / len) * 1.25f;
                d.pos.y = s.GroundHeight(d.pos.x, d.pos.z);
            }

            // 面朝屋子里（也就是面朝正要出门的你），而不是面朝走廊
            glm::vec3 toRoom = s.nurseryRoom.center - d.pos;
            toRoom.y = 0.0f;
            if (glm::length(toRoom) > 1e-4f)
                d.yaw = std::atan2(toRoom.x, toRoom.z);

            std::printf("[event] doll stopped in the nursery doorway\n");
        }
        else
        {
            d.next = pickDollNext(s, d.cell, d.prev, rng);
            if ((rng() % 100u) < 22u) d.pauseTimer = 1.0f + 0.02f * (float)(rng() % 150u);
        }
    }

    d.pos.y = s.GroundHeight(d.pos.x, d.pos.z);
}

// 玩偶脚下的接触阴影：每帧按四个角各自取地面高度重算，
// 这样它走上坡道时阴影也贴着地面，而不是插进地毯或悬空。
static void fillDollShadow(std::vector<SceneVertex>& out, const SceneGenerator& s,
                           const glm::vec3& p, float half)
{
    out.clear();

    float x0 = p.x - half, x1 = p.x + half;
    float z0 = p.z - half, z1 = p.z + half;
    const float lift = 0.006f;

    glm::vec3 a(x0, s.GroundHeight(x0, z0) + lift, z0);
    glm::vec3 b(x1, s.GroundHeight(x1, z0) + lift, z0);
    glm::vec3 c(x1, s.GroundHeight(x1, z1) + lift, z1);
    glm::vec3 d(x0, s.GroundHeight(x0, z1) + lift, z1);

    glm::vec3 n(0.0f, 1.0f, 0.0f);
    const glm::vec2 t00(0.0f, 0.0f), t10(1.0f, 0.0f), t11(1.0f, 1.0f), t01(0.0f, 1.0f);

    // 绕序必须从上方看是逆时针，否则会被背面剔除掉
    out.push_back({ a, n, t00, MAT_DOLL_SHADOW });
    out.push_back({ c, n, t11, MAT_DOLL_SHADOW });
    out.push_back({ b, n, t10, MAT_DOLL_SHADOW });

    out.push_back({ a, n, t00, MAT_DOLL_SHADOW });
    out.push_back({ d, n, t01, MAT_DOLL_SHADOW });
    out.push_back({ c, n, t11, MAT_DOLL_SHADOW });
}

// =============================================================================
//  六、会跟着走的人影
//  不是"追你"，是"镜像你"：它沿走廊到你保持恒定距离 D。
//  你往前一步，它往前一步；你退一步，它也退一步 —— 距离永远不变。
//  所以它既不靠近、也不远离；你停下它就停下，你转身它就换到另一侧（先隐去再出现，
//  免得它瞬移穿过你的身体）。
//  只要离开那条走廊（沿轴向走出端头，或横向离开通道），它就不再存在。
// =============================================================================
struct ShadeState
{
    float sign        = 1.0f;    // 人影在玩家沿轴的哪一侧（+1 / -1）
    float hiddenTimer = 0.0f;
    float phase       = 0.0f;
    float bob         = 0.0f;
    glm::vec3 pos{ 0.0f };
    float yaw  = 0.0f;
    bool  visible = false;

    // ---- 不平滑的那一部分：迟一步、信号不稳 ----
    // 严格的镜像太完美了 —— 完美本身就是破绽。真人不会和你保持像素级同步。
    float lagAxial  = 0.0f;      // 低通后的轴向坐标：起步慢半拍，停下多走半步
    bool  inited    = false;
    float flick     = 1.0f;      // 0.72..1：信号强度，压暗时向雾色淡出
    float glitch    = 0.0f;      // 0..1：行撕裂强度
    float flickPhase = 0.0f;
    float glitchCd   = 3.0f;     // 下一次"信号丢失"的倒计时（秒）
    float seedOff    = 0.0f;     // 让两条走廊的人影不同步
};

static void updateShade(ShadeState& st, const SceneGenerator& s,
                        const SceneGenerator::ShadeCorridor& c,
                        const glm::vec3& player, const glm::vec3& flatFront, float dt,
                        bool snap = false)
{
    // 恒定间距。走廊短的时候必须缩小，否则人影会被两端夹住、只剩两三米 ——
    // 那种距离就不再是"远处有个人"，而是"有个人站在你面前"。
    const float DIST = glm::clamp(c.span * 0.5f - 1.5f, 3.8f, 7.0f);

    glm::vec3 axis = c.alongX ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);

    float lateral = c.alongX ? player.z : player.x;
    float axial   = c.alongX ? player.x : player.z;

    // 玩家必须还站在这条走廊里
    bool inCorridor = std::fabs(lateral - c.center) < 1.25f
                   && axial > c.t0 - 0.75f
                   && axial < c.t0 + c.span + 0.75f;

    // 玩家朝向在走廊轴上的投影，决定人影站在前面还是后面
    bool flipped = false;
    float proj = glm::dot(flatFront, axis);
    if (std::fabs(proj) > 0.25f)
    {
        float want = (proj > 0.0f) ? 1.0f : -1.0f;
        if (want != st.sign)
        {
            st.sign = want;
            if (!snap) st.hiddenTimer = 0.7f;   // 掉头时先隐去，避免它从你身体里穿过去
            flipped = true;
        }
    }

    // 核心：沿轴的坐标 = 玩家的轴向坐标 + 恒定间距。
    // 玩家沿走廊移动多少，它就跟着移动多少 —— 这就是"前进则前进、后退则后退"。
    float target = glm::clamp(axial + st.sign * DIST, c.t0 + 0.5f, c.t0 + c.span - 0.5f);

    // ---- 延迟：它跟得比你想的慢一点 ----
    // 一阶低通（时间常数 0.16 秒）+ 2 厘米死区：
    //   · 你起步，它过半拍才起步；你停下，它还会往前挪一两厘米才站住；
    //   · 死区让这点误差不会被低通慢慢吃掉 —— 它会一直差着那么一点，站得不齐。
    // 以行走速度 3 m/s 计，走动时距离会稳定在 7.5 米左右，停下再回到 7 米，
    // 所以"恒定间距"其实是"围绕 7 米轻微呼吸"，而不是死死钉住。钉住才假。
    if (!st.inited)
    {
        st.lagAxial = target;
        st.inited   = true;
    }
    if (flipped) st.lagAxial = target;      // 换边时直接归位：那 0.7 秒它本来就看不见
    if (snap)                               // 出图时相机是瞬移的，不该等它慢慢跟上来
    {
        st.lagAxial    = target;
        st.hiddenTimer = 0.0f;
    }
    {
        float d = target - st.lagAxial;
        if (std::fabs(d) < 0.02f) d = 0.0f;     // 死区：最后那两厘米它就是不肯对齐
        st.lagAxial += d * (1.0f - std::exp(-dt / 0.16f));
    }
    target = st.lagAxial;

    glm::vec3 pos = c.alongX ? glm::vec3(target, 0.0f, c.center)
                             : glm::vec3(c.center, 0.0f, target);
    pos.y = s.GroundHeight(pos.x, pos.z);

    // ---- 屏闪：信号不稳 ----
    // 亮度：9 Hz 与 21 Hz 两层的轻微抖动，幅度只有 10% 出头。
    // 取两层不同频率是为了不让人看出周期 —— 单一频率会读成"有人按节拍器"。
    st.flickPhase += dt;
    st.flick = glm::clamp(0.87f
                        + 0.075f * std::sin(st.flickPhase * 57.0f + st.seedOff)
                        + 0.045f * std::sin(st.flickPhase * 131.0f + st.seedOff * 2.3f),
                        0.72f, 1.0f);

    // 行撕裂：每 4~8 秒来一次，0.15 秒内衰减完。
    // 只有 0.15 秒、且只丢一部分扫描带 —— 这是"信号跳了一下"，不是频闪。
    st.glitchCd -= dt;
    if (st.glitchCd <= 0.0f)
    {
        st.glitch   = 0.55f + 0.45f * hash11(st.flickPhase * 3.7f + st.seedOff);
        st.glitchCd = 4.0f + 4.5f * hash11(st.flickPhase * 1.9f + st.seedOff + 7.1f);
    }
    st.glitch = std::max(0.0f, st.glitch - dt * 6.5f);

    // 撕裂的瞬间整个剪影还会横向滑一下（约 2 厘米）——
    // 这是"画面信号"在错位，而不是"人在动"。所以只在 glitch 高的时候出现。
    if (st.glitch > 0.25f)
    {
        float slip = 0.02f * std::sin(st.flickPhase * 90.0f) * (st.glitch - 0.25f);
        if (c.alongX) pos.z += slip; else pos.x += slip;
    }

    // 它自己也该"在走"：按它实际的移动速度给一点上下起伏
    float moved = glm::length(glm::vec2(pos.x - st.pos.x, pos.z - st.pos.z));
    float speed = moved / std::max(dt, 1e-4f);

    st.phase += dt * (3.0f + 2.2f * std::min(speed, 3.5f));
    st.bob    = (speed > 0.15f) ? 0.018f * std::fabs(std::sin(st.phase)) : 0.0f;

    // 局部 +z 是正面 → 让它背对走廊深处、也就是背对你
    st.yaw = glm::degrees(std::atan2(axis.x * st.sign, axis.z * st.sign));

    float dist = glm::length(glm::vec2(pos.x - player.x, pos.z - player.z));

    st.hiddenTimer -= dt;

    // 走出走廊就消失；距离被走廊端头压到 3.4 米以内也消失（否则会贴到脸上）
    st.visible = inCorridor && dist > 3.4f && st.hiddenTimer <= 0.0f;


    st.pos = pos;
}

// =============================================================================
//  七、main
// =============================================================================
int main(int argc, char** argv)
{
    unsigned int seed = (unsigned int)std::chrono::system_clock::now().time_since_epoch().count();
    bool  selftest   = false;
    bool  simDoor    = false;       // 调试：相机钉在摇篮边，验证"玩偶到门口"这条链路
    float fogOverride = -1.0f;      // --fog 0.0~1.0 强制指定浓雾强度（调试/出图用）
    for (int a = 1; a < argc; ++a)
    {
        if (std::strcmp(argv[a], "--seed") == 0 && a + 1 < argc)
            seed = (unsigned int)std::stoul(argv[++a]);
        if (std::strcmp(argv[a], "--selftest") == 0)
            selftest = true;
        if (std::strcmp(argv[a], "--sim-door") == 0)
            simDoor = true;
        if (std::strcmp(argv[a], "--fog") == 0 && a + 1 < argc)
            fogOverride = std::clamp((float)std::atof(argv[++a]), 0.0f, 1.0f);
    }

    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);
    if (selftest) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);   // 离屏出图，不弹窗

    GLFWwindow* window = glfwCreateWindow(SCR_WIDTH, SCR_HEIGHT, "Backrooms", NULL, NULL);
    if (!window)
    {
        std::printf("Failed to create GLFW window\n");
        glfwTerminate();
        return -1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        std::printf("Failed to initialize GLAD\n");
        return -1;
    }

    std::printf("OpenGL %s | GLSL %s\n",
        (const char*)glGetString(GL_VERSION),
        (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));

    glfwSetFramebufferSizeCallback(window, framebufferSizeCallback);
    glfwSetCursorPosCallback(window, mouseCallback);
    glfwSetKeyCallback(window, keyCallback);
    glfwSetWindowFocusCallback(window, focusCallback);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_MULTISAMPLE);

    // ---- 生成关卡与几何 ----
    scene.Generate(seed);

    int junctions = 0, deadends = 0;
    for (int j = 1; j < GRID_H - 1; ++j)
        for (int i = 1; i < GRID_W - 1; ++i)
        {
            if (scene.solid[j][i]) continue;
            int n = 0;
            if (!scene.solid[j - 1][i]) ++n;
            if (!scene.solid[j + 1][i]) ++n;
            if (!scene.solid[j][i - 1]) ++n;
            if (!scene.solid[j][i + 1]) ++n;
            if (n >= 3) ++junctions;
            if (n == 1) ++deadends;
        }

    int openCells = 0;
    for (int j = 0; j < GRID_H; ++j)
        for (int i = 0; i < GRID_W; ++i)
            if (!scene.solid[j][i]) ++openCells;

    std::printf("[layout] seed=%u  open=%d  branch=%d  deadend=%d  lights=%d  verts=%d  figure=%d\n",
        seed, openCells, junctions, deadends,
        (int)scene.lights.size(), (int)scene.vertices.size(), (int)scene.figureVertices.size());
    std::printf("[layout] spawn=(%.1f, %.1f) cell=(%d,%d)\n",
        scene.spawnPoint.x, scene.spawnPoint.z,
        (int)(scene.spawnPoint.x / CELL_SIZE), (int)(scene.spawnPoint.z / CELL_SIZE));

    if (scene.hasDoll)
        std::printf("[props] doll cell=(%d,%d) at (%.1f, %.1f)  verts=%d\n",
            scene.dollCell.x, scene.dollCell.y, scene.dollStart.x, scene.dollStart.z,
            (int)scene.dollVertices.size());
    if (scene.hasPhone)
        std::printf("[props] phone cell=(%d,%d) at (%.1f, %.1f)\n",
            scene.phoneCell.x, scene.phoneCell.y, scene.phonePos.x, scene.phonePos.z);

    for (const auto& c : scene.shadeCorridors)
        std::printf("[props] shade corridor along=%s line=%d cells=%d..%d  center=%.1f t0=%.1f span=%.1f\n",
            c.alongX ? "x" : "z", c.lineIndex, c.cellStart, c.cellEnd, c.center, c.t0, c.span);

    if (scene.studyRoom.exists)
        std::printf("[room] study   cells=(%d,%d) desk=(%.1f,%.1f) shelfAlong=%s lamp=(%.1f,%.1f,%.1f) idx=%d\n",
            scene.studyRoom.i, scene.studyRoom.j,
            scene.studyRoom.tablePos.x, scene.studyRoom.tablePos.z,
            scene.studyRoom.shelfAlongX ? "x" : "z",
            scene.studyRoom.lampPos.x, scene.studyRoom.lampPos.y, scene.studyRoom.lampPos.z,
            scene.studyLampIndex);

    if (scene.nurseryRoom.exists)
        std::printf("[room] nursery cells=(%d,%d) cradle=(%.1f,%.1f) door in=(%d,%d) out=(%d,%d) lamp=(%.1f,%.1f,%.1f) idx=%d\n",
            scene.nurseryRoom.i, scene.nurseryRoom.j,
            scene.nurseryRoom.tablePos.x, scene.nurseryRoom.tablePos.z,
            scene.nurseryRoom.doorInside.x, scene.nurseryRoom.doorInside.y,
            scene.nurseryRoom.doorOutside.x, scene.nurseryRoom.doorOutside.y,
            scene.nurseryRoom.lampPos.x, scene.nurseryRoom.lampPos.y, scene.nurseryRoom.lampPos.z,
            scene.nurseryLampIndex);

    // ---- 碰撞自检 ----
    // 家具进了碰撞系统之后，最怕的是"家具正好把门口或出生点堵死"。
    // 这几处一旦被挡，玩家开局就被关在格子里，所以每次生成都验一遍并打出来。
    {
        auto freeAt = [&](float x, float z) { return !scene.Blocked(x, z, PLAYER_RADIUS); };
        auto cellCenter = [](int i, int j)
        {
            return glm::vec2((i + 0.5f) * CELL_SIZE, (j + 0.5f) * CELL_SIZE);
        };

        int blocked = 0;
        if (!freeAt(scene.spawnPoint.x, scene.spawnPoint.z)) ++blocked;
        if (scene.hasDoll  && !freeAt(scene.dollStart.x, scene.dollStart.z))   ++blocked;
        if (scene.hasPhone && !freeAt(scene.phonePos.x, scene.phonePos.z))     ++blocked;

        for (const auto* r : { &scene.studyRoom, &scene.nurseryRoom })
        {
            if (!r->exists) continue;
            glm::vec2 a = cellCenter(r->doorInside.x,  r->doorInside.y);
            glm::vec2 b = cellCenter(r->doorOutside.x, r->doorOutside.y);
            if (!freeAt(a.x, a.y)) ++blocked;
            if (!freeAt(b.x, b.y)) ++blocked;
        }

        std::printf("[collision] furniture=%d  blockedKeyPoints=%d\n",
            (int)scene.furniture.size(), blocked);
    }

    // ---- 上传主体几何 ----
    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(scene.vertices.size() * sizeof(SceneVertex)),
        scene.vertices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- 人影剪影单独一组（靠近就整组不画）----
    GLuint figVao = 0, figVbo = 0;
    glGenVertexArrays(1, &figVao);
    glGenBuffers(1, &figVbo);
    glBindVertexArray(figVao);
    glBindBuffer(GL_ARRAY_BUFFER, figVbo);
    glBufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(scene.figureVertices.size() * sizeof(SceneVertex)),
        scene.figureVertices.empty() ? nullptr : scene.figureVertices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- 小猪玩偶单独一组（每帧带自己的 model 矩阵：平移 + 转身 + 走路摇晃）----
    GLuint dollVao = 0, dollVbo = 0;
    glGenVertexArrays(1, &dollVao);
    glGenBuffers(1, &dollVbo);
    glBindVertexArray(dollVao);
    glBindBuffer(GL_ARRAY_BUFFER, dollVbo);
    glBufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(scene.dollVertices.size() * sizeof(SceneVertex)),
        scene.dollVertices.empty() ? nullptr : scene.dollVertices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- 婴儿房的摇篮：单独一组，每帧带着自己的 model 矩阵（绕长轴慢慢摇）----
    GLuint cradleVao = 0, cradleVbo = 0;
    glGenVertexArrays(1, &cradleVao);
    glGenBuffers(1, &cradleVbo);
    glBindVertexArray(cradleVao);
    glBindBuffer(GL_ARRAY_BUFFER, cradleVbo);
    glBufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(scene.cradleVertices.size() * sizeof(SceneVertex)),
        scene.cradleVertices.empty() ? nullptr : scene.cradleVertices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- 玩偶接触阴影：6 个顶点每帧重算，动态缓冲 ----
    GLuint shadowVao = 0, shadowVbo = 0;
    glGenVertexArrays(1, &shadowVao);
    glGenBuffers(1, &shadowVbo);
    glBindVertexArray(shadowVao);
    glBindBuffer(GL_ARRAY_BUFFER, shadowVbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(6 * sizeof(SceneVertex)), nullptr, GL_DYNAMIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- 跟随型人影（几何原点在脚底，位置每帧用 model 矩阵给）----
    GLuint shadeVao = 0, shadeVbo = 0;
    glGenVertexArrays(1, &shadeVao);
    glGenBuffers(1, &shadeVbo);
    glBindVertexArray(shadeVao);
    glBindBuffer(GL_ARRAY_BUFFER, shadeVbo);
    glBufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(scene.shadeVertices.size() * sizeof(SceneVertex)),
        scene.shadeVertices.empty() ? nullptr : scene.shadeVertices.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, position));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, normal));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), (void*)offsetof(SceneVertex, material));
    glEnableVertexAttribArray(3);
    glBindVertexArray(0);

    // ---- HUD 动态缓冲 ----
    GLuint hudVao = 0, hudVbo = 0;
    glGenVertexArrays(1, &hudVao);
    glGenBuffers(1, &hudVbo);
    glBindVertexArray(hudVao);
    glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(HudVertex), (void*)offsetof(HudVertex, pos));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(HudVertex), (void*)offsetof(HudVertex, color));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);

    // ---- 着色器（全部从磁盘读取）----
    Shader sceneShader("shader.vert", "shader.frag");
    Shader hudShader("hud.vert", "hud.frag");

    // ---- 程序化纹理 ----
    proc::TextureSet tex = proc::createAll(seed);

    // ---- 相机与控制参数 ----
    camera.Position = glm::vec3(scene.spawnPoint.x, scene.spawnPoint.y + EYE_HEIGHT, scene.spawnPoint.z);
    camera.MovementSpeed = WALK_SPEED;
    camera.Zoom = 62.0f;

    // 开局朝向：不要死盯着 -z（那面可能是墙），按实际可走的方向定，和出图机位 1 一致
    camera.Yaw = yawFromDir(spawnLookDir(scene));
    camera.Pitch = -4.0f;
    camera.ProcessMouseMovement(0.0f, 0.0f);

    // ---- 雾：基准色与基准密度 ----
    // 之前"看不到雾"有三个原因，这里逐个改掉：
    //   1) 雾色 (0.085,0.078,0.062) 和被灯照亮的墙纸几乎同色 → 混完看不出边界
    //   2) 用了 exp(-(dens*d)^2) 平方雾，10~20 米内几乎为 0 → 走廊尺度上等于没有雾
    //   3) 全场一个常数密度 → 只是"整体发灰"，不像"空气里有东西"
    // 雾色必须是"被灯照亮的浮尘"的颜色，也就是要比暗处的场景更亮。
    // 之前取 0.085 比墙面还暗 —— 于是"加雾"等于"把画面压黑"，看起来完全不像雾。
    const glm::vec3 fogColor(0.245f, 0.226f, 0.184f);
    const float fogDensity = 0.052f;
    glClearColor(fogColor.r, fogColor.g, fogColor.b, 1.0f);

    // ---- 浓雾周期：淡 → 渐浓 → 浓 → 快速退去（"一阵浓雾过后突然清楚"）----
    int   fogStage = 0;
    float fogTimer = 0.0f;
    float fogDur   = 18.0f;
    float fogSurge = 0.0f;

    // ---- 灯：每盏一个闪烁状态 + 颜色 ----
    // lights[] 的排布是：走廊荧光灯在前，两个房间的吊灯追加在末尾（下标由场景给出）。
    std::vector<LampFlicker> lamps(scene.lights.size());
    std::vector<glm::vec3> lightColors(scene.lights.size());
    for (int i = 0; i < (int)lamps.size(); ++i)
    {
        lamps[i].phase = 0.37f * (float)i;
        lamps[i].rate  = 5.0f + 1.3f * (float)i;
        lamps[i].kind  = 0;
        lamps[i].power = 2.6f;
    }

    // 书房：很暗 + 很容易断。power 只有走廊的四分之一左右，
    // 加上 flickerTarget 里 kind==1 的额外压制，实际亮度约是走廊的 1/8 ——
    // 刚好够看清书架上有书，但看不清书脊上写的是什么。
    if (scene.studyLampIndex >= 0)
    {
        LampFlicker& L = lamps[scene.studyLampIndex];
        L.kind  = 1;
        L.power = 0.26f;
        L.rate  = 7.5f;
    }

    // 婴儿房：比走廊暗，但不乱闪 —— 它是这间屋子里唯一"还正常"的东西。
    if (scene.nurseryLampIndex >= 0)
    {
        LampFlicker& L = lamps[scene.nurseryLampIndex];
        L.kind  = 2;
        L.power = 1.30f;
        L.rate  = 3.4f;
    }

    // 把离出生点最远的那盏走廊灯设为"快坏的"：远处始终有一团忽明忽暗的死光
    int dyingIndex = -1;
    float farD = -1.0f;
    for (int i = 0; i < (int)scene.lights.size(); ++i)
    {
        if (lamps[i].kind != 0) continue;          // 房间里的灯不参与"坏灯"抽签
        float dx = scene.lights[i].x - scene.spawnPoint.x;
        float dz = scene.lights[i].z - scene.spawnPoint.z;
        float d = dx * dx + dz * dz;
        if (d > farD) { farD = d; dyingIndex = i; }
    }
    if (dyingIndex >= 0)
    {
        lamps[dyingIndex].dying = true;
        lamps[dyingIndex].rate = 2.6f;      // 坏灯是"隔几秒挣扎一下"，不是连闪
    }

    std::printf("Keys: WASD move / Shift run / mouse look / Esc quit\n");
    std::printf("Debug: F2 saves a screenshot (BMP, working dir)\n");

    // ---- 自检出图模式 ----
    std::vector<CameraPose> poses;
    int  poseIndex = 0;
    int  poseFrame = 0;
    if (selftest)
    {
        poseIndex = 0;
        poseFrame = 0;
        {
            int nBoard = 0, nStain = 0;
            for (const auto& v : scene.vertices)
            {
                if (v.material > 10.5f && v.material < 11.5f) ++nBoard;
                else if (v.material > 11.5f) ++nStain;
            }
            std::printf("[scene] board verts=%d  stain verts=%d\n", nBoard, nStain);
        }
        poses = buildShowcasePoses(scene);
        std::printf("[selftest] poses = %d  figure=(%.1f, %.1f, %.1f) cell=(%d,%d)\n",
            (int)poses.size(), scene.figureCenter.x, scene.figureCenter.y, scene.figureCenter.z,
            scene.silhouetteCell.x, scene.silhouetteCell.y);
        for (int i = 0; i < (int)poses.size(); ++i)
            std::printf("  pose %d: (%.1f, %.1f, %.1f) yaw=%.0f pitch=%.0f\n", i,
                poses[i].pos.x, poses[i].pos.y, poses[i].pos.z, poses[i].yaw, poses[i].pitch);
    }

    // ---- 主循环 ----
    double lastTime = glfwGetTime();
    int    frameCount = 0;
    double fpsAccum = 0.0;
    float  fps = 60.0f;
    float  bobPhase = 0.0f;
    HudBatch hud;

    // ---- 小猪玩偶的行走状态 ----
    std::mt19937 dollRng(seed ^ 0x51D11u);
    DollWalker doll;
    if (scene.hasDoll)
    {
        doll.cell = scene.dollCell;
        doll.pos  = scene.dollStart;
        doll.next = pickDollNext(scene, doll.cell, glm::ivec2(-1, -1), dollRng);
        doll.yaw  = std::atan2((float)(doll.next.x - doll.cell.x),
                               (float)(doll.next.y - doll.cell.y));
    }

    // ---- 手机屏幕亮度：低通跟随，只变暗不硬闪 ----
    float screenGlow = 0.85f;

    // ---- 摇篮朝向 ----
    // 让长轴与"进门方向"垂直：从门口看过去看到的是摇篮的侧面，
    // 才看得出来它在摇；顺着长轴看，只是在原地微微转一下，几乎看不见。
    // 角度由 SceneGenerator 统一给出 —— 碰撞盒用的也是这个值。
    float cradleYaw = scene.CradleYaw();

    // ---- 婴儿房事件 ----
    // 你在看摇篮的时候，它已经从门外走进来了；等你转身要走，它就站在门口。
    // 只在你视线之外动手（见下面的可见性判定），所以你永远看不到"瞬移"这一刻。
    float nurseryInsideT = 0.0f;     // 玩家在这间屋子里已经待了多久
    bool  nurseryPlaced  = false;    // 玩偶是否已经被派到门口
    bool  nurseryWasIn   = false;
    float simHoldT       = -1.0f;    // --sim-door 用

    // 提交给着色器的光源数组（6 盏灯 + 手机），每帧复用同一块内存
    std::vector<glm::vec3> allLightPos, allLightColor;

    // 玩偶接触阴影的顶点（每帧按地面高度重算）
    std::vector<SceneVertex> shadowVerts;

    // 跟随型人影的状态（每条走廊一个）
    std::vector<ShadeState> shadeStates(scene.shadeCorridors.size());
    for (size_t k = 0; k < shadeStates.size(); ++k)
    {
        const auto& c = scene.shadeCorridors[k];
        shadeStates[k].pos = c.alongX ? glm::vec3(c.t0, 0.0f, c.center)
                                      : glm::vec3(c.center, 0.0f, c.t0);
        shadeStates[k].sign = 1.0f;

        // 两条走廊的人影不能同频闪、同时撕裂 —— 同频就露馅了：
        // 那说明"它们"其实是同一个东西，而且由同一段代码驱动。
        shadeStates[k].seedOff  = 13.7f * (float)k + 4.1f;
        shadeStates[k].glitchCd = 3.0f + 2.5f * (float)k;
    }

    while (!glfwWindowShouldClose(window))
    {
        double now = glfwGetTime();
        float dt = (float)(now - lastTime);
        lastTime = now;
        if (dt > 0.1f) dt = 0.1f;

        glfwPollEvents();

        // ---- 移动：分轴检测 → 贴墙滑动而不是卡死 ----
        glm::vec3 flatFront = glm::normalize(glm::vec3(camera.Front.x, 0.0f, camera.Front.z));
        glm::vec3 flatRight = glm::normalize(glm::cross(flatFront, glm::vec3(0.0f, 1.0f, 0.0f)));

        glm::vec3 wish(0.0f);
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) wish += flatFront;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) wish -= flatFront;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) wish -= flatRight;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) wish += flatRight;

        bool moving = glm::length(wish) > 1e-4f;
        if (moving)
        {
            wish = glm::normalize(wish);
            float speed = WALK_SPEED;
            if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) speed *= 1.7f;

            glm::vec3 delta = wish * speed * dt;
            glm::vec2 p(camera.Position.x, camera.Position.z);

            if (!scene.Blocked(p.x + delta.x, p.y, PLAYER_RADIUS)) p.x += delta.x;
            if (!scene.Blocked(p.x, p.y + delta.z, PLAYER_RADIUS)) p.y += delta.z;

            camera.Position.x = p.x;
            camera.Position.z = p.y;

            bobPhase += dt * 7.5f * (speed / WALK_SPEED);
        }

        // ---- 高度跟随地面 + 走路时的轻微起伏（"身体感"）----
        float ground = scene.GroundHeight(camera.Position.x, camera.Position.z);
        float bob = moving ? 0.022f * std::sin(bobPhase) : 0.0f;
        float targetY = ground + EYE_HEIGHT + bob;
        camera.Position.y += (targetY - camera.Position.y) * std::min(1.0f, dt * 16.0f);

        scene.MarkExplored(camera.Position.x, camera.Position.z, 1.8f);

        // 自检模式：强制切到预设机位
        if (selftest && poseIndex < (int)poses.size())
        {
            camera.Position = poses[poseIndex].pos;
            camera.Yaw = poses[poseIndex].yaw;
            camera.Pitch = poses[poseIndex].pitch;
            camera.ProcessMouseMovement(0.0f, 0.0f);   // 让 Front/Right/Up 跟着重算
            scene.MarkExplored(camera.Position.x, camera.Position.z, 3.0f);

            // 出图时按机位摆玩偶：常规机位放在它出生的走廊里，
            // 最后那张"回头看门口"才放到婴儿房门口。
            // 正常游戏里它是自己趁你不注意走过去的，出图只有几帧，等不到那一刻。
            if (scene.hasDoll)
            {
                int doorPose = scene.nurseryRoom.exists ? (int)poses.size() - 1 : -1;

                doll.hold = true;
                if (poseIndex == doorPose)
                {
                    const auto& r = scene.nurseryRoom;
                    glm::vec3 toDoor((float)(r.doorOutside.x - r.doorInside.x), 0.0f,
                                     (float)(r.doorOutside.y - r.doorInside.y));
                    float len = glm::length(toDoor);
                    if (len > 1e-4f) toDoor /= len;

                    doll.cell = r.doorInside;
                    doll.pos  = glm::vec3((r.doorInside.x + 0.5f) * CELL_SIZE, 0.0f,
                                          (r.doorInside.y + 0.5f) * CELL_SIZE) + toDoor * 1.25f;

                    glm::vec3 toRoom = r.center - doll.pos;
                    doll.yaw = std::atan2(toRoom.x, toRoom.z);
                }
                else
                {
                    doll.pos = scene.dollStart;
                    doll.yaw = std::atan2(camera.Position.x - doll.pos.x,
                                          camera.Position.z - doll.pos.z);
                }
                doll.pos.y = scene.GroundHeight(doll.pos.x, doll.pos.z);
            }
        }

        // 调试：站在摇篮边、背对门口看着摇篮，等玩偶在门口站住；
        // 站住之后转身拍一张，用来确认整条链路真的跑通了。
        if (simDoor && scene.nurseryRoom.exists)
        {
            const auto& r = scene.nurseryRoom;
            glm::vec3 dc((float)r.doorInside.x * CELL_SIZE + CELL_SIZE * 0.5f, 0.0f,
                         (float)r.doorInside.y * CELL_SIZE + CELL_SIZE * 0.5f);
            glm::vec3 away = r.center - dc;
            away.y = 0.0f;
            if (glm::length(away) > 1e-3f) away = glm::normalize(away);

            glm::vec3 cp = r.center - away * 1.15f;
            camera.Position = glm::vec3(cp.x, scene.GroundHeight(cp.x, cp.z) + EYE_HEIGHT, cp.z);

            if (simHoldT < 0.0f)                       // 第一阶段：看着摇篮（门在背后）
            {
                camera.Yaw = yawFromDir(r.center - cp);
                if (doll.hold)
                {
                    std::printf("[sim] doll holds at (%.2f, %.2f) cell=(%d,%d)\n",
                                doll.pos.x, doll.pos.z, doll.cell.x, doll.cell.y);
                    simHoldT = 0.0f;
                }
            }
            else                                       // 第二阶段：转身看门口
            {
                simHoldT += dt;
                camera.Yaw = yawFromDir(dc - cp);
                if (simHoldT > 0.8f)
                {
                    g_screenshotRequest = true;
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                }
            }
            camera.Pitch = -8.0f;
            camera.ProcessMouseMovement(0.0f, 0.0f);
        }

        // ---- 灯光闪烁 ----
        // 目标亮度 → 一阶低通 → 实际亮度（时间常数约 70ms）。
        // 掉电仍然看得出"啪"一下，但不会再有逐帧硬切造成的碎闪。
        float t = (float)now;
        float kLamp = std::min(1.0f, dt * 14.0f);
        for (int i = 0; i < (int)lamps.size(); ++i)
        {
            float target = flickerTarget(lamps[i], t);
            lamps[i].value += (target - lamps[i].value) * kLamp;
            lightColors[i] = glm::vec3(1.00f, 0.96f, 0.86f) * lamps[i].power * lamps[i].value;
        }

        // 灯泡自身的自发光亮度：直接取那盏灯的实际值，灯暗 → 灯泡也暗
        float studyGlow   = (scene.studyLampIndex   >= 0) ? lamps[scene.studyLampIndex].value   : 0.0f;
        float nurseryGlow = (scene.nurseryLampIndex >= 0) ? lamps[scene.nurseryLampIndex].value : 0.0f;

        // ---- 手机屏幕：断续，但不是"爆闪" ----
        // 一条很慢的正弦当作"电量在掉"，再叠一个约 1.7Hz 的随机槽位偶尔压暗，
        // 最后仍走一阶低通 —— 屏幕该是"忽明忽暗"，不是频闪灯。
        {
            float swing = 0.66f + 0.34f * std::sin(t * 0.83f);
            float slot  = hash11(std::floor(t * 1.7f) + 11.3f);
            if (slot < 0.22f) swing *= 0.30f;                 // 偶尔暗一下（像通知刚过）

            screenGlow += (swing - screenGlow) * std::min(1.0f, dt * 9.0f);
        }

        // ---- 玩偶行走 ----
        if (scene.hasDoll) updateDoll(doll, scene, dt, camera.Position, dollRng);

        // ---- 婴儿房：把玩偶安排到门口 ----
        // 触发条件很克制：你必须已经进到屋里、并且看了摇篮两秒以上。
        // 然后它从门外那一格走进来，走三步就停住 —— 站的位置正好是你出门必须经过的地方。
        if (scene.hasDoll && scene.nurseryRoom.exists && !selftest)
        {
            const SceneGenerator::Room& r = scene.nurseryRoom;
            bool in = scene.InsideNursery(camera.Position.x, camera.Position.z, 0.2f);

            if (in && !nurseryWasIn) nurseryInsideT = 0.0f;
            if (in) nurseryInsideT += dt;
            nurseryWasIn = in;

            if (doll.hold)
            {
                // 站定之后，只有你走远 6 米才放开它 —— 否则它会一直守在门口
                float d = glm::length(glm::vec2(camera.Position.x - doll.pos.x,
                                                camera.Position.z - doll.pos.z));
                if (d > 6.0f)
                {
                    doll.hold = false;
                    doll.doorHoldCell = glm::ivec2(-1, -1);
                    doll.next = pickDollNext(scene, doll.cell, doll.prev, dollRng);
                }
            }
            else if (in && !nurseryPlaced && nurseryInsideT > 2.0f)
            {
                // 只在你视线之外动手：你正看着它的时候，它绝不会挪窝。
                // 除了"它现在在哪"，还要看"它要去的那道门"是不是也在你视野里 ——
                // 否则你正对着门口，它就会当着你的面凭空出现在门框里。
                glm::vec3 front(camera.Front.x, 0.0f, camera.Front.z);
                float fl = glm::length(front);
                if (fl > 1e-3f) front /= fl;

                auto hidden = [&](const glm::vec3& p)
                {
                    glm::vec3 to(p.x - camera.Position.x, 0.0f, p.z - camera.Position.z);
                    float l = glm::length(to);
                    if (l < 1e-3f) return false;
                    return glm::dot(to / l, front) < 0.20f;      // 约 78° 以外，或者干脆在背后
                };

                glm::vec3 doorPos((r.doorOutside.x + 0.5f) * CELL_SIZE, 0.0f,
                                  (r.doorOutside.y + 0.5f) * CELL_SIZE);

                if (hidden(doll.pos) && hidden(doorPos))
                {
                    doll.cell = r.doorOutside;
                    doll.pos  = glm::vec3((r.doorOutside.x + 0.5f) * CELL_SIZE, 0.0f,
                                          (r.doorOutside.y + 0.5f) * CELL_SIZE);
                    doll.pos.y = scene.GroundHeight(doll.pos.x, doll.pos.z);
                    doll.next  = r.doorInside;
                    doll.prev  = r.doorOutside;
                    doll.pauseTimer = 0.0f;
                    doll.yaw   = std::atan2((float)(r.doorInside.x - r.doorOutside.x),
                                            (float)(r.doorInside.y - r.doorOutside.y));
                    doll.doorHoldCell = r.doorInside;
                    nurseryPlaced = true;

                    std::printf("[event] doll moved to nursery door (%d,%d)\n",
                                r.doorInside.x, r.doorInside.y);
                }
            }
        }

        // ---- 跟随型人影 ----
        if (!scene.shadeCorridors.empty())
        {
            glm::vec3 ff(camera.Front.x, 0.0f, camera.Front.z);
            float fl = glm::length(ff);
            if (fl > 1e-4f) ff /= fl;

            for (size_t k = 0; k < shadeStates.size(); ++k)
                updateShade(shadeStates[k], scene, scene.shadeCorridors[k], camera.Position, ff, dt,
                            selftest);
        }

        // ---- 雾的浓淡周期 ----
        // 四段循环，时长带随机抖动，避免"每隔固定几秒一定起雾"被察觉出规律。
        // 退雾只有不到 2 秒，视觉上是"眼前刷地一下清晰了"，但不刺眼、不针对玩家。
        fogTimer += dt;
        if (fogTimer >= fogDur)
        {
            fogTimer = 0.0f;
            fogStage = (fogStage + 1) % 4;

            static const float durBase[4] = { 19.0f, 7.5f, 12.0f, 1.9f };
            fogDur = durBase[fogStage] * (0.72f + 0.56f * hash11(t * 7.13f));
        }
        {
            float s = 0.0f;
            if (fogStage == 1)                        // 渐浓：先是"看不见尽头"，再是"看不见地"
            {
                float k = std::clamp(fogTimer / fogDur, 0.0f, 1.0f);
                s = k * k * (3.0f - 2.0f * k);
            }
            else if (fogStage == 2) s = 1.0f;         // 浓：维持十几秒
            else if (fogStage == 3)                   // 退去：1.9 秒内刷地清晰
            {
                float k = std::clamp(fogTimer / fogDur, 0.0f, 1.0f);
                s = 1.0f - k * k;
            }
            fogSurge = (fogOverride >= 0.0f) ? fogOverride : s;
        }

        // ---- 渲染三维场景 ----
        int fbw = SCR_WIDTH, fbh = SCR_HEIGHT;
        glfwGetFramebufferSize(window, &fbw, &fbh);
        glViewport(0, 0, fbw, fbh);

        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glm::mat4 projection = glm::perspective(glm::radians(camera.Zoom),
            (float)fbw / (float)(fbh ? fbh : 1), 0.05f, 120.0f);
        glm::mat4 view = camera.GetViewMatrix();
        glm::mat4 model = glm::mat4(1.0f);

        sceneShader.use();
        sceneShader.setMat4("model", model);
        sceneShader.setMat4("view", view);
        sceneShader.setMat4("projection", projection);
        sceneShader.setVec3("viewPos", camera.Position);

        // 光源 = 走廊荧光灯 + 两个房间的吊灯 + 手机屏幕（最后一盏，冷色、很弱）
        allLightPos = scene.lights;
        allLightColor = lightColors;
        if (scene.hasPhone)
        {
            allLightPos.push_back(scene.phonePos);
            allLightColor.push_back(glm::vec3(0.52f, 0.70f, 1.00f) * (1.30f * screenGlow));
        }

        sceneShader.setInt("lightCount", (int)allLightPos.size());
        sceneShader.setVec3Array("lightPos", allLightPos);
        sceneShader.setVec3Array("lightColor", allLightColor);
        sceneShader.setFloat("screenGlow", screenGlow);
        sceneShader.setFloat("studyBulbGlow", studyGlow);
        sceneShader.setFloat("nurseryBulbGlow", nurseryGlow);
        sceneShader.setVec3("phonePos",
            scene.hasPhone ? scene.phonePos : glm::vec3(0.0f, -1000.0f, 0.0f));
        sceneShader.setVec3("fogColor", fogColor);
        sceneShader.setFloat("fogDensity", fogDensity);
        sceneShader.setFloat("fogTime", t);
        sceneShader.setFloat("fogSurge", fogSurge);
        sceneShader.setVec2("resolution", glm::vec2((float)fbw, (float)fbh));

        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, tex.wall);    sceneShader.setInt("texWall", 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, tex.floor);   sceneShader.setInt("texFloor", 1);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, tex.ceiling); sceneShader.setInt("texCeiling", 2);
        glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, tex.panel);   sceneShader.setInt("texPanel", 3);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.vertices.size());
        glBindVertexArray(0);

        // 人影：只有距离足够远时才出现，靠近即消失
        if (!scene.figureVertices.empty() && scene.silhouetteCell.x >= 0)
        {
            float dx = camera.Position.x - scene.figureCenter.x;
            float dz = camera.Position.z - scene.figureCenter.z;
            if (dx * dx + dz * dz > FIGURE_FADE_DIST * FIGURE_FADE_DIST)
            {
                glBindVertexArray(figVao);
                glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.figureVertices.size());
                glBindVertexArray(0);
            }
        }

        // 小猪玩偶：唯一需要自带 model 矩阵的物体。
        // 走路时左右轻摇（roll）+ 极小的上下起伏，读起来像"被拽着腿挪"而不是"贴地平移"。
        if (scene.hasDoll && !scene.dollVertices.empty())
        {
            // 先画脚下那块软阴影（跟着地面走，不跟着玩偶摇晃）
            fillDollShadow(shadowVerts, scene, doll.pos, 0.155f);
            glBindVertexArray(shadowVao);
            glBindBuffer(GL_ARRAY_BUFFER, shadowVbo);
            glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(shadowVerts.size() * sizeof(SceneVertex)),
                shadowVerts.data());
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)shadowVerts.size());
            glBindVertexArray(0);

            float rock = doll.moving ? 0.13f * std::sin(doll.phase) : 0.0f;
            float bob  = doll.moving ? 0.010f * std::fabs(std::sin(doll.phase)) : 0.0f;

            glm::mat4 dm(1.0f);
            dm = glm::translate(dm, doll.pos + glm::vec3(0.0f, bob, 0.0f));
            dm = glm::rotate(dm, doll.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
            dm = glm::rotate(dm, rock,     glm::vec3(0.0f, 0.0f, 1.0f));

            sceneShader.setMat4("model", dm);
            glBindVertexArray(dollVao);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.dollVertices.size());
            glBindVertexArray(0);

            sceneShader.setMat4("model", glm::mat4(1.0f));
        }

        // 摇篮：极慢、极小幅度地摇。
        // 周期约 5.4 秒（2π/1.164），幅度 0.05 弧度 ≈ 2.9°。
        // 再快一点就成了摇椅，再大一点就成了机械装置 —— "轻微幅度慢慢摇"是关键。
        if (scene.nurseryRoom.exists && !scene.cradleVertices.empty())
        {
            float rock = 0.050f * std::sin(t * 1.164f)
                       + 0.008f * std::sin(t * 0.41f + 1.7f);      // 一点点不规则，免得像节拍器

            glm::mat4 cm(1.0f);
            cm = glm::translate(cm, scene.nurseryRoom.tablePos);
            cm = glm::rotate(cm, cradleYaw, glm::vec3(0.0f, 1.0f, 0.0f));
            cm = glm::rotate(cm, rock,      glm::vec3(1.0f, 0.0f, 0.0f));

            sceneShader.setMat4("model", cm);
            glBindVertexArray(cradleVao);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.cradleVertices.size());
            glBindVertexArray(0);

            sceneShader.setMat4("model", glm::mat4(1.0f));
        }

        // 跟随型人影：只在那条走廊里存在，与玩家保持恒定间距
        for (int k = 0; k < (int)shadeStates.size(); ++k)
        {
            const ShadeState& st = shadeStates[k];
            if (!st.visible) continue;

            glm::mat4 sm(1.0f);
            sm = glm::translate(sm, st.pos + glm::vec3(0.0f, st.bob, 0.0f));
            sm = glm::rotate(sm, glm::radians(st.yaw), glm::vec3(0.0f, 1.0f, 0.0f));

            // 每条走廊的人影各有一套"信号"参数，逐次提交
            sceneShader.setFloat("shadeFlick",  st.flick);
            sceneShader.setFloat("shadeGlitch", st.glitch);

            sceneShader.setMat4("model", sm);
            glBindVertexArray(shadeVao);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.shadeVertices.size());
            glBindVertexArray(0);
        }
        sceneShader.setMat4("model", glm::mat4(1.0f));

        // ---- HUD：小地图 + 文字 ----
        hud.v.clear();

        char line1[64], line2[64], line3[64];
        std::snprintf(line1, sizeof(line1), "FPS %d", (int)(fps + 0.5f));
        std::snprintf(line2, sizeof(line2), "X %.1f  Y %.1f  Z %.1f",
            camera.Position.x, camera.Position.y, camera.Position.z);
        std::snprintf(line3, sizeof(line3), "SEED %u  BRANCH %d", seed, junctions);

        drawText(hud, line1, 16.0f, 74.0f, 2.2f, glm::vec4(0.92f, 0.90f, 0.80f, 0.95f));
        drawText(hud, line2, 16.0f, 46.0f, 2.2f, glm::vec4(0.92f, 0.90f, 0.80f, 0.95f));
        drawText(hud, line3, 16.0f, 20.0f, 1.8f, glm::vec4(0.75f, 0.72f, 0.62f, 0.85f));

        buildMinimap(hud, 190.0f);

        if (!hud.v.empty())
        {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            hudShader.use();
            hudShader.setVec2("viewport", glm::vec2((float)fbw, (float)fbh));

            glBindVertexArray(hudVao);
            glBindBuffer(GL_ARRAY_BUFFER, hudVbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(hud.v.size() * sizeof(HudVertex)),
                hud.v.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)hud.v.size());
            glBindVertexArray(0);

            glDisable(GL_BLEND);
        }

        if (g_screenshotRequest)
        {
            g_screenshotRequest = false;
            saveScreenshot(fbw, fbh);
        }

        // 自检模式：每个机位渲染 6 帧后再存图，然后换下一个机位
        if (selftest && poseIndex < (int)poses.size())
        {
            if (++poseFrame >= 6)
            {
                saveScreenshot(fbw, fbh);
                poseFrame = 0;
                ++poseIndex;
                if (poseIndex >= (int)poses.size())
                {
                    std::printf("[selftest] done\n");
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                }
            }
        }

        glfwSwapBuffers(window);

        // 自检模式下把帧率压到 ~60，让截图里的 FPS 读数接近真实用户场景
        if (selftest)
        {
            while (glfwGetTime() - lastTime < 0.0166) { /* 空转把周期压到 60Hz */ }
        }

        // ---- FPS：逐帧平滑，HUD 上不会停在 0；标题栏每 0.25 秒刷一次 ----
        if (dt > 1e-5f) fps = fps * 0.92f + (1.0f / dt) * 0.08f;

        ++frameCount;
        fpsAccum += dt;
        if (fpsAccum >= 0.25)
        {
            frameCount = 0;
            fpsAccum = 0.0;

            char title[256];
            std::snprintf(title, sizeof(title),
                "Backrooms  |  FPS %.0f  |  cam (%.2f, %.2f, %.2f)  |  seed %u",
                fps, camera.Position.x, camera.Position.y, camera.Position.z, seed);
            glfwSetWindowTitle(window, title);
        }
    }

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &figVao);
    glDeleteBuffers(1, &figVbo);
    glDeleteVertexArrays(1, &dollVao);
    glDeleteBuffers(1, &dollVbo);
    glDeleteVertexArrays(1, &cradleVao);
    glDeleteBuffers(1, &cradleVbo);
    glDeleteVertexArrays(1, &shadowVao);
    glDeleteBuffers(1, &shadowVbo);
    glDeleteVertexArrays(1, &shadeVao);
    glDeleteBuffers(1, &shadeVbo);
    glDeleteVertexArrays(1, &hudVao);
    glDeleteBuffers(1, &hudVbo);
    glfwTerminate();
    return 0;
}
