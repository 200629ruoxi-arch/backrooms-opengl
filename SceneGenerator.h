#ifndef SCENE_GENERATOR_H
#define SCENE_GENERATOR_H

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

// =============================================================================
//  场景生成器
//  1) 网格迷宫：迭代式 DFS 雕刻（全连通）+ 打通内墙制造环路 + 挖 2x2 小房间
//  2) 高度场：只在 z 方向分段变化 → 平地 / 上坡 / 高台 / 下坡
//  3) 几何全部由代码算出顶点：地面、天花板、墙体、灯具外壳、发光板、剪影
//  4) 光源坐标直接取荧光灯几何的坐标 → "来源明确"
// =============================================================================

static const int   GRID_W      = 15;      // 列数（奇数，迷宫雕刻需要）
static const int   GRID_H      = 15;
static const float CELL_SIZE   = 3.0f;    // 单元格边长 = 走廊宽度（米）
static const float WALL_HEIGHT = 3.0f;    // 层高
static const int   MAX_LIGHTS  = 6;       // 必须与 shader 里数组长度一致

// 材质编号（与 shader.frag 里的判断一一对应）
// 0 墙纸 / 1 地毯 / 2 天花板 / 3..8 第 i 盏灯的发光板 / 9 灯具外壳 / 10 人影剪影
// 11 封板 / 12 浸痕 / 13 人形压痕 / 14 手机机身 / 15 手机屏幕 / 16 玩偶绒毛
// 17 玩偶眼睛 / 18 玩偶接触阴影
static const float MAT_WALL       = 0.0f;
static const float MAT_FLOOR      = 1.0f;
static const float MAT_CEILING    = 2.0f;
static const float MAT_PANEL_BASE = 3.0f;
static const float MAT_HOUSING    = 9.0f;
static const float MAT_FIGURE     = 10.0f;
static const float MAT_BOARD      = 11.0f;   // 封堵通道的石膏板
static const float MAT_STAIN      = 12.0f;   // 地毯上被浸暗的一大片
static const float MAT_TRACE      = 13.0f;   // 压在浸痕上的人形轮廓与拖痕
static const float MAT_PHONE_CASE = 14.0f;   // 手机机身（黑色玻璃 + 金属边框）
static const float MAT_PHONE_HIT  = 15.0f;   // 手机屏幕：自发光，跟随 screenGlow 断续
static const float MAT_DOLL_BODY  = 16.0f;   // 小猪玩偶：粉色绒毛
static const float MAT_DOLL_DARK  = 17.0f;   // 小猪玩偶：眼睛与鼻孔
static const float MAT_DOLL_SHADOW= 18.0f;   // 玩偶脚下的接触阴影（跟地面走的软黑斑）

// ---- 两个特殊房间的家具 ----
static const float MAT_WOOD        = 20.0f;  // 深褐色木料：书架、桌面
static const float MAT_WOOD_DARK   = 21.0f;  // 更暗的木料：桌腿、书架侧板
static const float MAT_BOOK_A      = 22.0f;  // 书脊：暗红
static const float MAT_BOOK_B      = 23.0f;  // 书脊：灰绿
static const float MAT_BOOK_C      = 24.0f;  // 书脊：土黄
static const float MAT_PAPER       = 25.0f;  // 桌上摊开的纸
static const float MAT_CRADLE      = 26.0f;  // 摇篮的木料（比书架浅、上过漆）
static const float MAT_BLANKET     = 27.0f;  // 摇篮里的旧毯子
static const float MAT_SHADE       = 28.0f;  // 灯罩（金属/搪瓷，几乎不反光）
static const float MAT_BULB_STUDY  = 29.0f;  // 书房灯泡：自发光，亮度取 studyBulbGlow
static const float MAT_BULB_NURSERY= 30.0f;  // 摇篮上方灯泡：自发光，取 nurseryBulbGlow
static const float MAT_WALL_STUDY  = 31.0f;  // 书房墙面：深褐色木饰面
static const float MAT_WALL_NURSERY= 32.0f;  // 婴儿房墙面：褪色的灰蓝

struct SceneVertex
{
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    float     material;
};

class SceneGenerator
{
public:
    bool  solid[GRID_H][GRID_W] = {};
    float cornerH[GRID_H + 1][GRID_W + 1] = {};
    bool  explored[GRID_H][GRID_W] = {};

    // 房间隔墙。迷宫本来只有"整格实心"这一种墙，房间却经常开在 3~4 个方向都通的位置，
    // 挖出来就成了路口的加宽段。这两张表记录"两个相邻空格之间竖了一堵墙"：
    //   edgeV[j][i] = 格 (i,j) 与 (i+1,j) 之间（垂直于 x 的墙）
    //   edgeH[j][i] = 格 (i,j) 与 (i,j+1) 之间（垂直于 z 的墙）
    bool  edgeV[GRID_H][GRID_W] = {};
    bool  edgeH[GRID_H][GRID_W] = {};

    std::vector<SceneVertex> vertices;
    std::vector<SceneVertex> figureVertices;   // 人影剪影单独一组：靠近时整组不提交
    std::vector<SceneVertex> dollVertices;     // 小猪玩偶单独一组：每帧带自己的 model 矩阵画
    glm::vec3 figureCenter{ 0.0f };
    std::vector<glm::vec3>   lights;        // 第 i 盏荧光灯的位置
    std::vector<glm::ivec2>  lightCells;    // 第 i 盏灯所在单元格
    std::vector<glm::ivec2>  boardCells;    // 被封死的尽端格（出图机位要优先挑这里）
    glm::ivec2 stainCell{ -1, -1 };         // 地面人形痕迹所在格

    // 家具碰撞体：轴对齐矩形（世界坐标 xz 范围）。网格碰撞只管得了"整格实心"的墙，
    // 书架、桌子、凳子、摇篮、椅子都是贴在房间里的独立构件，必须单独给一圈。
    // 没有这一圈，玩家可以直接走进书架和摇篮里 —— 那就是穿模。
    struct FurnitureBox { float x0, x1, z0, z1; };
    std::vector<FurnitureBox> furniture;

    // 掉在地上的手机
    bool      hasPhone  = false;
    glm::ivec2 phoneCell{ -1, -1 };
    glm::vec3 phonePos{ 0.0f };             // 屏幕中心（世界坐标），main 里当第 7 个点光源用

    // 会自己走的小猪玩偶
    bool      hasDoll   = false;
    glm::ivec2 dollCell{ -1, -1 };
    glm::vec3 dollStart{ 0.0f };            // 出生时的落脚点（脚底）

    // 会跟着走的人影：只存在于"两侧都是墙、前后直通"的直走廊里。
    // 玩家在这条走廊内，它就沿走廊保持固定距离；走出走廊它就消失。
    struct ShadeCorridor
    {
        bool  alongX    = true;
        int   lineIndex = 0;                    // alongX 时是 j，否则是 i
        int   cellStart = 0, cellEnd = 0;       // 沿轴的首末格序号
        float center    = 0.0f;                 // 走廊中心线（垂直于轴的坐标）
        float t0        = 0.0f;                 // 沿轴起点（首格中心）的坐标
        float span      = 0.0f;                 // 沿轴总长（米）
    };
    std::vector<ShadeCorridor> shadeCorridors;
    std::vector<SceneVertex>   shadeVertices;   // 人影几何：原点在脚底中心，朝 +z

    // ---------------------------------------------------------------- 两个特殊房间
    // 后室里"房间"比走廊更像陷阱：走廊只是一直往前，房间是你愿意停下来的地方。
    //   · 书房：书架 + 桌子 + 一盏挂在桌上、昏暗且不稳的灯泡
    //   · 婴儿房：摇篮（极慢地摇）+ 正上方一盏吊灯
    // 房间是 2x2 格（6x6 米），只在开口不超过两个的位置生成，才像一个"房间"。
    struct Room
    {
        bool  exists = false;
        int   i = -1, j = -1;                    // 左上角格
        float x0 = 0, x1 = 0, z0 = 0, z1 = 0;    // 世界坐标范围
        glm::vec3 center{ 0.0f };
        glm::ivec2 doorInside { -1, -1 };        // 门内侧那一格（人影站在这里）
        glm::ivec2 doorOutside{ -1, -1 };        // 门外那一格
        glm::vec3  lampPos{ 0.0f };              // 吊灯灯泡位置（当点光源用）
        glm::vec3  tablePos{ 0.0f };             // 书房：桌子中心；婴儿房：摇篮中心
        bool       shelfAlongX = true;           // 书房书架沿哪个轴展开
        glm::vec3  shelfCenter{ 0.0f };
        float      shelfHalf = 1.15f;            // 书架半宽（沿长轴）
        glm::vec3  chairPos{ 0.0f };             // 婴儿房：守夜椅的中心（碰撞与建模共用）
        glm::vec3  chairAway{ 0.0f, 0.0f, 1.0f }; // 椅子背朝的方向（从门口指向房间深处）
    };
    Room studyRoom, nurseryRoom;
    int  studyLampIndex   = -1;      // 书房吊灯在 lights[] 里的下标
    int  nurseryLampIndex = -1;      // 婴儿房吊灯下标

    std::vector<SceneVertex> cradleVertices;     // 摇篮单独一组：每帧绕长轴慢慢摇

    glm::vec3  spawnPoint{ 0.0f };
    glm::ivec2 silhouetteCell{ -1, -1 };    // 人影所在的格子
    unsigned int seed = 0;

    // ---------------------------------------------------------------- 生成入口
    void Generate(unsigned int s)
    {
        seed = s;

        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W; ++i)
                explored[j][i] = false;

