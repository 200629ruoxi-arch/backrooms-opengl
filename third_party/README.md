# third_party

放入本目录的只有两样东西：**OpenGL 函数加载器**和**数学库**。它们都是开源头文件/静态库，不是引擎，也不是美术资源；工程里全部几何与纹理仍然由代码在运行时生成。

之所以随仓库一起提交，是为了让任何人 `clone` 之后不改任何一行配置就能直接编译——工程文件里的包含路径与库路径都指向本目录（`$(ProjectDir)third_party\...`），不再依赖本机的绝对路径。

| 组件 | 版本 | 用途 | 许可证 | 来源 |
|---|---|---|---|---|
| GLAD | 0.1.36（生成于 2025-06-26） | OpenGL 3.3 Core 函数指针加载 | MIT / CC0 | https://glad.dav1d.de/ ，配置 `profile=core  api=gl=3.3  language=c  loader=on` |
| GLFW | 3.4.0 | 窗口、输入、OpenGL 上下文 | zlib/libpng | https://www.glfw.org/ ，`glfw3.lib` 为 x64 静态库 |
| GLM | 0.9.8 | 向量/矩阵运算 | MIT（见 `LICENSE-glm.txt`） | https://github.com/g-truc/glm |

## 目录结构

```
third_party/
├── include/
│   ├── glad/glad.h          GLAD 头文件
│   ├── GLFW/glfw3.h         GLFW 头文件（含 glfw3native.h）
│   ├── KHR/khrplatform.h    GLAD 依赖的平台类型定义
│   └── glm/                 GLM 头文件（258 个文件）
├── lib/
│   └── glfw3.lib            GLFW 3.4.0 x64 静态库
└── LICENSE-glm.txt          GLM 的 MIT 许可证原文
```

## 说明

- `glad.c` 没有放在这里，而在工程根目录——它是需要参与编译的源文件，放在根目录与 `main.cpp` 并列更直观。
- 工程配置中，`AdditionalIncludeDirectories` 指向 `third_party\include`，`AdditionalLibraryDirectories` 指向 `third_party\lib`。若你要换用自己安装的 GLFW/GLM，只需改这两行，或用“项目属性 → C/C++ → 常规 → 附加包含目录”指向你自己的路径。
- `glfw3.lib` 是 64 位静态库。若要以 Win32（x86）配置编译，需要自行准备 32 位版本，否则链接会报机器类型不匹配。
