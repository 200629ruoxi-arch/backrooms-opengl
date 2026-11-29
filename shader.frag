#version 330 core

in vec3  vWorldPos;
in vec3  vNormal;
in vec2  vUV;
in float vMaterial;

out vec4 FragColor;

uniform vec3  viewPos;
uniform int   lightCount;
uniform vec3  lightPos[12];     // 走廊荧光灯 + 两个房间的吊灯 + 手机屏幕
uniform vec3  lightColor[12];   // 已经乘上该灯当前的闪烁强度
uniform vec3  fogColor;
uniform float fogDensity;       // 基准密度（米^-1）
uniform float fogTime;          // 秒，雾自己也在缓慢流动
uniform float fogSurge;         // 0..1 浓雾包络，由 CPU 的四段周期给出
uniform float screenGlow;       // 手机屏幕当前亮度（0..1.2），CPU 低通后提交
uniform vec3  phonePos;         // 手机屏幕的世界坐标（没有手机时被挪到很远，光斑自然为 0）
uniform float studyBulbGlow;    // 书房灯泡当前亮度（0..1）
uniform float nurseryBulbGlow;  // 婴儿房灯泡当前亮度（0..1）
uniform float shadeFlick;       // 人影的"信号强度" 0.72..1：压暗时向雾色淡出
uniform float shadeGlitch;      // 0..1：行撕裂强度，1 = 一半以上的扫描带被丢掉
uniform vec2  resolution;

uniform sampler2D texWall;
uniform sampler2D texFloor;
uniform sampler2D texCeiling;
uniform sampler2D texPanel;

// 材质编号约定（与 SceneGenerator.h 保持一致）
// 0 墙纸 / 1 地毯 / 2 天花板 / 3..8 第 i 盏灯的发光板 / 9 灯具外壳 / 10 人影剪影
// 11 封堵的石膏板 / 12 浸痕 / 13 人形压痕
// 14 手机机身 / 15 手机屏幕 / 16 玩偶绒毛 / 17 玩偶眼睛与鼻孔 / 18 玩偶接触阴影
// 20 木料 / 21 暗木料 / 22~24 三种书脊 / 25 纸 / 26 摇篮木料 / 27 毯子
// 28 灯罩 / 29 书房灯泡（自发光）/ 30 婴儿房灯泡（自发光）