        hasPhone = false;  hasDoll = false;
        phoneCell = glm::ivec2(-1, -1);
        dollCell  = glm::ivec2(-1, -1);
        stainCell = glm::ivec2(-1, -1);
        boardCells.clear();
        shadeCorridors.clear();
        studyRoom   = Room();
        nurseryRoom = Room();
        cradleVertices.clear();
        furniture.clear();

        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W; ++i)
                edgeV[j][i] = edgeH[j][i] = false;

        carve();
        buildHeights();
        chooseSpawn();          // 先定出生点：房间要离它够远，道具要离它够近
        carveRooms();           // 两个特殊房间（书房 / 婴儿房）
        chooseLights();         // 走廊荧光灯：跳过房间格，房间里只留自己那盏吊灯
        chooseSilhouette();
        chooseShades();
        buildMesh();

        MarkExplored(spawnPoint.x, spawnPoint.z, 2.0f);
    }

    // ---------------------------------------------------------------- 查询
    bool IsSolid(int i, int j) const
    {
        if (i < 0 || j < 0 || i >= GRID_W || j >= GRID_H) return true;
        return solid[j][i];
    }

    // 这一格是否属于书房/婴儿房内部。玩偶用它避开房间：
    // 它只该在走廊里游荡，一旦自己晃进婴儿房，"门口出现"那件事就毁了。
    bool IsSpecialRoomCell(int i, int j) const
    {
        return inSpecialRoomCell(i, j);
    }

    // 开局该朝哪儿看：挑四个方向里"一眼望得最远"的那条（数能连续走几格），
    // 同样长时优先 -z。不用固定 -z —— 出生点正前方经常就是一堵墙，
    // 开局第一帧撞墙是最糟的第一印象；而手机也要放在这个方向上才看得见。
    glm::vec3 SpawnForward() const
    {
        int ci = (int)(spawnPoint.x / CELL_SIZE);
        int cj = (int)(spawnPoint.z / CELL_SIZE);

        const int DX[4] = { 0, 0, 1, -1 };
        const int DZ[4] = { -1, 1, 0, 0 };          // 顺序即优先级：-z 最先，平手时留 -z

        int best = 0, bestRun = -1;
        for (int k = 0; k < 4; ++k)
        {
            int run = 0;
            for (int s = 1; s <= 16; ++s)
            {
                int i = ci + DX[k] * s, j = cj + DZ[k] * s;
                if (IsSolid(i, j)) break;
                if (inSpecialRoomCell(i, j)) break;   // 房间门口不算"望得远"
                ++run;
            }
            if (run > bestRun) { bestRun = run; best = k; }
        }

        return glm::vec3((float)DX[best], 0.0f, (float)DZ[best]);
    }

    // 两点之间在水平面上是否互相"看得见"（沿途不穿实心格，也不穿房间隔墙）。
    // 只用来做布点判断，精度够用即可：按 0.22 米步长采样，格子一换就查那条边。
    bool lineOfSight(float x0, float z0, float x1, float z1) const
    {
        float dx = x1 - x0, dz = z1 - z0;
        float len = std::sqrt(dx * dx + dz * dz);
        if (len < 1e-4f) return true;

        int steps = (int)(len / 0.22f) + 2;
        int pi = (int)std::floor(x0 / CELL_SIZE);
        int pj = (int)std::floor(z0 / CELL_SIZE);

        for (int k = 1; k <= steps; ++k)
        {
            float t = (float)k / (float)steps;
            int i = (int)std::floor((x0 + dx * t) / CELL_SIZE);
            int j = (int)std::floor((z0 + dz * t) / CELL_SIZE);
            if (i < 0 || j < 0 || i >= GRID_W || j >= GRID_H) return false;

            if (i != pi)                                   // 跨过一条竖着的边
            {
                int e = (i > pi) ? pi : i;
                if (edgeV[pj][e]) return false;
            }
            if (j != pj)                                   // 跨过一条横着的边
            {
                int e = (j > pj) ? pj : j;
                if (edgeH[e][i]) return false;
            }

            if (solid[j][i]) return false;
            pi = i;  pj = j;
        }
        return true;
    }

    // 地面高度（双线性；本工程每格在 z 向线性，与三角形插值一致）
    float GroundHeight(float x, float z) const
    {
        float fx = x / CELL_SIZE, fz = z / CELL_SIZE;
        int i = std::min(std::max((int)std::floor(fx), 0), GRID_W - 1);
        int j = std::min(std::max((int)std::floor(fz), 0), GRID_H - 1);
        float u = glm::clamp(fx - (float)i, 0.0f, 1.0f);
        float v = glm::clamp(fz - (float)j, 0.0f, 1.0f);

        float h00 = cornerH[j][i],     h10 = cornerH[j][i + 1];
        float h01 = cornerH[j + 1][i], h11 = cornerH[j + 1][i + 1];
        return glm::mix(glm::mix(h00, h10, u), glm::mix(h01, h11, u), v);
    }

    // 圆形玩家 vs 网格实心块
    bool Blocked(float x, float z, float radius) const
    {
        int i0 = (int)std::floor((x - radius) / CELL_SIZE);
        int i1 = (int)std::floor((x + radius) / CELL_SIZE);
        int j0 = (int)std::floor((z - radius) / CELL_SIZE);
        int j1 = (int)std::floor((z + radius) / CELL_SIZE);

        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                if (IsSolid(i, j)) return true;

        // 房间隔墙：玩家半径远小于格子边长，所以只要看"脚下这一格"的四条边。
        // 从哪一侧靠近都会被同一段判断拦住，两边都推不过去。
        int ci = (int)std::floor(x / CELL_SIZE);
        int cj = (int)std::floor(z / CELL_SIZE);
        if (ci >= 0 && cj >= 0 && ci < GRID_W && cj < GRID_H)
        {
            float xl = (float)ci * CELL_SIZE, xr = xl + CELL_SIZE;
            float zl = (float)cj * CELL_SIZE, zr = zl + CELL_SIZE;

            if (ci > 0        && edgeV[cj][ci - 1] && x - radius < xl) return true;
            if (ci < GRID_W-1 && edgeV[cj][ci]     && x + radius > xr) return true;
            if (cj > 0        && edgeH[cj - 1][ci] && z - radius < zl) return true;
            if (cj < GRID_H-1 && edgeH[cj][ci]     && z + radius > zr) return true;
        }

        // 家具：圆 vs 轴对齐矩形。先求矩形上离圆心最近的点，再比距离 ——
        // 四个角会被自然判成"斜着靠近"，不会出现方形外扩一圈的假墙。
        for (const auto& b : furniture)
        {
            float nx = glm::clamp(x, b.x0, b.x1);
            float nz = glm::clamp(z, b.z0, b.z1);
            float dx = x - nx, dz = z - nz;
            if (dx * dx + dz * dz < radius * radius) return true;
        }
        return false;
    }

    // 小地图迷雾：把玩家周围一定半径的格子标记为已探索
    void MarkExplored(float x, float z, float radiusCells)
    {
        int ci = (int)(x / CELL_SIZE);
        int cj = (int)(z / CELL_SIZE);
        int r = (int)std::ceil(radiusCells);

        for (int j = cj - r; j <= cj + r; ++j)
            for (int i = ci - r; i <= ci + r; ++i)
            {
                if (i < 0 || j < 0 || i >= GRID_W || j >= GRID_H) continue;
                float dx = (float)(i - ci), dz = (float)(j - cj);
                if (dx * dx + dz * dz <= radiusCells * radiusCells + 0.01f)
                    explored[j][i] = true;
            }
    }

    // 玩家是否站在某个房间里（margin 给一点点余量：站在门口也算"在里面"）
    bool InsideRoom(const Room& r, float x, float z, float margin = 0.0f) const
    {
        if (!r.exists) return false;
        return x > r.x0 - margin && x < r.x1 + margin
            && z > r.z0 - margin && z < r.z1 + margin;
    }

    bool InsideNursery(float x, float z, float margin = 0.0f) const
    {
        return InsideRoom(nurseryRoom, x, z, margin);
    }

    // 摇篮绕 y 轴转了多大角度。摆放规则在 main 里被用来画模型，这里被用来算碰撞盒，
    // 两处必须同一个值，所以统一由这个函数给出。
    float CradleYaw() const
    {
        if (!nurseryRoom.exists) return 0.0f;
        glm::vec3 dc((float)nurseryRoom.doorInside.x * CELL_SIZE + CELL_SIZE * 0.5f, 0.0f,
                     (float)nurseryRoom.doorInside.y * CELL_SIZE + CELL_SIZE * 0.5f);
        glm::vec3 v = nurseryRoom.center - dc;
        return (std::fabs(v.x) > std::fabs(v.z)) ? 1.5707963f : 0.0f;
    }

