# 后室（The Backrooms）第一人称场景

纯 C++ + OpenGL 3.3 Core 从零生成的可漫游「后室」：随机迷宫、上下坡地形、两个特殊房间，以及若干低恐氛围事件。

**所有几何与纹理都在运行时由代码算出**，仓库内不含任何图片、模型、贴图或音频素材；四个着色器文件独立存放、运行时从磁盘读取编译。

![出生点](screenshots/scene_01.png)

---

## 特点

| 类别 | 内容 |
|---|---|
| 场景 | 15 × 15 格、每格 3 m 的迭代 DFS 迷宫，打通成环，含 ≥6 条走廊、多个转角与分支，全部连通；五段高度场（平地 → 上坡 1.6 m → 高台 → 下坡 → 低台） |
| 房间 | 2 个 6 × 6 m 的封闭房间：昏暗书房（书架、书桌、凳子）与婴儿房（缓摇的摇篮、正上方吊灯、守夜椅） |
| 光照 | 8 盏点光源（6 盏走廊荧光灯 + 2 盏房间吊灯）配距离衰减，另有手机屏幕作第 9 盏冷光；灯有独立相位呼吸、随机掉电，最远一盏设为「将坏」 |
| 雾 | Beer-Lambert 单次散射近似 + 三维噪声成团 + 四段浓淡周期包络，浓雾顶点时能见度骤降 |
| 交互 | 鼠标转头、WASD 移动、Shift 加速；圆 - AABB 分轴碰撞，墙体与全部家具均可阻挡 |
| HUD | 标题栏显示 FPS / 坐标 / 种子，右上角俯视小地图（未探索区域纯黑，含朝向三角） |
| 低恐 | 12 项，见说明文档第 5 节 |

## 截图

| | |
|---|---|
| ![走廊与荧光灯](screenshots/scene_02.png) | ![封死的走廊](screenshots/scene_04.png) |
| ![走廊深处的人影](screenshots/scene_10.png) | ![掉落的手机](screenshots/scene_09.png) |
| ![昏暗书房](screenshots/scene_11.png) | ![婴儿房](screenshots/scene_12.png) |

浓雾机位见 [`screenshots/fog_scene_*.png`](screenshots)，共 13 组常态与浓雾对照。

## 编译与运行

依赖只有 GLAD、GLFW、GLM，**已全部随仓库放入 `third_party/`**（3.3 MB，版本与许可证见 [`third_party/README.md`](third_party/README.md)）。工程文件里的包含目录与库目录都写成 `$(ProjectDir)` 相对路径，**clone 后无需安装任何库、无需修改任何配置**。

1. 用 Visual Studio 2022 打开 `Project1.vcxproj`
2. 配置选 `x64`，模式选 `Release`
3. 生成并运行

命令行方式（Developer Command Prompt）：

```
set INCLUDE=%CD%\third_party\include;%INCLUDE%
set LIB=%CD%\third_party\lib;%LIB%
cl /std:c++17 /EHsc /MD /O2 /utf-8 main.cpp glad.c /link glfw3.lib opengl32.lib user32.lib gdi32.lib shell32.lib
```

四个着色器必须与 exe 同目录（放在仓库根目录即可）。

### 运行参数

| 参数 | 作用 |
|---|---|
| 无参数 | 正常游玩，以系统时间作种子，每次布局都不同 |
| `--seed N` | 固定随机种子，复现某一套布局 |
| `--fog 0..1` | 锁定雾的浓淡（`1` 为最浓），便于对比截图 |
| `--sim-door` | 模拟「已进过婴儿房」，用于验证门口事件 |

### 操作

鼠标转头（俯仰 ±89°），`W` / `A` / `S` / `D` 移动，`Shift` 加速。

## 文档

完整的设计说明、实现细节、硬性指标对照表、12 项低恐设计意图与 13 个机位的截图索引，见：

- [`项目说明文档.md`](项目说明文档.md) —— **在线阅读请用这份**，内容与 Word 版逐字相同，插图在网页上直接显示
- [`项目说明文档.docx`](项目说明文档.docx) —— 打印/提交用，含封面与全部 14 张插图，6.2 MB

> GitHub 不会在线预览超过 1 MB 的文件，点开 `.docx` 只会看到 "we can't show files that are this big right now"。这是网页端的限制，文件本身完整。需要时点右上角的下载按钮存到本地再打开。

## 目录结构

```
main.cpp                 窗口、主循环、相机、碰撞、灯光装配、状态机、HUD、离屏截图
SceneGenerator.h         迷宫与房间生成、高度场、几何构建、程序化道具、碰撞查询
ProceduralTexture.h      四张程序化纹理（墙纸、地毯、天花板、灯管亮斑）
shader.vert / .frag      场景渲染：多盏点光、程序化材质、体积雾、暗角
hud.vert / .frag         HUD 与小地图
Shader.h / Camera.h      着色器编译与相机
third_party/             GLAD / GLFW / GLM
screenshots/             13 个机位的常态与浓雾截图
```