// ---------------------------------------------------------------- 三维值噪声
float hash13(vec3 p)
{
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

// 8 个角点取值 + smoothstep 三线性插值。比 2D 噪声多一个维度，
// 这样雾在不同高度上也能不一样，不至于变成一张贴在天上的平面图案。
float vnoise(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);

    float n000 = hash13(i + vec3(0.0, 0.0, 0.0));
    float n100 = hash13(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash13(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash13(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash13(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash13(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash13(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash13(i + vec3(1.0, 1.0, 1.0));

    float nx00 = mix(n000, n100, f.x), nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x), nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

// 地面痕迹的软边遮罩：UV 是 0..1，越靠中心越实，边缘用噪声打毛
float stainMask(vec2 uv, vec3 wp)
{
    float r = length(uv - vec2(0.5)) * 2.0;

    // 用两条低频正弦代替 3D 噪声：低头看地面时这类像素会占满全屏，
    // 每个像素跑 8 次 hash 会让帧率掉到 25。正弦的代价几乎为零，效果一样是"边缘不整齐"。
    float n = 0.5 + 0.28 * sin(wp.x * 2.9 + wp.z * 1.7) + 0.22 * sin(wp.z * 4.3 - wp.x * 2.1);

    // 软边只留在最外侧 12%：块与块重叠的地方才能连成一片，而不是各自一圈亮边
    return 1.0 - smoothstep(0.86, 1.04, r + (n - 0.5) * 0.30);
}

// 某一点空气的浑浊度。倍率 0.35~1.95：看得见"一团一团的雾"而不是均匀发灰。
// 频率 0.06 ≈ 16 米一团，正好一个走廊段的尺度。
float fogField(vec3 wp)
{
    float big = vnoise(vec3(wp.x * 0.060, wp.y * 0.25, wp.z * 0.060 + fogTime * 0.030));
    return 0.35 + 1.60 * big;
}

void main()
{
    vec3 N = normalize(vNormal);

    // 三种纹理都采样一次：避免非一致控制流里调用 texture()
    vec3 sWall  = texture(texWall,    vUV).rgb;
    vec3 sFloor = texture(texFloor,   vUV).rgb;
    vec3 sCeil  = texture(texCeiling, vUV).rgb;

    // ---- 材质 → 反照率 + 环境项系数 ----
    vec3  albedo   = sWall;
    float ambientK = 0.075;      // 默认压得很低，让"暗处真的暗"
    bool  isCeil   = false;

    if (vMaterial > 0.5 && vMaterial < 1.5)
        albedo = sFloor;
    else if (vMaterial > 1.5 && vMaterial < 2.5)
    {
        albedo = sCeil;
        isCeil = true;
        ambientK = 0.50;         // 天花板靠反射光，需要比墙更高的基底
    }
    else if (vMaterial > 8.5 && vMaterial < 9.5)
        albedo = vec3(0.36);                                              // 灯具外壳
    else if (vMaterial > 10.5 && vMaterial < 11.5)
        albedo = sWall * 1.45 + vec3(0.045);                              // 封板：更新更白
    else if (vMaterial > 11.5 && vMaterial < 13.5)
    {
        // 地面痕迹：中间最深、边缘渐隐，再用低频噪声把边缘打毛 —— 像"被压塌/浸透"，
        // 而不是一块规格整齐的深色矩形。UV 由 SceneGenerator 的 patch 提供为 0..1。
        // 12 = 大片浸痕（浅），13 = 压在它上面的人形轮廓与拖痕（深）。
        float mask = stainMask(vUV, vWorldPos);
        float k    = (vMaterial > 12.5) ? 0.38 : 0.70;
        albedo = mix(sFloor, sFloor * k, mask);
    }
    else if (vMaterial > 13.5 && vMaterial < 14.5)
    {
        // 手机机身：黑色玻璃后盖，几乎不反光；环境项给一点点，
        // 否则在暗处就是一块纯黑的斑，看不出形状
        albedo   = vec3(0.055, 0.058, 0.068);
        ambientK = 0.16;
    }
    else if (vMaterial > 16.5 && vMaterial < 17.5)
    {
        // 玩偶的眼睛与鼻孔：深褐色，比绒毛暗得多，但留一点底光才能看出是两颗扣子
        albedo   = vec3(0.085, 0.055, 0.050);
        ambientK = 0.12;
    }
    else if (vMaterial > 17.5 && vMaterial < 18.5)
    {
        // 玩偶脚下的接触阴影：UV 0..1 的方形贴片，用径向遮罩压成一块软黑斑。
        // 它只是"把这一小块的反照率压暗"，所以灯照上去依然是暗的 —— 这就是接地感。
        // 没有它，玩偶看起来像浮在地毯上方十厘米处。
        float r = length(vUV - vec2(0.5)) * 2.0;
        float m = 1.0 - smoothstep(0.18, 1.00, r);
        albedo   = sFloor * mix(1.0, 0.26, m);
        ambientK = 0.075;
    }
    else if (vMaterial > 15.5 && vMaterial < 16.5)
    {
        // 玩偶绒毛：脏掉的粉色。绒毛会散射，所以环境项比墙面高一点，
        // 这样它在走廊尽头、灯照不到的地方也不会完全黑掉 —— 只是"隐约有块粉色的东西"
        albedo   = vec3(0.74, 0.44, 0.48);
        ambientK = 0.24;
    }
    // ---- 书房：木料与书 ----
    else if (vMaterial > 19.5 && vMaterial < 20.5)
    {
        albedo   = vec3(0.295, 0.198, 0.125);   // 上过油的老木
        ambientK = 0.10;
    }
    else if (vMaterial > 20.5 && vMaterial < 21.5)
    {
        albedo   = vec3(0.165, 0.112, 0.072);   // 背板、桌腿：更暗
        ambientK = 0.09;
    }
    else if (vMaterial > 21.5 && vMaterial < 22.5) albedo = vec3(0.300, 0.105, 0.095);
    else if (vMaterial > 22.5 && vMaterial < 23.5) albedo = vec3(0.165, 0.205, 0.155);
    else if (vMaterial > 23.5 && vMaterial < 24.5) albedo = vec3(0.350, 0.275, 0.140);
    else if (vMaterial > 24.5 && vMaterial < 25.5)
    {
        albedo   = vec3(0.620, 0.590, 0.530);   // 纸
        ambientK = 0.12;
    }
    // ---- 婴儿房 ----
    else if (vMaterial > 25.5 && vMaterial < 26.5)
    {
        albedo   = vec3(0.430, 0.305, 0.200);   // 摇篮：浅一些、漆面还亮
        ambientK = 0.11;
    }
    else if (vMaterial > 26.5 && vMaterial < 27.5)
    {
        albedo   = vec3(0.470, 0.445, 0.400);   // 旧毯子
        ambientK = 0.13;
    }
    else if (vMaterial > 27.5 && vMaterial < 28.5)
    {
        albedo   = vec3(0.190, 0.180, 0.165);   // 灯罩外壁：搪瓷，反光弱
        ambientK = 0.14;
    }
    // ---- 房间墙面 ----
    // 这个渲染器没有阴影贴图，点光源会穿墙照进来，所以"把灯调暗"压不暗一个房间 ——
    // 远处走廊的光照样打在墙上。真正有效的是让墙本身少反光。
    else if (vMaterial > 30.5 && vMaterial < 31.5)
    {
        albedo   = sWall * vec3(0.34, 0.255, 0.185);   // 书房：深褐色木饰面
        ambientK = 0.05;
    }
    else if (vMaterial > 31.5 && vMaterial < 32.5)
    {
        albedo   = sWall * vec3(0.30, 0.345, 0.375);   // 婴儿房：褪色的灰蓝
        ambientK = 0.05;
    }

    vec3 col = vec3(0.0);

    if (vMaterial > 2.5 && vMaterial < 8.5)
    {
        // 发光板：亮度直接取"这一盏灯"的当前强度 → 灯闪的时候亮斑跟着闪
        int idx = int(vMaterial - 2.5);
        col = texture(texPanel, vUV).rgb * lightColor[idx] * 0.80 + vec3(0.05);
    }
    else if (vMaterial > 9.5 && vMaterial < 10.5)
    {
        // 人影：不是一个实体，是一段还没断干净的信号。
        // 三件事叠在一起才有"信号"的质感，缺一件就只是个黑影：
        //   行撕裂 —— 把高度切成 46 条扫描带，glitch 期间随机丢掉几条，像老录像带跳帧；
        //             只丢一部分，所以它不会整块消失（整块消失就成了频闪，既刺眼又像 bug）
        //   扫描线 —— 一条很淡的亮带缓慢上移，正常状态下几乎看不出来
        //   对比度 —— shadeFlick 压暗时，它向雾色淡出，"黑"变浅，读作投影机信号弱，
        //             而不是"有人拿手电去照它"
        float band = floor(vWorldPos.y * 46.0);
        float rnd  = fract(sin(band * 12.9898 + floor(fogTime * 13.0) * 78.233) * 43758.5453);
        if (rnd < shadeGlitch * 0.30) discard;   // 最多丢掉三成扫描带，整块消失就成频闪了

        float scan = 0.5 + 0.5 * sin(vWorldPos.y * 52.0 - fogTime * 6.0);
        vec3  dark = vec3(0.012);
        vec3  pale = fogColor * 0.90;          // "信号弱"时露出来的底色，不要纯亮灰

        // 注意别把它写成 mix(pale, dark, shadeFlick)：那样 shadeFlick 只掉到 0.87，
        // 颜色却已经是原来的三倍亮，看上去就是一条条白杠，不是"信号不稳"。
        // 强度必须是"从黑往雾色走的最多 10%"，才是轻微的浮起。
        float wash = (1.0 - shadeFlick) * 0.55;
        col = mix(dark, pale, wash) * (0.95 + 0.05 * scan);
    }
    else if (vMaterial > 14.5 && vMaterial < 15.5)
    {
        // 手机屏幕：自发光，不走光照循环。
        // 中间一块更亮的圆斑当作锁屏壁纸的主体，再叠一层细横纹当屏幕的像素扫描线。
        // 亮度完全由 screenGlow 决定 —— CPU 侧已经做过低通，所以它是"呼吸 + 偶尔暗一下"，
        // 不会出现每帧硬切的爆闪（那种闪法既刺眼，也读作程序 bug）。
        vec2  uv2 = vUV;
        float blot = 1.0 - smoothstep(0.12, 0.62, length(uv2 - vec2(0.50, 0.58)));
        float scan = 0.5 + 0.5 * sin(uv2.y * 44.0);
        vec3  tint = vec3(0.62, 0.80, 1.00);

        col = (tint * (0.26 + 0.90 * blot + 0.05 * scan) + vec3(0.015)) * screenGlow;
    }
    else if (vMaterial > 28.5 && vMaterial < 29.5)
    {
        // 书房灯泡：整个房间唯一的光，而且它非常不稳。
        // 亮度直接取 CPU 那盏灯的实际值 —— 灯暗下去，灯泡本身也跟着暗，
        // 而不是"灯泡还亮着但房间黑了"这种穿帮。
        col = vec3(1.00, 0.84, 0.58) * (0.20 + 1.60 * studyBulbGlow);
    }
    else if (vMaterial > 29.5 && vMaterial < 30.5)
    {
        // 婴儿房灯泡：暖白，比书房的稳，只是很慢地呼吸
        col = vec3(1.00, 0.90, 0.74) * (0.20 + 1.55 * nurseryBulbGlow);
    }
    else
    {
        col = albedo * ambientK;

        for (int i = 0; i < 12; ++i)
        {
            if (i >= lightCount) break;

            vec3  d    = lightPos[i] - vWorldPos;
            float dist = length(d);

            if (isCeil)
            {
                // 天花板法线朝下，而灯管就贴在它下方 8.5 厘米 —— 方向光必然算出 0，
                // 所以之前整片天花板是黑的。真实亮度来自灯罩边缘漏光与墙面反射，
                // 用"纯距离项"代替方向项，灯正下方最亮，往外衰减。
                col += albedo * lightColor[i] * (0.060 / (1.0 + 0.50 * dist * dist));
            }
            else
            {
                vec3  L   = d / max(dist, 1e-4);
                float att = 1.0 / (0.90 + 0.10 * dist + 0.018 * dist * dist);
                col += albedo * lightColor[i] * (max(dot(N, L), 0.0) * att);
            }
        }

        // 手机屏幕在地毯上留的一小片冷光。
        // 手机是平放的，光源离地只有两厘米，点光的 N·L 对地面几乎是零 ——
        // 无论怎么调亮度都算不出光斑。所以单独补一个"只对朝上的面生效"的距离项，
        // 半径很小、很淡，但足够让那块地毯明显偏冷，也足够让人在走廊尽头看到"地上有一点蓝"。
        float dxz  = length(vec2(vWorldPos.x - phonePos.x, vWorldPos.z - phonePos.z));
        float pool = 1.0 / (1.0 + 3.2 * dxz * dxz);
        col += albedo * vec3(0.40, 0.58, 1.00) * (pool * max(N.y, 0.0) * screenGlow * 3.0);
    }

    // 色调映射：近处强光不再炸成纯白，暗部基本保持不变（1 - e^-x）
    col = vec3(1.0) - exp(-col * 1.10);

    // ---------------------------------------------------------------- 体积雾
    float dist = length(vWorldPos - viewPos);

    // 沿视线取两个点估"这一整段空气的平均浑浊度"。
    // 只用一个全场常数就是"整体发灰"；取两点后，走近一团雾时它会先变浓再变淡。
    vec3 pMid = mix(viewPos, vWorldPos, 0.45);
    float field = fogField(pMid) * 0.45 + fogField(vWorldPos) * 0.55;

    // Beer-Lambert：密度乘距离再取 1-e^-，这才是"沿路径累积"的线性雾。
    // 之前的 exp(-(density*d)^2) 在 20 米内几乎为 0，所以肉眼看不到雾。
    float dens = fogDensity * field * (0.55 + 1.65 * fogSurge);
    float fog  = 1.0 - exp(-dens * dist);

    // 雾本身也被灯点亮：灯附近是一团发亮的浮尘，远离灯才是一片暗灰褐。
    // 这一项让远处的灯变成雾里的光晕，走廊尽头才有"看不见但知道有光"的层次。
    // 浓雾时雾色本身要更亮：水汽/浮尘多了，被灯照亮的散射光也更多。
    // 只按距离混一个暗雾色，"浓雾"会变成"把画面对比度压下去"，看起来像曝光不足。
    vec3 fogCol = fogColor * (1.0 + 0.45 * fogSurge);
    vec3 pNear = mix(viewPos, vWorldPos, 0.42);
    for (int i = 0; i < 12; ++i)
    {
        if (i >= lightCount) break;
        float dl = length(lightPos[i] - pNear);
        fogCol += lightColor[i] * (0.0170 / (1.0 + 0.34 * dl * dl));
    }

    col = mix(col, fogCol, clamp(fog, 0.0, 0.97));

    // 暗角：视野边缘压暗，收窄"可掌握的空间"
    vec2 uv = gl_FragCoord.xy / resolution;
    float vig = 1.0 - smoothstep(0.30, 0.80, length(uv - vec2(0.5)));
    col *= mix(0.76, 1.0, vig);

    FragColor = vec4(col, 1.0);
}