private:
    // 家具碰撞盒：给中心 + 半宽半深（米），存成世界坐标范围。
    // pad 是"往外多留一点"，因为家具不是数学上的方块，边角还有厚度和装饰。
    void addFurnitureBox(float cx, float cz, float hx, float hz, float pad = 0.02f)
    {
        furniture.push_back({ cx - hx - pad, cx + hx + pad, cz - hz - pad, cz + hz + pad });
    }

    // ---------------------------------------------------------------- 高度场
    static float grade(float z)
    {
        const float total = GRID_H * CELL_SIZE;      // 45
        const float z1 = total * 0.33f;              // 平地结束
        const float z2 = total * 0.51f;              // 上坡结束
        const float z3 = total * 0.71f;              // 高台结束
        const float z4 = total * 0.89f;              // 下坡结束
        const float up = 1.6f;
        const float low = 0.5f;

        if (z <= z1) return 0.0f;
        if (z <= z2) return up * (z - z1) / (z2 - z1);
        if (z <= z3) return up;
        if (z <= z4) return up + (low - up) * (z - z3) / (z4 - z3);
        return low;
    }

    void buildHeights()
    {
        for (int j = 0; j <= GRID_H; ++j)
            for (int i = 0; i <= GRID_W; ++i)
                cornerH[j][i] = grade((float)j * CELL_SIZE);
    }

    // ---------------------------------------------------------------- 迷宫
    void carve()
    {
        std::mt19937 rng(seed);

        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W; ++i)
                solid[j][i] = true;

        // 1) 迭代式 DFS：从 (1,1) 起，步长 2，天然保证全连通
        std::vector<glm::ivec2> stack;
        solid[1][1] = false;
        stack.push_back(glm::ivec2(1, 1));

        const int di[4] = { 2, -2, 0, 0 };
        const int dj[4] = { 0, 0, 2, -2 };
        int order[4] = { 0, 1, 2, 3 };

        while (!stack.empty())
        {
            glm::ivec2 c = stack.back();
            std::shuffle(order, order + 4, rng);

            bool moved = false;
            for (int k = 0; k < 4; ++k)
            {
                int ni = c.x + di[order[k]];
                int nj = c.y + dj[order[k]];
                if (ni <= 0 || nj <= 0 || ni >= GRID_W - 1 || nj >= GRID_H - 1) continue;
                if (!solid[nj][ni]) continue;

                solid[nj][ni] = false;                              // 打通目标格
                solid[(c.y + nj) / 2][(c.x + ni) / 2] = false;       // 打通中间的墙
                stack.push_back(glm::ivec2(ni, nj));
                moved = true;
                break;
            }
            if (!moved) stack.pop_back();
        }

        // 2) 打通部分内墙 → 环路（后室"走回原地"的错觉来源）
        int extra = 14;
        for (int n = 0; n < extra * 4 && extra > 0; ++n)
        {
            int i = 1 + (int)(rng() % (GRID_W - 2));
            int j = 1 + (int)(rng() % (GRID_H - 2));
            if (!solid[j][i]) continue;

            bool hOpen = !solid[j][i - 1] && !solid[j][i + 1];
            bool vOpen = !solid[j - 1][i] && !solid[j + 1][i];
            if (hOpen || vOpen) { solid[j][i] = false; --extra; }
        }

        // 3) 挖 2x2 小房间（不碰最外圈，否则会漏出场景）
        for (int n = 0; n < 3; ++n)
        {
            int i = 1 + (int)(rng() % (GRID_W - 4));
            int j = 1 + (int)(rng() % (GRID_H - 4));
            solid[j][i] = false; solid[j][i + 1] = false;
            solid[j + 1][i] = false; solid[j + 1][i + 1] = false;
        }
    }

    // ---------------------------------------------------------------- 灯具
    bool inSpecialRoomCell(int i, int j) const
    {
        for (const Room* rp : { &studyRoom, &nurseryRoom })
            if (rp->exists && i >= rp->i && i <= rp->i + 1 && j >= rp->j && j <= rp->j + 1)
                return true;
        return false;
    }

    // 房间里的墙用另一种材质：木饰面 / 褪色灰蓝。
    // 这不只是为了好看 —— 这个渲染器没有阴影贴图，点光源会穿墙照进来，
    // 靠"调暗灯"根本压不暗房间（灯暗了，远处走廊的光还是照在墙上）。
    // 真正有效的是让墙面本身少反光。深色墙面 + 一盏暗灯，房间才暗得下来。
    float wallMatAt(int i, int j) const
    {
        if (studyRoom.exists && i >= studyRoom.i && i <= studyRoom.i + 1
            && j >= studyRoom.j && j <= studyRoom.j + 1) return MAT_WALL_STUDY;

        if (nurseryRoom.exists && i >= nurseryRoom.i && i <= nurseryRoom.i + 1
            && j >= nurseryRoom.j && j <= nurseryRoom.j + 1) return MAT_WALL_NURSERY;

        return MAT_WALL;
    }

    void chooseLights()
    {
        std::vector<glm::ivec2> open;
        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W; ++i)
            {
                if (solid[j][i]) continue;

                // 两个特殊房间里不装走廊那种荧光灯板：房间的光只来自它自己那盏吊灯，
                // 否则"很昏暗、一闪一闪"和"正上方一盏灯"这两件事都不成立。
                if (inSpecialRoomCell(i, j)) continue;

                open.push_back(glm::ivec2(i, j));
            }

        if (open.empty()) return;

        std::mt19937 rng(seed ^ 0x9E3779B9u);
        std::shuffle(open.begin(), open.end(), rng);

        lightCells.clear();
        lightCells.push_back(open[0]);

        while ((int)lightCells.size() < MAX_LIGHTS)
        {
            int best = -1;
            float bestD = -1.0f;
            for (int k = 0; k < (int)open.size(); ++k)
            {
                float dmin = 1e9f;
                for (const auto& p : lightCells)
                {
                    float dx = (float)(open[k].x - p.x), dz = (float)(open[k].y - p.y);
                    dmin = std::min(dmin, dx * dx + dz * dz);
                }
                if (dmin > bestD) { bestD = dmin; best = k; }
            }
            if (best < 0 || bestD < 2.25f) break;
            lightCells.push_back(open[best]);
        }

        lights.clear();
        for (const auto& c : lightCells)
        {
            float xc = c.x * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = c.y * CELL_SIZE + CELL_SIZE * 0.5f;
            lights.push_back(glm::vec3(xc, GroundHeight(xc, zc) + WALL_HEIGHT - 0.10f, zc));
        }

        // 两个房间的吊灯追加在数组末尾。走廊灯的数量不固定（可能只有两三盏），
        // 所以 main 里必须用这两个下标去取，不能写死 6、7。
        if (studyRoom.exists)
        {
            studyLampIndex = (int)lights.size();
            lights.push_back(studyRoom.lampPos);
        }
        if (nurseryRoom.exists)
        {
            nurseryLampIndex = (int)lights.size();
            lights.push_back(nurseryRoom.lampPos);
        }
    }

    // ---------------------------------------------------------------- 出生点
    void chooseSpawn()
    {
        // 优先挑一个"有分支"的格子，避免一出生就贴在死胡同尽头
        glm::ivec2 best(1, 1);
        int bestScore = -1;

        for (int j = 1; j < GRID_H - 1; ++j)
            for (int i = 1; i < GRID_W - 1; ++i)
            {
                if (solid[j][i]) continue;

                int n = 0;
                if (!solid[j - 1][i]) ++n;
                if (!solid[j + 1][i]) ++n;
                if (!solid[j][i - 1]) ++n;
                if (!solid[j][i + 1]) ++n;

                if (n >= 3 && n > bestScore) { bestScore = n; best = glm::ivec2(i, j); }
            }

        spawnPoint = glm::vec3(
            best.x * CELL_SIZE + CELL_SIZE * 0.5f,
            0.0f,
            best.y * CELL_SIZE + CELL_SIZE * 0.5f);
        spawnPoint.y = GroundHeight(spawnPoint.x, spawnPoint.z);
    }

    // ---------------------------------------------------------------- 两个特殊房间
    // 为什么是 2x2 格：一格 3 米，2x2 = 6x6 米，刚好能塞下书架 + 桌子，
    // 或者一张摇篮 + 一盏吊灯，又不会大到"一眼看完，没有可藏的地方"。
    //
    // 选址条件：
    //   · 原本至少有两格是实心的（否则那本来就是一片空地，挖出来不像房间）
    //   · 外围至少有一个开口（不然挖完也进不去）
    //   · 开口越少越好 —— 开口太多就成了路口的加宽段
    //   · 离出生点 7 米以外 —— 一开局就撞见太廉价
    //
    // 关于地面：地形在 z 向是一道长坡，能同时满足"2x2 全平"的位置几乎不存在。
    // 所以选中之后不要求它天生是平的，而是把这间屋子的地板压平（见 setupRoom）：
    // 只动房间范围内的 9 个角点，相邻格自然变成一小段引道，整块地形依然连续。
    // 于是书架、桌椅、摇篮永远站在水平地面上。
    void carveRooms()
    {
        struct Cand { int i, j; int openings; float dist; };

        std::vector<Cand> cands;

        for (int j = 1; j + 2 < GRID_H - 1; ++j)
            for (int i = 1; i + 2 < GRID_W - 1; ++i)
            {
                int solidCount = 0;
                for (int dj = 0; dj < 2; ++dj)
                    for (int di = 0; di < 2; ++di)
                        if (solid[j + dj][i + di]) ++solidCount;
                if (solidCount < 2) continue;

                int openings = 0;
                for (int di = 0; di < 2; ++di)
                {
                    if (!solid[j - 1][i + di]) ++openings;
                    if (!solid[j + 2][i + di]) ++openings;
                }
                for (int dj = 0; dj < 2; ++dj)
                {
                    if (!solid[j + dj][i - 1]) ++openings;
                    if (!solid[j + dj][i + 2]) ++openings;
                }
                if (openings < 1) continue;

                float cx = (float)(i + 1) * CELL_SIZE;
                float cz = (float)(j + 1) * CELL_SIZE;
                float dx = cx - spawnPoint.x, dz = cz - spawnPoint.z;

                cands.push_back({ i, j, openings, std::sqrt(dx * dx + dz * dz) });
            }

        if (cands.empty()) return;

        // 先打乱（同分的区块随机取舍），再稳定排序：开口少的在前，同开口数按距离评分
        std::mt19937 rng(seed ^ 0x30A57Du);
        std::shuffle(cands.begin(), cands.end(), rng);

        auto scoreOf = [](const Cand& c, float wantD)
        {
            return 3.0f * (float)c.openings + 0.10f * std::fabs(c.dist - wantD);
        };

        // 书房：靠近 12 米，最好只有两个开口
        int pickStudy = -1;
        float bestScore = 1e9f;
        for (int k = 0; k < (int)cands.size(); ++k)
        {
            const Cand& c = cands[k];
            if (c.dist < 7.0f || c.dist > 26.0f) continue;
            float s = scoreOf(c, 12.0f);
            if (s < bestScore) { bestScore = s; pickStudy = k; }
        }
        if (pickStudy < 0) pickStudy = 0;

        setupRoom(studyRoom, cands[pickStudy].i, cands[pickStudy].j);
        setupStudyFurniture();

        // 婴儿房：离书房至少 3 格，离出生点再远一点（要先经过书房那一带）
        int pickNursery = -1;
        bestScore = 1e9f;
        for (int k = 0; k < (int)cands.size(); ++k)
        {
            if (k == pickStudy) continue;
            const Cand& c = cands[k];
            if (c.dist < 9.0f || c.dist > 32.0f) continue;

            int gap = std::abs(c.i - studyRoom.i) + std::abs(c.j - studyRoom.j);
            if (gap < 3) continue;

            float s = scoreOf(c, 17.0f) + 1.5f * (float)std::max(0, 7 - gap);
            if (s < bestScore) { bestScore = s; pickNursery = k; }
        }
        if (pickNursery < 0)                       // 兜底：只要不重叠就行
            for (int k = 0; k < (int)cands.size(); ++k)
            {
                if (k == pickStudy) continue;
                const Cand& c = cands[k];
                if (std::abs(c.i - studyRoom.i) + std::abs(c.j - studyRoom.j) < 3) continue;
                pickNursery = k;
                break;
            }

        if (pickNursery >= 0)
        {
            setupRoom(nurseryRoom, cands[pickNursery].i, cands[pickNursery].j);
            setupNurseryFurniture();
        }
    }

    // 用隔墙封住一个开口之后，迷宫还连不连通？
    // 房间是"挖出来的一块空地"，封门很容易顺手把某条支路封死在里面，
    // 所以在正式砌墙之前先走一遍 BFS：只要有任何一格走不到，这堵墙就不砌。
    bool allReachableFromSpawn() const
    {
        bool vis[GRID_H][GRID_W] = {};

        int si = (int)(spawnPoint.x / CELL_SIZE);
        int sj = (int)(spawnPoint.z / CELL_SIZE);
        if (si < 0 || sj < 0 || si >= GRID_W || sj >= GRID_H) return false;

        std::vector<glm::ivec2> q;
        q.push_back(glm::ivec2(si, sj));
        vis[sj][si] = true;

        for (size_t k = 0; k < q.size(); ++k)
        {
            int i = q[k].x, j = q[k].y;

            auto go = [&](int ni, int nj) {
                if (ni < 0 || nj < 0 || ni >= GRID_W || nj >= GRID_H) return;
                if (solid[nj][ni] || vis[nj][ni]) return;
                vis[nj][ni] = true;
                q.push_back(glm::ivec2(ni, nj));
            };

            if (i + 1 < GRID_W && !edgeV[j][i])         go(i + 1, j);
            if (i - 1 >= 0     && !edgeV[j][i - 1])     go(i - 1, j);
            if (j + 1 < GRID_H && !edgeH[j][i])         go(i, j + 1);
            if (j - 1 >= 0     && !edgeH[j - 1][i])     go(i, j - 1);
        }

        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W; ++i)
                if (!solid[j][i] && !vis[j][i]) return false;
        return true;
    }

    void setupRoom(Room& r, int i, int j)
    {
        r.exists = true;
        r.i = i;  r.j = j;
        r.x0 = (float)i * CELL_SIZE;  r.x1 = (float)(i + 2) * CELL_SIZE;
        r.z0 = (float)j * CELL_SIZE;  r.z1 = (float)(j + 2) * CELL_SIZE;

        for (int dj = 0; dj < 2; ++dj)
            for (int di = 0; di < 2; ++di)
                solid[j + dj][i + di] = false;

        // ---- 把房间地板压平 ----
        // 只改房间范围内（角点 i..i+2 / j..j+2）的 9 个角点，取房间中心的原地形高度。
        // 房间外的角点不动，于是相邻那一格就变成从走廊坡面接到房间平面的一小段引道 ——
        // 没有台阶、没有缝，整块地形还是连续的。
        float hRoom = grade(((float)j + 1.0f) * CELL_SIZE);
        for (int jj = j; jj <= j + 2; ++jj)
            for (int ii = i; ii <= i + 2; ++ii)
                cornerH[jj][ii] = hRoom;

        float cx = (r.x0 + r.x1) * 0.5f;
        float cz = (r.z0 + r.z1) * 0.5f;
        r.center = glm::vec3(cx, hRoom, cz);

        // 门：外围所有相邻的已开放格。挑离出生点最近的那个当"门" ——
        // 玩家最可能从那一侧进出，玩偶才会站在你真正要走的门口。
        struct Open { int oi, oj, ii, ij; float d; };
        std::vector<Open> opens;

        auto consider = [&](int oi, int oj, int ii, int ij)
        {
            if (solid[oj][oi]) return;
            float ox = (float)oi * CELL_SIZE + CELL_SIZE * 0.5f;
            float oz = (float)oj * CELL_SIZE + CELL_SIZE * 0.5f;
            float dx = ox - spawnPoint.x, dz = oz - spawnPoint.z;
            opens.push_back({ oi, oj, ii, ij, dx * dx + dz * dz });
        };

        for (int di = 0; di < 2; ++di)
        {
            consider(i + di, j - 1, i + di, j);
            consider(i + di, j + 2, i + di, j + 1);
        }
        for (int dj = 0; dj < 2; ++dj)
        {
            consider(i - 1, j + dj, i, j + dj);
            consider(i + 2, j + dj, i + 1, j + dj);
        }

        if (opens.empty()) return;

        int doorIdx = 0;
        for (int k = 1; k < (int)opens.size(); ++k)
            if (opens[k].d < opens[doorIdx].d) doorIdx = k;

        r.doorOutside = glm::ivec2(opens[doorIdx].oi, opens[doorIdx].oj);
        r.doorInside  = glm::ivec2(opens[doorIdx].ii, opens[doorIdx].ij);

        // ---- 把其余的开口封上 ----
        // 一个 6x6 的房间如果三面都敞着，它就只是"路口加宽了一段"。
        // 留下唯一那道门，房间才成立；门也是玩偶最后要站的地方。
        // 每砌一堵都先验一次连通性：真把迷宫切断了就立刻撤回。
        for (int k = 0; k < (int)opens.size(); ++k)
        {
            if (k == doorIdx) continue;
            const Open& o = opens[k];

            if (o.oi != o.ii)                       // 东西向的开口 → 竖一堵南北向的墙
            {
                int e = std::min(o.oi, o.ii);
                edgeV[o.oj][e] = true;
                if (!allReachableFromSpawn()) edgeV[o.oj][e] = false;
            }
            else                                     // 南北向的开口 → 竖一堵东西向的墙
            {
                int e = std::min(o.oj, o.ij);
                edgeH[e][o.oi] = true;
                if (!allReachableFromSpawn()) edgeH[e][o.oi] = false;
            }
        }
    }

    // 书桌与书架的位置在几何和出图机位里都要用，所以先算好存起来。
    void setupStudyFurniture()
    {
        Room& r = studyRoom;
        const int i = r.i, j = r.j;

        bool n[2] = { solid[j - 1][i], solid[j - 1][i + 1] };
        bool s[2] = { solid[j + 2][i], solid[j + 2][i + 1] };
        bool w[2] = { solid[j][i - 1],     solid[j + 1][i - 1] };
        bool e[2] = { solid[j][i + 2],     solid[j + 1][i + 2] };

        int cntN = (n[0] ? 1 : 0) + (n[1] ? 1 : 0);
        int cntS = (s[0] ? 1 : 0) + (s[1] ? 1 : 0);
        int cntW = (w[0] ? 1 : 0) + (w[1] ? 1 : 0);
        int cntE = (e[0] ? 1 : 0) + (e[1] ? 1 : 0);

        // 书架贴到最长的那面实墙上（不要挡住门）
        int bestCnt = cntN; int side = 0;
        if (cntS > bestCnt) { bestCnt = cntS; side = 1; }
        if (cntW > bestCnt) { bestCnt = cntW; side = 2; }
        if (cntE > bestCnt) { bestCnt = cntE; side = 3; }

        float along = 1.5f;        // 沿墙方向上的偏移（相对于该侧中点）
        if (side == 0)
        {
            r.shelfAlongX = true;
            r.shelfHalf = (cntN == 2) ? 1.15f : 0.72f;
            if (cntN == 1) along = n[0] ? -1.5f : 1.5f;
            r.shelfCenter = glm::vec3(r.x0 + 3.0f + along, 0.0f, r.z0 + 0.19f);
        }
        else if (side == 1)
        {
            r.shelfAlongX = true;
            r.shelfHalf = (cntS == 2) ? 1.15f : 0.72f;
            if (cntS == 1) along = s[0] ? -1.5f : 1.5f;
            r.shelfCenter = glm::vec3(r.x0 + 3.0f + along, 0.0f, r.z1 - 0.19f);
        }
        else if (side == 2)
        {
            r.shelfAlongX = false;
            r.shelfHalf = (cntW == 2) ? 1.15f : 0.72f;
            if (cntW == 1) along = w[0] ? -1.5f : 1.5f;
            r.shelfCenter = glm::vec3(r.x0 + 0.19f, 0.0f, r.z0 + 3.0f + along);
        }
        else
        {
            r.shelfAlongX = false;
            r.shelfHalf = (cntE == 2) ? 1.15f : 0.72f;
            if (cntE == 1) along = e[0] ? -1.5f : 1.5f;
            r.shelfCenter = glm::vec3(r.x1 - 0.19f, 0.0f, r.z0 + 3.0f + along);
        }
        r.shelfCenter.y = GroundHeight(r.shelfCenter.x, r.shelfCenter.z);

        // 桌子：从书架往房间中央退 1.25 米，正对着书架的中间
        glm::vec3 toCenter = r.center - r.shelfCenter;
        toCenter.y = 0.0f;
        if (glm::length(toCenter) < 1e-3f) toCenter = glm::vec3(0.0f, 0.0f, 1.0f);
        toCenter = glm::normalize(toCenter);

        glm::vec3 tp = r.shelfCenter + toCenter * 1.35f;
        tp.x = glm::clamp(tp.x, r.x0 + 1.0f, r.x1 - 1.0f);
        tp.z = glm::clamp(tp.z, r.z0 + 1.0f, r.z1 - 1.0f);
        tp.y = GroundHeight(tp.x, tp.z);
        r.tablePos = tp;

        // 那盏昏暗的灯泡就吊在桌子正上方
        r.lampPos = glm::vec3(tp.x, tp.y + 2.02f, tp.z);

        // ---- 碰撞盒 ----
        // 书架：沿墙那根轴是半宽 shelfHalf，进深 0.17（背板贴墙、书脊朝外）
        const bool ax = r.shelfAlongX;
        addFurnitureBox(r.shelfCenter.x, r.shelfCenter.z,
                        ax ? r.shelfHalf : 0.17f,
                        ax ? 0.17f : r.shelfHalf, 0.03f);
        // 桌子：桌面 1.20 x 0.68，四条腿都收在桌面投影里
        addFurnitureBox(tp.x, tp.z, ax ? 0.60f : 0.34f, ax ? 0.34f : 0.60f, 0.02f);
        // 凳子：顶面 0.37 x 0.37，偏移量与 buildStudy 里的 boxAt(0.02, ·, 0.78) 对齐
        glm::vec3 sp = tp + (ax ? glm::vec3(0.02f, 0.0f, 0.78f)
                                : glm::vec3(0.78f, 0.0f, 0.02f));
        addFurnitureBox(sp.x, sp.z, 0.185f, 0.185f, 0.02f);
    }

    void setupNurseryFurniture()
    {
        Room& r = nurseryRoom;

        // 摇篮放在房间正中偏一点，四面都留得下走道
        glm::vec3 c = r.center;
        c.y = GroundHeight(c.x, c.z);
        r.tablePos = c;

        // 吊灯必须"正上方"：同一个 x/z。灯挂得低一点（罩口离地约 1.95 米），
        // 在画面里才会明确地"落在摇篮的正上方"，而不是飘在房间中间。
        r.lampPos = glm::vec3(c.x, c.y + 1.95f, c.z);

        // ---- 守夜椅：贴着离门最远的那面墙，正对摇篮 ----
        // 位置和朝向存在 Room 里，建模和碰撞盒都读这一份，不会各算各的。
        glm::vec3 doorC((float)r.doorInside.x * CELL_SIZE + CELL_SIZE * 0.5f, 0.0f,
                        (float)r.doorInside.y * CELL_SIZE + CELL_SIZE * 0.5f);

        glm::vec3 away = c - doorC;
        away.y = 0.0f;
        if (glm::length(away) < 1e-3f) away = glm::vec3(1.0f, 0.0f, 0.0f);
        away = glm::normalize(away);

        // 门开在 2x2 房间的角格上，所以 away 几乎总是斜的（±0.71, ±0.71）。
        // 之前直接 center + away*1.95，落点离两面墙各 1.62 米 —— 一把椅子杵在房间正中的
        // 空地上。房间半宽 3 米，斜着走 1.95 米根本到不了墙。
        // 改成：按 away 的主轴选一面墙，把椅子贴上去，背朝墙、面朝摇篮。
        const float chairGap = 0.225f;      // 靠背外表面 + 0.02 缝隙 = 正好贴住墙面
        glm::vec3 ch = c;
        const bool farAlongX = (std::fabs(away.x) >= std::fabs(away.z));

        if (farAlongX)
        {
            ch.x = (away.x > 0.0f) ? (r.x1 - chairGap) : (r.x0 + chairGap);
            ch.z = r.center.z;                       // 摆正，不塞进墙角
            away  = glm::vec3(away.x > 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f);
        }
        else
        {
            ch.z = (away.z > 0.0f) ? (r.z1 - chairGap) : (r.z0 + chairGap);
            ch.x = r.center.x;
            away  = glm::vec3(0.0f, 0.0f, away.z > 0.0f ? 1.0f : -1.0f);
        }

        ch.y = GroundHeight(ch.x, ch.z);
        r.chairPos  = ch;
        r.chairAway = away;

        // ---- 碰撞盒 ----
        // 摇篮：本地半宽 0.545（长轴，含弧形摇杆）× 0.275（短轴），转 90° 就把两轴换过来
        const bool turn = (CradleYaw() > 0.5f);
        addFurnitureBox(c.x, c.z,
                        turn ? 0.275f : 0.545f,
                        turn ? 0.545f : 0.275f, 0.02f);
        // 椅子：坐面 0.39 x 0.39，靠背再往外探一点，用一个略大的方盒盖住
        addFurnitureBox(ch.x, ch.z, 0.20f, 0.20f, 0.02f);
    }

    // ---------------------------------------------------------------- 剪影位置
    void chooseSilhouette()
    {
        // 取"离出生点最远的走廊格"，保证它只在雾里若隐若现，永远走不到跟前
        float bestD = -1.0f;

        for (int j = 1; j < GRID_H - 1; ++j)
            for (int i = 1; i < GRID_W - 1; ++i)
            {
                if (solid[j][i]) continue;

                int n = 0;
                if (!solid[j - 1][i]) ++n;
                if (!solid[j + 1][i]) ++n;
                if (!solid[j][i - 1]) ++n;
                if (!solid[j][i + 1]) ++n;
                if (n > 2) continue;                      // 只要走廊，不要路口

                float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                float dx = xc - spawnPoint.x, dz = zc - spawnPoint.z;
                float d = dx * dx + dz * dz;

                if (d > bestD) { bestD = d; silhouetteCell = glm::ivec2(i, j); }
            }

        if (bestD < 100.0f) silhouetteCell = glm::ivec2(-1, -1);   // 太近就干脆不放
    }

    // ---------------------------------------------------------------- 直走廊
    // 选一条"人影可以来回走"的直线通道。
    // 首选条件苛刻一点，才能保证这件事不穿帮：
    //   · 走廊宽度只有一格（两侧都是墙，玩家不可能从侧面插进来）
    //   · 前后直通，连续至少 4 格（12 米），人影有地方跟着走
    // 但随机布局里不一定有这种完美的走廊，所以准备了逐级放宽的兜底，
    // 否则某些种子会完全没有人影。
    void chooseShades()
    {
        struct Seg { bool alongX; int line; int a, b; bool strict; };
        std::vector<Seg> strict, loose;

        // 一档：两侧都是墙的 1 格宽走廊
        for (int j = 1; j < GRID_H - 1; ++j)
        {
            int start = -1;
            for (int i = 1; i <= GRID_W - 1; ++i)
            {
                bool ok = (i <= GRID_W - 2) && !solid[j][i] && solid[j - 1][i] && solid[j + 1][i];
                if (ok) { if (start < 0) start = i; continue; }
                if (start >= 0)
                {
                    if (i - start >= 3) strict.push_back({ true, j, start, i - 1, true });
                    start = -1;
                }
            }
        }
        for (int i = 1; i < GRID_W - 1; ++i)
        {
            int start = -1;
            for (int j = 1; j <= GRID_H - 1; ++j)
            {
                bool ok = (j <= GRID_H - 2) && !solid[j][i] && solid[j][i - 1] && solid[j][i + 1];
                if (ok) { if (start < 0) start = j; continue; }
                if (start >= 0)
                {
                    if (j - start >= 3) strict.push_back({ false, i, start, j - 1, true });
                    start = -1;
                }
            }
        }

        // 二档：只要沿轴连续可走（可能在宽路口/房间里，但仍然是条直线）
        for (int j = 1; j < GRID_H - 1; ++j)
        {
            int start = -1;
            for (int i = 1; i <= GRID_W - 1; ++i)
            {
                bool ok = (i <= GRID_W - 2) && !solid[j][i];
                if (ok) { if (start < 0) start = i; continue; }
                if (start >= 0)
                {
                    if (i - start >= 4) loose.push_back({ true, j, start, i - 1, false });
                    start = -1;
                }
            }
        }
        for (int i = 1; i < GRID_W - 1; ++i)
        {
            int start = -1;
            for (int j = 1; j <= GRID_H - 1; ++j)
            {
                bool ok = (j <= GRID_H - 2) && !solid[j][i];
                if (ok) { if (start < 0) start = j; continue; }
                if (start >= 0)
                {
                    if (j - start >= 4) loose.push_back({ false, i, start, j - 1, false });
                    start = -1;
                }
            }
        }

        std::mt19937 rng(seed ^ 0x5ADE5u);
        std::shuffle(strict.begin(), strict.end(), rng);
        std::shuffle(loose.begin(), loose.end(), rng);

        // 打乱之后再按长度从长到短稳定排序：长走廊优先（人影有地方走），
        // 长度相同的保持随机顺序，所以不同种子选的还是不同的走廊。
        auto byLength = [](const Seg& x, const Seg& y) { return (x.b - x.a) > (y.b - y.a); };
        std::stable_sort(strict.begin(), strict.end(), byLength);
        std::stable_sort(loose.begin(),  loose.end(),  byLength);

        // 逐级放宽：先在"真正的走廊 + 合适距离"里挑，挑不到就一步步让步
        auto harvest = [&](const std::vector<Seg>& list, int wantCount, float dmin, float dmax)
        {
            for (const auto& sg : list)
            {
                if ((int)shadeCorridors.size() >= wantCount) break;

                float ax = (sg.alongX ? (float)sg.a : (float)sg.line) * CELL_SIZE + CELL_SIZE * 0.5f;
                float az = (sg.alongX ? (float)sg.line : (float)sg.a) * CELL_SIZE + CELL_SIZE * 0.5f;
                float dx = ax - spawnPoint.x, dz = az - spawnPoint.z;
                float d  = std::sqrt(dx * dx + dz * dz);
                if (d < dmin || d > dmax) continue;

                bool overlap = false;
                for (const auto& c : shadeCorridors)
                    if (c.alongX == sg.alongX && c.lineIndex == sg.line
                        && sg.a <= c.cellEnd && sg.b >= c.cellStart) overlap = true;
                if (overlap) continue;

                ShadeCorridor c;
                c.alongX    = sg.alongX;
                c.lineIndex = sg.line;
                c.cellStart = sg.a;
                c.cellEnd   = sg.b;
                c.center    = ((float)sg.line + 0.5f) * CELL_SIZE;
                c.t0        = ((float)sg.a + 0.5f) * CELL_SIZE;
                c.span      = (float)(sg.b - sg.a) * CELL_SIZE;

                shadeCorridors.push_back(c);
            }
        };

        harvest(strict, 2, 3.0f, 30.0f);                 // 理想：真走廊、走几步就能碰到
        if (shadeCorridors.empty()) harvest(strict, 2, 1.5f, 45.0f);
        if (shadeCorridors.empty()) harvest(loose,  2, 3.0f, 30.0f);
        if (shadeCorridors.empty()) harvest(loose,  2, 0.5f, 60.0f);
        if (shadeCorridors.empty()) harvest(strict, 2, 0.0f, 999.0f);
    }

    // ---------------------------------------------------------------- 几何
    struct MeshBuilder
    {
        std::vector<SceneVertex>& v;

        explicit MeshBuilder(std::vector<SceneVertex>& out) : v(out) {}

        void vert(const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv, float mat)
        {
            v.push_back({ p, n, uv, mat });
        }

        // 四边形：按 a-b-c-d 给角点，法线自动指向 nWanted（绕序随之修正）
        void quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
                  const glm::vec2& ua, const glm::vec2& ub, const glm::vec2& uc, const glm::vec2& ud,
                  const glm::vec3& nWanted, float mat)
        {
            glm::vec3 n = glm::cross(b - a, c - a);
            if (glm::length(n) < 1e-9f) return;
            n = glm::normalize(n);

            glm::vec3 A = a, B = b, C = c, D = d;
            glm::vec2 UA = ua, UB = ub, UC = uc, UD = ud;

            if (glm::dot(n, nWanted) < 0.0f)
            {
                std::swap(A, D); std::swap(B, C);
                std::swap(UA, UD); std::swap(UB, UC);
                n = -n;
            }

            vert(A, n, UA, mat); vert(B, n, UB, mat); vert(C, n, UC, mat);
            vert(A, n, UA, mat); vert(C, n, UC, mat); vert(D, n, UD, mat);
        }

        void wall(const glm::vec3& b0, const glm::vec3& b1, const glm::vec3& nWanted,
                  float mat = MAT_WALL)
        {
            glm::vec3 t0 = b0 + glm::vec3(0.0f, WALL_HEIGHT, 0.0f);
            glm::vec3 t1 = b1 + glm::vec3(0.0f, WALL_HEIGHT, 0.0f);
            float len = glm::length(glm::vec2(b1.x - b0.x, b1.z - b0.z));
            float u = len / CELL_SIZE;

            quad(b0, b1, t1, t0,
                 glm::vec2(0.0f, 0.0f), glm::vec2(u, 0.0f), glm::vec2(u, 1.0f), glm::vec2(0.0f, 1.0f),
                 nWanted, mat);
        }

        void box(const glm::vec3& c, const glm::vec3& e, float mat)
        {
            glm::vec3 p000(c.x - e.x, c.y - e.y, c.z - e.z), p100(c.x + e.x, c.y - e.y, c.z - e.z);
            glm::vec3 p110(c.x + e.x, c.y + e.y, c.z - e.z), p010(c.x - e.x, c.y + e.y, c.z - e.z);
            glm::vec3 p001(c.x - e.x, c.y - e.y, c.z + e.z), p101(c.x + e.x, c.y - e.y, c.z + e.z);
            glm::vec3 p111(c.x + e.x, c.y + e.y, c.z + e.z), p011(c.x - e.x, c.y + e.y, c.z + e.z);

            glm::vec2 t0(0.0f, 0.0f), t1(1.0f, 1.0f);
            quad(p000, p100, p110, p010, t0, t1, t1, t0, glm::vec3(0, 0, -1), mat);
            quad(p001, p101, p111, p011, t0, t1, t1, t0, glm::vec3(0, 0, 1), mat);
            quad(p000, p010, p011, p001, t0, t1, t1, t0, glm::vec3(-1, 0, 0), mat);
            quad(p100, p110, p111, p101, t0, t1, t1, t0, glm::vec3(1, 0, 0), mat);
            quad(p000, p100, p101, p001, t0, t1, t1, t0, glm::vec3(0, -1, 0), mat);
            quad(p010, p110, p111, p011, t0, t1, t1, t0, glm::vec3(0, 1, 0), mat);
        }

        // 竖直贴片（剪影用）：中心点 + 水平右向量 + 高度区间
        void panel(const glm::vec3& center, const glm::vec3& right, float halfW,
                   float y0, float y1, const glm::vec3& normal, float mat)
        {
            glm::vec3 p0 = center - right * halfW + glm::vec3(0.0f, y0, 0.0f);
            glm::vec3 p1 = center + right * halfW + glm::vec3(0.0f, y0, 0.0f);
            glm::vec3 p2 = center + right * halfW + glm::vec3(0.0f, y1, 0.0f);
            glm::vec3 p3 = center - right * halfW + glm::vec3(0.0f, y1, 0.0f);

            quad(p0, p1, p2, p3,
                 glm::vec2(0.0f, 0.0f), glm::vec2(1.0f, 0.0f), glm::vec2(1.0f, 1.0f), glm::vec2(0.0f, 1.0f),
                 normal, mat);
        }

        // 椭球（低面数 UV 球）：玩偶的躯干、脑袋、四肢全靠它拼。        // 顶点法线用椭球解析法线（(p-c)/r² 归一化）→ 曲面是光滑的，
        // 不会像 box 那样一面一块硬转折，远看才像"毛绒"而不是"积木"。
        void ellipsoid(const glm::vec3& c, const glm::vec3& r, float mat, int segU = 10, int segV = 6)
        {
            if (segU < 4) segU = 4;
            if (segV < 3) segV = 3;

            auto P = [&](int iu, int iv) {
                float u = 6.28318531f * (float)iu / (float)segU;
                float v = 3.14159265f * (float)iv / (float)segV;
                float sv = std::sin(v);
                return glm::vec3(c.x + r.x * sv * std::cos(u),
                                 c.y + r.y * std::cos(v),
                                 c.z + r.z * sv * std::sin(u));
            };
            auto N = [&](int iu, int iv) {
                glm::vec3 d = P(iu, iv) - c;
                glm::vec3 n(d.x / (r.x * r.x), d.y / (r.y * r.y), d.z / (r.z * r.z));
                float len = glm::length(n);
                return (len > 1e-8f) ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
            };
            auto T = [&](int iu, int iv) {
                return glm::vec2((float)iu / (float)segU, (float)iv / (float)segV);
            };

            // 三角形绕序：按"面法线是否与三个顶点外向法线的合方向一致"来自动翻正，
            // 免得手推 UV 球的行列方向推反，导致整个玩偶被背面剔除剔没。
            auto tri = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& d,
                           const glm::vec3& na, const glm::vec3& nb, const glm::vec3& nd,
                           const glm::vec2& ta, const glm::vec2& tb, const glm::vec2& td)
            {
                glm::vec3 f = glm::cross(b - a, d - a);
                if (glm::length(f) < 1e-10f) return;                       // 两极的退化三角形
                if (glm::dot(f, na + nb + nd) < 0.0f)
                {
                    vert(a, na, ta, mat); vert(d, nd, td, mat); vert(b, nb, tb, mat);
                }
                else
                {
                    vert(a, na, ta, mat); vert(b, nb, tb, mat); vert(d, nd, td, mat);
                }
            };

            for (int iv = 0; iv < segV; ++iv)
                for (int iu = 0; iu < segU; ++iu)
                {
                    tri(P(iu, iv),     P(iu + 1, iv),     P(iu + 1, iv + 1),
                        N(iu, iv),     N(iu + 1, iv),     N(iu + 1, iv + 1),
                        T(iu, iv),     T(iu + 1, iv),     T(iu + 1, iv + 1));

                    tri(P(iu, iv),     P(iu + 1, iv + 1), P(iu, iv + 1),
                        N(iu, iv),     N(iu + 1, iv + 1), N(iu, iv + 1),
                        T(iu, iv),     T(iu + 1, iv + 1), T(iu, iv + 1));
                }
        }

        // 圆台（灯罩）：底面半径 r0、顶面半径 r1，绕竖直轴。灯罩在里面也要看得见，
        // 所以 doubleSided = true 时两个方向各发一份 —— 否则从下方抬头看，
        // 看到的是灯罩内壁的背面，被背面剔除剔掉，灯罩就成了透明的。
        void frustumY(const glm::vec3& c, float y0, float y1, float r0, float r1,
                      float mat, int segU = 12, bool doubleSided = false)
        {
            if (segU < 3) segU = 3;
            for (int k = 0; k < segU; ++k)
            {
                float a0 = 6.28318531f * (float)k / (float)segU;
                float a1 = 6.28318531f * (float)(k + 1) / (float)segU;

                glm::vec3 b0(c.x + r0 * std::cos(a0), c.y + y0, c.z + r0 * std::sin(a0));
                glm::vec3 b1(c.x + r0 * std::cos(a1), c.y + y0, c.z + r0 * std::sin(a1));
                glm::vec3 t0(c.x + r1 * std::cos(a0), c.y + y1, c.z + r1 * std::sin(a0));
                glm::vec3 t1(c.x + r1 * std::cos(a1), c.y + y1, c.z + r1 * std::sin(a1));

                float am = (a0 + a1) * 0.5f;
                glm::vec3 n(std::cos(am), 0.30f, std::sin(am));
                n = glm::normalize(n);

                glm::vec2 u0(0.0f, 0.0f), u1(1.0f, 0.0f), u2(1.0f, 1.0f), u3(0.0f, 1.0f);
                quad(b0, b1, t1, t0, u0, u1, u2, u3, n, mat);
                if (doubleSided) quad(t0, t1, b1, b0, u3, u2, u1, u0, -n, mat);
            }
        }
    };

    // ---------------------------------------------------------------- 小猪玩偶
    // 局部坐标：脚底中心为原点，脑袋朝 +z。整只约 0.39 米高 —— 就是一只真实的
    // 毛绒玩具尺寸。它小，所以第一眼不会注意到；注意到的时候它已经换了位置。
    void buildPig(MeshBuilder& mb)
    {
        const glm::vec3 hindL(-0.060f, 0.050f, -0.050f), hindR(0.060f, 0.050f, -0.050f);
        const glm::vec3 foreL(-0.060f, 0.050f,  0.062f), foreR(0.060f, 0.050f,  0.062f);
        mb.ellipsoid(hindL, glm::vec3(0.029f, 0.050f, 0.029f), MAT_DOLL_BODY, 8, 5);
        mb.ellipsoid(hindR, glm::vec3(0.029f, 0.050f, 0.029f), MAT_DOLL_BODY, 8, 5);
        mb.ellipsoid(foreL, glm::vec3(0.029f, 0.050f, 0.029f), MAT_DOLL_BODY, 8, 5);
        mb.ellipsoid(foreR, glm::vec3(0.029f, 0.050f, 0.029f), MAT_DOLL_BODY, 8, 5);

        mb.ellipsoid(glm::vec3(0.0f, 0.158f, -0.010f), glm::vec3(0.108f, 0.100f, 0.128f), MAT_DOLL_BODY, 12, 7);
        mb.ellipsoid(glm::vec3(0.0f, 0.272f,  0.040f), glm::vec3(0.090f, 0.084f, 0.088f), MAT_DOLL_BODY, 12, 7);

        // 两只耳朵：贴在头顶两侧，略微外翻
        mb.ellipsoid(glm::vec3(-0.068f, 0.346f, 0.026f), glm::vec3(0.030f, 0.044f, 0.016f), MAT_DOLL_BODY, 8, 4);
        mb.ellipsoid(glm::vec3( 0.068f, 0.346f, 0.026f), glm::vec3(0.030f, 0.044f, 0.016f), MAT_DOLL_BODY, 8, 4);

        // 猪鼻 + 两个鼻孔
        mb.ellipsoid(glm::vec3(0.0f, 0.256f, 0.116f), glm::vec3(0.038f, 0.030f, 0.030f), MAT_DOLL_BODY, 9, 5);
        mb.ellipsoid(glm::vec3(-0.013f, 0.256f, 0.140f), glm::vec3(0.007f, 0.009f, 0.006f), MAT_DOLL_DARK, 6, 4);
        mb.ellipsoid(glm::vec3( 0.013f, 0.256f, 0.140f), glm::vec3(0.007f, 0.009f, 0.006f), MAT_DOLL_DARK, 6, 4);

        // 眼睛：两颗黑扣子，稍微凸出脸面
        mb.ellipsoid(glm::vec3(-0.042f, 0.298f, 0.108f), glm::vec3(0.011f, 0.012f, 0.010f), MAT_DOLL_DARK, 7, 4);
        mb.ellipsoid(glm::vec3( 0.042f, 0.298f, 0.108f), glm::vec3(0.011f, 0.012f, 0.010f), MAT_DOLL_DARK, 7, 4);

        // 尾巴：一个卷起来的小球
        mb.ellipsoid(glm::vec3(0.0f, 0.198f, -0.132f), glm::vec3(0.017f, 0.017f, 0.015f), MAT_DOLL_BODY, 6, 4);
    }

    // ---------------------------------------------------------------- 书房家具
    // 书架贴墙、桌子退到房间中间。书脊朝外，深浅不一地排成几列 ——
    // 远看就是"一整面书"，近看才发现有些位置是空的（被人抽走过）。
    void buildStudy(MeshBuilder& mb)
    {
        if (!studyRoom.exists) return;
        const Room& r = studyRoom;

        const bool ax = r.shelfAlongX;
        const glm::vec3 U = ax ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 V = ax ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);

        // V 原本指向墙外，这里统一翻成"从背板指向房间里面"
        glm::vec3 inward = r.center - r.shelfCenter;
        float sgn = (glm::dot(glm::vec3(inward.x, 0.0f, inward.z), V) >= 0.0f) ? 1.0f : -1.0f;

        auto boxUV = [&](float u, float y, float v, float hu, float hy, float hv, float mat)
        {
            glm::vec3 c = r.shelfCenter + U * u + V * (v * sgn);
            c.y = r.shelfCenter.y + y;
            glm::vec3 e = ax ? glm::vec3(hu, hy, hv) : glm::vec3(hv, hy, hu);
            mb.box(c, e, mat);
        };

        const float W = r.shelfHalf;
        const float D = 0.17f;

        // 背板、两侧板、顶板底板
        boxUV(0.0f, 1.00f, -D + 0.012f, W, 0.98f, 0.012f, MAT_WOOD_DARK);
        boxUV(-W,  1.00f, 0.0f, 0.014f, 0.98f, D, MAT_WOOD_DARK);
        boxUV( W,  1.00f, 0.0f, 0.014f, 0.98f, D, MAT_WOOD_DARK);
        boxUV(0.0f, 0.030f, 0.0f, W, 0.030f, D, MAT_WOOD);
        boxUV(0.0f, 1.985f, 0.0f, W, 0.020f, D, MAT_WOOD);

        // 三层隔板
        const float shelfY[3] = { 0.52f, 0.99f, 1.46f };
        for (int k = 0; k < 3; ++k)
            boxUV(0.0f, shelfY[k], 0.0f, W - 0.02f, 0.014f, D - 0.012f, MAT_WOOD);

        // 书：四排，宽窄高矮都不同，还会随机留空
        std::mt19937 rng(seed ^ 0x8006Bu);
        const float rows[4] = { 0.062f, 0.548f, 1.018f, 1.488f };

        for (int row = 0; row < 4; ++row)
        {
            float u = -W + 0.08f;
            while (u < W - 0.10f)
            {
                float bw = 0.028f + 0.017f * (float)(rng() % 100u) * 0.01f;
                float bh = 0.115f + 0.045f * (float)(rng() % 100u) * 0.01f;
                float bd = 0.095f + 0.030f * (float)(rng() % 100u) * 0.01f;

                if ((rng() % 100u) > 12u)
                {
                    int k = (int)(rng() % 3u);
                    float mat = (k == 0) ? MAT_BOOK_A : (k == 1 ? MAT_BOOK_B : MAT_BOOK_C);
                    boxUV(u + bw, rows[row] + bh, 0.012f, bw, bh, bd, mat);
                }
                u += bw * 2.0f + 0.011f;
            }
        }

        // ---- 桌子 ----
        const glm::vec3 tp = r.tablePos;
        auto boxAt = [&](float u, float y, float v, float hu, float hy, float hv, float mat)
        {
            glm::vec3 c = tp + U * u + V * v;
            c.y = tp.y + y;
            glm::vec3 e = ax ? glm::vec3(hu, hy, hv) : glm::vec3(hv, hy, hu);
            mb.box(c, e, mat);
        };

        boxAt(0.0f, 0.735f, 0.0f, 0.60f, 0.028f, 0.34f, MAT_WOOD);          // 桌面

        for (int su = -1; su <= 1; su += 2)
            for (int sv = -1; sv <= 1; sv += 2)
                boxAt(0.52f * su, 0.352f, 0.26f * sv, 0.026f, 0.355f, 0.026f, MAT_WOOD_DARK);

        // 桌上摊开的几张纸（薄板，别给厚度，否则会像一本书）
        for (int k = 0; k < 3; ++k)
            boxAt(-0.26f + 0.21f * (float)k, 0.769f, -0.05f + 0.09f * (float)(k & 1),
                  0.100f, 0.0022f, 0.145f, MAT_PAPER);

        // 地上掉了一本，摊开着
        boxAt(-0.86f, 0.014f, 0.30f, 0.115f, 0.014f, 0.155f, MAT_BOOK_A);

        // 一把歪着的凳子：桌上摊着纸，凳子还在，人不见了
        boxAt(0.02f, 0.445f, 0.78f, 0.185f, 0.022f, 0.185f, MAT_WOOD_DARK);
        for (int su = -1; su <= 1; su += 2)
            for (int sv = -1; sv <= 1; sv += 2)
                boxAt(0.02f + 0.145f * su, 0.210f, 0.78f + 0.145f * sv,
                      0.018f, 0.210f, 0.018f, MAT_WOOD_DARK);

        // ---- 吊灯 ----
        // 整间屋子唯一的光。线从天花板垂下来，罩子开口朝下，灯泡在罩口里面。
        const glm::vec3 lp = r.lampPos;
        float ceilY = tp.y + WALL_HEIGHT;

        mb.box(glm::vec3(lp.x, (lp.y + 0.13f + ceilY) * 0.5f, lp.z),
               glm::vec3(0.006f, (ceilY - lp.y - 0.13f) * 0.5f, 0.006f), MAT_SHADE);

        mb.frustumY(lp, 0.02f, 0.15f, 0.195f, 0.070f, MAT_SHADE, 12, true);
        mb.ellipsoid(glm::vec3(lp.x, lp.y - 0.020f, lp.z),
                     glm::vec3(0.046f, 0.046f, 0.046f), MAT_BULB_STUDY, 10, 6);
    }

    // ---------------------------------------------------------------- 婴儿房家具
    // 一张摇篮（单独成组，每帧慢慢摇）+ 正上方一盏吊灯 + 角落里一把朝向摇篮的椅子。
    // 椅子是给"守夜的人"准备的 —— 它空着，但摆得很正。
    void buildNursery(MeshBuilder& mb)
    {
        if (!nurseryRoom.exists) return;
        const Room& r = nurseryRoom;
        const glm::vec3 c = r.tablePos;

        // ---- 吊灯：正上方，与摇篮同一个 x/z ----
        const glm::vec3 lp = r.lampPos;
        float ceilY = c.y + WALL_HEIGHT;

        mb.box(glm::vec3(lp.x, (lp.y + 0.17f + ceilY) * 0.5f, lp.z),
               glm::vec3(0.006f, (ceilY - lp.y - 0.17f) * 0.5f, 0.006f), MAT_SHADE);

        mb.frustumY(lp, 0.03f, 0.18f, 0.235f, 0.080f, MAT_SHADE, 12, true);
        mb.ellipsoid(glm::vec3(lp.x, lp.y - 0.030f, lp.z),
                     glm::vec3(0.050f, 0.050f, 0.050f), MAT_BULB_NURSERY, 10, 6);

        // ---- 椅子：贴着离门最远的那面墙，正对摇篮 ----
        // 位置与朝向由 setupNurseryFurniture 统一给出（那边的碰撞盒读的是同一份数据）
        const glm::vec3 ch   = r.chairPos;
        const glm::vec3 away = r.chairAway;

        mb.box(glm::vec3(ch.x, ch.y + 0.405f, ch.z), glm::vec3(0.195f, 0.022f, 0.195f), MAT_CRADLE);

        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                mb.box(glm::vec3(ch.x + 0.155f * sx, ch.y + 0.20f, ch.z + 0.155f * sz),
                       glm::vec3(0.017f, 0.195f, 0.017f), MAT_CRADLE);

        bool backAlongX = std::fabs(away.x) > 0.5f;
        glm::vec3 backE = backAlongX ? glm::vec3(0.020f, 0.275f, 0.195f)
                                     : glm::vec3(0.195f, 0.275f, 0.020f);
        // 靠背在 away 一侧（away 现在指向椅子所贴的那面墙）：背贴墙、坐面朝摇篮。
        mb.box(glm::vec3(ch.x + away.x * 0.185f, ch.y + 0.705f, ch.z + away.z * 0.185f),
               backE, MAT_CRADLE);

        // ---- 地上散着的两块积木 ----
        // 这间屋子本来是有人在用的。积木被踢到墙边，说明那个"用"已经停了一阵子，
        // 但没有久到有人来收拾。它们不做任何事，只是让空间里少一点布景感。
        glm::vec3 rightV = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), away));
        glm::vec3 toyA = c + rightV * 1.05f + away * 0.55f;
        glm::vec3 toyB = toyA + rightV * 0.16f - away * 0.13f;

        toyA.y = GroundHeight(toyA.x, toyA.z);
        toyB.y = GroundHeight(toyB.x, toyB.z);

        mb.box(glm::vec3(toyA.x, toyA.y + 0.055f, toyA.z), glm::vec3(0.055f, 0.055f, 0.055f), MAT_BOOK_A);
        mb.box(glm::vec3(toyB.x, toyB.y + 0.045f, toyB.z), glm::vec3(0.045f, 0.045f, 0.045f), MAT_BOOK_B);
    }

    // ---------------------------------------------------------------- 摇篮
    // 局部坐标：原点在脚底中心，长轴沿 x，正面朝 +z。
    // 两侧各一条很扁的椭球当弧形摇杆，接地点在中间、两端翘起。
    void buildCradle(MeshBuilder& mb)
    {
        // 摇杆做短一点、厚一点：太长就成了两根伸出来的尖杆，
        // 长度只比床身稍长一点才像"弧形木条"，而不是滑雪板。
        mb.ellipsoid(glm::vec3(0.0f, 0.088f, -0.245f), glm::vec3(0.545f, 0.088f, 0.026f), MAT_CRADLE, 14, 5);
        mb.ellipsoid(glm::vec3(0.0f, 0.088f,  0.245f), glm::vec3(0.545f, 0.088f, 0.026f), MAT_CRADLE, 14, 5);

        mb.box(glm::vec3(0.0f, 0.400f, 0.0f), glm::vec3(0.500f, 0.022f, 0.255f), MAT_CRADLE);

        for (int sx = -1; sx <= 1; sx += 2)
            for (int sz = -1; sz <= 1; sz += 2)
                mb.box(glm::vec3(0.42f * sx, 0.255f, 0.20f * sz),
                       glm::vec3(0.024f, 0.150f, 0.024f), MAT_CRADLE);

        // 四周矮栏
        mb.box(glm::vec3(0.0f, 0.555f, -0.255f), glm::vec3(0.510f, 0.115f, 0.020f), MAT_CRADLE);
        mb.box(glm::vec3(0.0f, 0.555f,  0.255f), glm::vec3(0.510f, 0.115f, 0.020f), MAT_CRADLE);
        mb.box(glm::vec3(-0.510f, 0.555f, 0.0f), glm::vec3(0.020f, 0.115f, 0.255f), MAT_CRADLE);
        mb.box(glm::vec3( 0.510f, 0.555f, 0.0f), glm::vec3(0.020f, 0.115f, 0.255f), MAT_CRADLE);

        // 毯子与枕头
        mb.box(glm::vec3(0.02f, 0.452f, 0.0f), glm::vec3(0.440f, 0.032f, 0.215f), MAT_BLANKET);
        mb.box(glm::vec3(-0.330f, 0.492f, 0.0f), glm::vec3(0.100f, 0.040f, 0.155f), MAT_BLANKET);
    }

    // ---------------------------------------------------------------- 人形剪影
    // 一块块竖直贴片拼出来的人形，两面各画一份（背面剔除不会把它剔没）。
    // 静止人影和跟随人影共用这一份造型，只是给的位置不同。
    void buildFigureShape(MeshBuilder& mb, const glm::vec3& base, const glm::vec3& dir)
    {
        auto emit = [&](const glm::vec3& d)
        {
            glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0, 1, 0), d));

            // 各段故意互相重叠一点点（0.01~0.02 米），否则一块块贴片会看起来是
            // 几个悬空的方块，而不是一个站着的人。
            mb.panel(base, right, 0.22f, 0.72f, 1.52f, d, MAT_FIGURE);                     // 躯干
            mb.panel(base, right, 0.13f, 1.50f, 1.78f, d, MAT_FIGURE);                     // 头
            mb.panel(base + right * 0.255f, right, 0.055f, 0.94f, 1.46f, d, MAT_FIGURE);   // 右臂
            mb.panel(base - right * 0.255f, right, 0.055f, 0.94f, 1.46f, d, MAT_FIGURE);   // 左臂
            mb.panel(base + right * 0.100f, right, 0.075f, 0.00f, 0.75f, d, MAT_FIGURE);   // 右腿
            mb.panel(base - right * 0.100f, right, 0.075f, 0.00f, 0.75f, d, MAT_FIGURE);   // 左腿
        };

        emit(dir);
        emit(-dir);
    }

    void buildMesh()
    {
        vertices.clear();
        MeshBuilder mb(vertices);

        auto isLightCell = [&](int i, int j, int& index) {
            for (int k = 0; k < (int)lightCells.size(); ++k)
                if (lightCells[k].x == i && lightCells[k].y == j) { index = k; return true; }
            return false;
        };

        for (int j = 0; j < GRID_H; ++j)
        {
            for (int i = 0; i < GRID_W; ++i)
            {
                if (solid[j][i]) continue;

                float x0 = i * CELL_SIZE, x1 = x0 + CELL_SIZE;
                float z0 = j * CELL_SIZE, z1 = z0 + CELL_SIZE;
                float h00 = cornerH[j][i],     h10 = cornerH[j][i + 1];
                float h01 = cornerH[j + 1][i], h11 = cornerH[j + 1][i + 1];

                glm::vec3 p00(x0, h00, z0), p10(x1, h10, z0);
                glm::vec3 p11(x1, h11, z1), p01(x0, h01, z1);

                glm::vec2 t00(x0 / CELL_SIZE, z0 / CELL_SIZE), t10(x1 / CELL_SIZE, z0 / CELL_SIZE);
                glm::vec2 t11(x1 / CELL_SIZE, z1 / CELL_SIZE), t01(x0 / CELL_SIZE, z1 / CELL_SIZE);

                // 地面
                mb.quad(p00, p01, p11, p10, t00, t01, t11, t10, glm::vec3(0, 1, 0), MAT_FLOOR);

                // 天花板
                glm::vec3 c00 = p00 + glm::vec3(0, WALL_HEIGHT, 0), c10 = p10 + glm::vec3(0, WALL_HEIGHT, 0);
                glm::vec3 c11 = p11 + glm::vec3(0, WALL_HEIGHT, 0), c01 = p01 + glm::vec3(0, WALL_HEIGHT, 0);
                mb.quad(c00, c10, c11, c01, t00, t10, t11, t01, glm::vec3(0, -1, 0), MAT_CEILING);

                // 墙（只在与实心块相邻的边）
                float wm = wallMatAt(i, j);
                if (solid[j - 1][i]) mb.wall(p00, p10, glm::vec3(0, 0, 1), wm);
                if (solid[j + 1][i]) mb.wall(p01, p11, glm::vec3(0, 0, -1), wm);
                if (solid[j][i - 1]) mb.wall(p01, p00, glm::vec3(1, 0, 0), wm);
                if (solid[j][i + 1]) mb.wall(p10, p11, glm::vec3(-1, 0, 0), wm);

                // 灯具：外壳 + 发光板（发光板的材质号 = 3 + 灯序号，亮度跟着那盏灯闪）
                int li = -1;
                if (isLightCell(i, j, li))
                {
                    float xc = x0 + CELL_SIZE * 0.5f, zc = z0 + CELL_SIZE * 0.5f;
                    float hy = GroundHeight(xc, zc) + WALL_HEIGHT;

                    // 灯管长轴横跨走廊宽度：这样沿走廊走过去，看到的是发光面的正面
                    bool corridorAlongX = (!solid[j][i - 1] && !solid[j][i + 1]);

                    glm::vec3 eHouse = corridorAlongX ? glm::vec3(0.20f, 0.030f, 0.70f)
                                                      : glm::vec3(0.70f, 0.030f, 0.20f);
                    glm::vec3 ePanel = corridorAlongX ? glm::vec3(0.14f, 0.020f, 0.60f)
                                                      : glm::vec3(0.60f, 0.020f, 0.14f);

                    mb.box(glm::vec3(xc, hy - 0.050f, zc), eHouse, MAT_HOUSING);
                    mb.box(glm::vec3(xc, hy - 0.085f, zc), ePanel, MAT_PANEL_BASE + (float)li);
                }
            }
        }

        // =====================================================================
        //  房间隔墙：把房间多余的开口砌上，只留一道门
        //  迷宫里本来只有"整格实心"这一种墙，这里补的是"两个空格之间的墙"，
        //  所以正反两面都要各画一遍（背面剔除不会把玩家那一侧剔没）。
        // =====================================================================
        for (int j = 0; j < GRID_H; ++j)
            for (int i = 0; i < GRID_W - 1; ++i)
            {
                if (!edgeV[j][i]) continue;

                float x  = (float)(i + 1) * CELL_SIZE;
                float z0 = (float)j * CELL_SIZE;
                float z1 = z0 + CELL_SIZE;

                glm::vec3 a(x, GroundHeight(x, z0), z0);
                glm::vec3 b(x, GroundHeight(x, z1), z1);

                float m1 = wallMatAt(i, j), m2 = wallMatAt(i + 1, j);
                float pm = (m1 != MAT_WALL) ? m1 : m2;

                mb.wall(a, b, glm::vec3(-1.0f, 0.0f, 0.0f), pm);
                mb.wall(b, a, glm::vec3(1.0f, 0.0f, 0.0f), pm);
            }

        for (int j = 0; j < GRID_H - 1; ++j)
            for (int i = 0; i < GRID_W; ++i)
            {
                if (!edgeH[j][i]) continue;

                float z  = (float)(j + 1) * CELL_SIZE;
                float x0 = (float)i * CELL_SIZE;
                float x1 = x0 + CELL_SIZE;

                glm::vec3 a(x0, GroundHeight(x0, z), z);
                glm::vec3 b(x1, GroundHeight(x1, z), z);

                float m1 = wallMatAt(i, j), m2 = wallMatAt(i, j + 1);
                float pm = (m1 != MAT_WALL) ? m1 : m2;

                mb.wall(a, b, glm::vec3(0.0f, 0.0f, -1.0f), pm);
                mb.wall(b, a, glm::vec3(0.0f, 0.0f, 1.0f), pm);
            }

        // =====================================================================
        //  低恐元素 A：被人为封死的通道
        //  在走廊尽端的端墙上钉一块石膏板。它暗示"这条路本来能通，后来被堵上了"，
        //  而堵它的人已经不在了；板子比墙纸新、边缘有渗水痕，是"近期才发生"的证据。
        //  完全静止，不做任何动作，只是让空间本身带上"有人干预过"的痕迹。
        // =====================================================================
        {
            std::mt19937 rng(seed ^ 0xB0A4Du);

            std::vector<int> cand;
            for (int j = 1; j < GRID_H - 1; ++j)
                for (int i = 1; i < GRID_W - 1; ++i)
                {
                    if (solid[j][i]) continue;

                    int n = 0;
                    if (!solid[j - 1][i]) ++n;
                    if (!solid[j + 1][i]) ++n;
                    if (!solid[j][i - 1]) ++n;
                    if (!solid[j][i + 1]) ++n;
                    if (n != 1) continue;                       // 只要尽端

                    float h0 = GroundHeight(i * CELL_SIZE, j * CELL_SIZE);
                    float h1 = GroundHeight((i + 1) * CELL_SIZE, (j + 1) * CELL_SIZE);
                    if (std::fabs(h1 - h0) > 0.08f) continue;    // 坡道上的板会悬空，跳过

                    cand.push_back(j * GRID_W + i);
                }

            std::shuffle(cand.begin(), cand.end(), rng);
            boardCells.clear();

            for (int k = 0; k < (int)cand.size() && k < 2; ++k)  // 全场最多两处
            {
                int i = cand[k] % GRID_W, j = cand[k] / GRID_W;
                boardCells.push_back(glm::ivec2(i, j));
                float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                float gy = GroundHeight(xc, zc);

                // 开口在哪一侧，板就贴在对面的那面端墙上（法线朝房间内侧）
                glm::vec3 n(0.0f), right(0.0f);
                glm::vec3 pos(xc, gy, zc);

                if      (!solid[j][i - 1]) { n = glm::vec3(-1, 0, 0); right = glm::vec3(0, 0, 1); pos.x = (i + 1) * CELL_SIZE - 0.02f; }
                else if (!solid[j][i + 1]) { n = glm::vec3( 1, 0, 0); right = glm::vec3(0, 0, 1); pos.x = i * CELL_SIZE + 0.02f; }
                else if (!solid[j - 1][i]) { n = glm::vec3(0, 0, -1); right = glm::vec3(1, 0, 0); pos.z = (j + 1) * CELL_SIZE - 0.02f; }
                else                       { n = glm::vec3(0, 0,  1); right = glm::vec3(1, 0, 0); pos.z = j * CELL_SIZE + 0.02f; }

                mb.panel(pos, right, 0.52f, 0.03f, 2.06f, n, MAT_BOARD);
            }
        }

        // =====================================================================
        //  低恐元素 B：地毯上的人形压痕 + 拖痕
        //  一个人在这里躺过很久，才会留下这种轮廓。它什么都没做，
        //  只是证明"有人在这个位置待了足够长的时间"，以及"离开时不是自己走的"。
        //  做成贴地的薄片，抬高 7mm 避免和地面 z-fighting。
        // =====================================================================
        {
            std::mt19937 rng(seed ^ 0x57411Du);

            std::vector<int> cand;
            for (int j = 1; j < GRID_H - 1; ++j)
                for (int i = 1; i < GRID_W - 1; ++i)
                {
                    if (solid[j][i]) continue;

                    int n = 0;
                    if (!solid[j - 1][i]) ++n;
                    if (!solid[j + 1][i]) ++n;
                    if (!solid[j][i - 1]) ++n;
                    if (!solid[j][i + 1]) ++n;
                    if (n != 2) continue;                        // 走廊中段，不要在路口

                    float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                    float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                    float dx = xc - spawnPoint.x, dz = zc - spawnPoint.z;
                    float d2 = dx * dx + dz * dz;
                    if (d2 < 36.0f || d2 > 400.0f) continue;     // 6~20 米：走一段就会遇到

                    float h0 = GroundHeight(xc, zc);
                    float h1 = GroundHeight(xc, zc + CELL_SIZE);
                    if (std::fabs(h1 - h0) > 0.10f) continue;

                    cand.push_back(j * GRID_W + i);
                }

            if (!cand.empty())
            {
                std::shuffle(cand.begin(), cand.end(), rng);
                int i = cand[0] % GRID_W, j = cand[0] / GRID_W;
                stainCell = glm::ivec2(i, j);

                float cx = i * CELL_SIZE + CELL_SIZE * 0.5f;
                float cz = j * CELL_SIZE + CELL_SIZE * 0.5f;

                // 贴地薄片：四个角各自取地面高度，坡道上也不会翘边
                // lift 是离地高度：人形那层要压在浸痕之上，否则两层共面会互相打架
                auto patch = [&](float px, float pz, float hx, float hz, float mat, float lift) {
                    float x0 = px - hx, x1 = px + hx;
                    float z0 = pz - hz, z1 = pz + hz;

                    glm::vec3 a(x0, GroundHeight(x0, z0) + lift, z0);
                    glm::vec3 b(x1, GroundHeight(x1, z0) + lift, z0);
                    glm::vec3 c(x1, GroundHeight(x1, z1) + lift, z1);
                    glm::vec3 d(x0, GroundHeight(x0, z1) + lift, z1);

                    // UV 用 0..1：shader 靠它做"中间深、边缘渐隐"的软边，
                    // 否则每一块都是一个硬边的黑色矩形，看起来像贴了黑纸。
                    glm::vec2 u0(0.0f, 0.0f), u1(1.0f, 0.0f);
                    glm::vec2 u2(1.0f, 1.0f), u3(0.0f, 1.0f);

                    mb.quad(a, b, c, d, u0, u1, u2, u3, glm::vec3(0, 1, 0), mat);
                };

                // 人形轮廓：头朝 +z，身高约 1.85 米
                // 先把整块地毯浸暗：一大片不规则底子，人形压痕叠在它上面才不孤立
                patch(cx, cz, 0.85f, 1.35f, MAT_STAIN, 0.006f);

                // 人形轮廓：各段略微重叠，才能连成一个整体而不是几滩独立污渍
                patch(cx,          cz + 0.10f, 0.30f, 0.68f, MAT_TRACE, 0.011f);   // 躯干
                patch(cx,          cz + 0.88f, 0.20f, 0.20f, MAT_TRACE, 0.011f);   // 头
                patch(cx - 0.15f,  cz - 0.86f, 0.16f, 0.46f, MAT_TRACE, 0.011f);   // 左腿
                patch(cx + 0.15f,  cz - 0.86f, 0.16f, 0.46f, MAT_TRACE, 0.011f);   // 右腿
                patch(cx - 0.40f,  cz + 0.14f, 0.14f, 0.34f, MAT_TRACE, 0.011f);   // 左臂
                patch(cx + 0.39f,  cz + 0.08f, 0.13f, 0.30f, MAT_TRACE, 0.011f);   // 右臂

                // 拖痕：从脚那头往远处拖出去，暗示"离开时不是自己走的"
                float dragDir = (rng() & 1u) ? 1.0f : -1.0f;
                patch(cx + 0.05f * dragDir, cz - 1.55f, 0.34f, 0.42f, MAT_TRACE, 0.011f);
                patch(cx + 0.14f * dragDir, cz - 2.05f, 0.26f, 0.30f, MAT_TRACE, 0.011f);
                patch(cx + 0.22f * dragDir, cz - 2.40f, 0.18f, 0.20f, MAT_TRACE, 0.011f);
            }
        }

        // 人影剪影：面向出生点方向，站在走廊尽头；单独一组，靠近就不画
        figureVertices.clear();
        if (silhouetteCell.x >= 0)
        {
            float xc = silhouetteCell.x * CELL_SIZE + CELL_SIZE * 0.5f;
            float zc = silhouetteCell.y * CELL_SIZE + CELL_SIZE * 0.5f;
            float gy = GroundHeight(xc, zc);

            glm::vec3 center(xc, gy, zc);
            figureCenter = center;

            glm::vec3 dir = glm::vec3(spawnPoint.x - xc, 0.0f, spawnPoint.z - zc);
            if (glm::length(dir) < 1e-4f) dir = glm::vec3(0, 0, 1);
            dir = glm::normalize(dir);

            MeshBuilder fb(figureVertices);
            buildFigureShape(fb, center, dir);
        }

        // 跟随型人影的几何：原点在脚底中心、朝 +z，位置每帧由 main 用 model 矩阵摆放。
        // 与静止人影完全同一套造型 —— 因为它们本来就是"同一种东西"。
        shadeVertices.clear();
        if (!shadeCorridors.empty())
        {
            MeshBuilder sb(shadeVertices);
            buildFigureShape(sb, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        }

        // =====================================================================
        //  低恐元素 C：掉在地上的手机，屏幕还亮着
        //  它躺在走廊正中间，机身没有摔裂 —— 更像是被人放下、然后忘了拿。
        //  屏幕断断续续地亮，说明电还没耗完，说明刚才还有人在这儿；
        //  而这条走廊里已经没有别人了。屏幕本身是一盏很弱的冷色点光源
        //  （main.cpp 里作为第 7 个光源提交），会在地毯上留一小片蓝白的光。
        // =====================================================================
        {
            std::mt19937 rng(seed ^ 0x0F0E5Fu);

            // 手机必须"一开局就找得到"。原来是 4~14 米里随机挑一格 —— 经常落在
            // 玩家根本不会走的那条岔路上，等于这个道具不存在。改成从近到远取最近的一格。
            int   bestCell = -1;
            float bestD2   = 1e9f;

            auto scan = [&](float dmin, float dmax)
            {
                for (int j = 1; j < GRID_H - 1; ++j)
                    for (int i = 1; i < GRID_W - 1; ++i)
                    {
                        if (solid[j][i]) continue;
                        if (inSpecialRoomCell(i, j)) continue;
                        if (stainCell.x == i && stainCell.y == j) continue;

                        bool used = false;
                        for (const auto& c : boardCells)  if (c.x == i && c.y == j) used = true;
                        for (const auto& c : lightCells)  if (c.x == i && c.y == j) used = true;
                        if (used) continue;

                        float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                        float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                        float dx = xc - spawnPoint.x, dz = zc - spawnPoint.z;
                        float d2 = dx * dx + dz * dz;
                        if (d2 < dmin * dmin || d2 > dmax * dmax) continue;

                        // 坡太陡就不放了（45° 以上），缓坡上手机可以顺着坡躺下
                        float hx0 = GroundHeight(xc - 0.9f, zc), hx1 = GroundHeight(xc + 0.9f, zc);
                        float hz0 = GroundHeight(xc, zc - 0.9f), hz1 = GroundHeight(xc, zc + 0.9f);
                        if (std::fabs(hx1 - hx0) > 0.45f || std::fabs(hz1 - hz0) > 0.45f) continue;

                        // 必须"看得见"：从出生点拉一条直线，中途不能穿墙。
                        // 只按角度筛是不够的 —— 出生点斜前方 6 米的那格，中间往往隔着一堵墙，
                        // 手机就藏在拐角后面了。玩家开局扫一眼看不见，这个道具就等于没放。
                        if (!lineOfSight(spawnPoint.x, spawnPoint.z, xc, zc)) continue;

                        // 优先放在"开局朝向的正前方"：与 SpawnForward() 夹角 30° 以内按实际
                        // 距离算，其余方向按 2.2 倍距离罚分。不加这条，最近的格子往往在
                        // 侧后方 —— 你还得先转过身，等于又藏起来了。
                        glm::vec3 fwd = SpawnForward();
                        float inv = 1.0f / std::max(std::sqrt(d2), 1e-4f);
                        float cosAng = (dx * fwd.x + dz * fwd.z) * inv;
                        float score  = d2 * ((cosAng > 0.86f) ? 1.0f : 2.2f);
                        if (score < bestD2) { bestD2 = score; bestCell = j * GRID_W + i; }
                    }
            };

            // 距离范围：眼高 1.7 米、垂直视场 45°，平视时地面要到 4 米开外才进画面。
            // 放在 2~3 米就等于放在脚下，开局再怎么看也看不到 —— 所以从 6 米起，
            // 平视就能在画面下方看见地毯上那片冷白光，走近了才看清是部手机。
            scan(6.0f, 12.0f);
            if (bestCell < 0) scan(4.5f, 20.0f);

            if (bestCell >= 0)
            {
                int i = bestCell % GRID_W, j = bestCell / GRID_W;
                phoneCell = glm::ivec2(i, j);
                hasPhone  = true;

                float xc = i * CELL_SIZE + CELL_SIZE * 0.5f + ((float)(rng() % 120u) * 0.0016f - 0.096f);
                float zc = j * CELL_SIZE + CELL_SIZE * 0.5f + ((float)(rng() % 120u) * 0.0016f - 0.096f);
                float gy = GroundHeight(xc, zc);

                // 先在手机自己的坐标系里搭：机身平放在局部 y=0 的地面上，屏幕朝 +y
                std::vector<SceneVertex> tmp;
                MeshBuilder pm(tmp);

                pm.box(glm::vec3(0.0f, 0.0068f, 0.0f), glm::vec3(0.039f, 0.0068f, 0.076f), MAT_PHONE_CASE);

                // 屏幕：比机身小一圈，露出黑色的边框
                {
                    glm::vec3 a(-0.030f, 0.0140f, -0.064f);
                    glm::vec3 b( 0.030f, 0.0140f, -0.064f);
                    glm::vec3 c( 0.030f, 0.0140f,  0.064f);
                    glm::vec3 d(-0.030f, 0.0140f,  0.064f);
                    pm.quad(a, b, c, d,
                            glm::vec2(0.0f, 0.0f), glm::vec2(1.0f, 0.0f),
                            glm::vec2(1.0f, 1.0f), glm::vec2(0.0f, 1.0f),
                            glm::vec3(0.0f, 1.0f, 0.0f), MAT_PHONE_HIT);
                }

                // 被人踢过一脚：绕 y 转一个随机角度，再顺着地面坡度躺下，最后翘起一角。
                // 只做"绕 y 转"就贴到坡道上会陷进去或者翘起来，所以在世界 x 轴上再补一个坡度角。
                float hzA = GroundHeight(xc, zc - 0.9f), hzB = GroundHeight(xc, zc + 0.9f);
                float slopeX = std::atan2(hzB - hzA, 1.8f);

                glm::mat4 R = glm::rotate(glm::mat4(1.0f), -slopeX, glm::vec3(1, 0, 0));
                R = glm::rotate(R, (float)(rng() % 628u) * 0.01f, glm::vec3(0, 1, 0));
                R = glm::rotate(R, glm::radians(4.0f), glm::vec3(1, 0, 0));

                glm::vec3 base(xc, gy + 0.006f, zc);
                for (const auto& sv : tmp)
                {
                    glm::vec3 p  = glm::vec3(R * glm::vec4(sv.position, 1.0f)) + base;
                    glm::vec3 nn = glm::vec3(R * glm::vec4(sv.normal, 0.0f));
                    vertices.push_back({ p, nn, sv.uv, sv.material });
                }

                phonePos = base + glm::vec3(0.0f, 0.020f, 0.0f);
            }
        }

        // =====================================================================
        //  低恐元素 D：一只会自己走的小猪玩偶
        //  它不追人、不叫、不会突然出现在你面前；只是沿着走廊一格一格地挪，
        //  走几步停一下。当你转过拐角再回头，它已经不在原来的位置了。
        //  走近到 2.6 米内它会完全静止 —— 变成一只普通的、不会动的玩偶。
        // =====================================================================
        dollVertices.clear();
        {
            std::mt19937 rng(seed ^ 0x9C0FFEEu);

            std::vector<int> cand;
            for (int j = 1; j < GRID_H - 1; ++j)
                for (int i = 1; i < GRID_W - 1; ++i)
                {
                    if (solid[j][i]) continue;
                    if (inSpecialRoomCell(i, j)) continue;
                    if (phoneCell.x == i && phoneCell.y == j) continue;   // 别和手机踩在同一格

                    int n = 0;
                    if (!solid[j - 1][i]) ++n;
                    if (!solid[j + 1][i]) ++n;
                    if (!solid[j][i - 1]) ++n;
                    if (!solid[j][i + 1]) ++n;
                    if (n != 2) continue;                       // 走廊中段（有前后可走）

                    float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                    float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                    float dx = xc - spawnPoint.x, dz = zc - spawnPoint.z;
                    float d2 = dx * dx + dz * dz;
                    // 出生点 3~8 米内：一出门就能看见它，而不是要走十分钟才碰上一次
                    if (d2 < 9.0f || d2 > 64.0f) continue;

                    float h0 = GroundHeight(xc, zc);
                    float h1 = GroundHeight(xc, zc + CELL_SIZE);
                    if (std::fabs(h1 - h0) > 0.10f) continue;

                    cand.push_back(j * GRID_W + i);
                }

            if (cand.empty())                                   // 兜底：离出生点最近的空地
            {
                int bi = -1, bj = -1;
                float bd2 = 1e9f;
                for (int j = 1; j < GRID_H - 1; ++j)
                    for (int i = 1; i < GRID_W - 1; ++i)
                    {
                        if (solid[j][i] || inSpecialRoomCell(i, j)) continue;
                        if (phoneCell.x == i && phoneCell.y == j) continue;
                        float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                        float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                        float dx = xc - spawnPoint.x, dz = zc - spawnPoint.z;
                        float d2 = dx * dx + dz * dz;
                        if (d2 < 1.0f) continue;                     // 不要正好踩在出生点上
                        if (d2 < bd2) { bd2 = d2; bi = i; bj = j; }
                    }
                if (bi >= 0) cand.push_back(bj * GRID_W + bi);
            }

            if (!cand.empty())
            {
                std::shuffle(cand.begin(), cand.end(), rng);
                int i = cand[0] % GRID_W, j = cand[0] / GRID_W;
                dollCell = glm::ivec2(i, j);
                hasDoll  = true;

                float xc = i * CELL_SIZE + CELL_SIZE * 0.5f;
                float zc = j * CELL_SIZE + CELL_SIZE * 0.5f;
                dollStart = glm::vec3(xc, GroundHeight(xc, zc), zc);

                MeshBuilder db(dollVertices);
                buildPig(db);
            }
        }

        // =====================================================================
        //  两个特殊房间的家具
        //  它们和主体几何一起上传、一次画完；只有摇篮要单独一组，
        //  因为它每帧都要绕长轴慢慢摇（见 main.cpp 里的 cradleVao）。
        // =====================================================================
        buildStudy(mb);
        buildNursery(mb);

        cradleVertices.clear();
        if (nurseryRoom.exists)
        {
            MeshBuilder cb(cradleVertices);
            buildCradle(cb);
        }
    }
};

#endif
