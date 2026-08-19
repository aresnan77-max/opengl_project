#version 460 core
// composite.frag —— L41：管线的最后一个 pass，也是唯一允许离开线性空间的地方。
//
// 它干三件事，顺序不能换：
//   ① 相加：HDR 场景色 + 模糊后的亮部 × 强度
//   ② 色调映射：把 [0, ∞) 的 HDR 值压进 [0, 1]
//   ③ gamma 校正：线性 → sRGB，交给显示器
//
// ## 为什么 bloom 是「加」而不是「混合」
// 泛光的物理来源是镜头内部的散射：强光在到达传感器前散到了周围。这是
// 额外落在邻近像素上的**能量**，所以是相加。用 mix(scene, bloom, k) 会
// 把原本的场景色按比例挖掉一部分，亮处反而变灰、发闷。
//
// ## 相加必须发生在色调映射之前
// 顺序换成「先 tonemap 再加 bloom」，加完又会超过 1 被硬截断，亮部糊成
// 一片纯白色块，光晕的层次全丢。先加再统一压缩，超出的能量才会被平滑地
// 收进显示范围里——这才是 HDR 管线的意义所在。
//
// ## 两种色调映射曲线
// Reinhard `c/(1+c)` 是最简单的 S 曲线，胜在一眼能看懂；缺点是中间调发灰、
// 高光段压得太狠，画面偏「平」。
// ACES 近似曲线是电影业的事实标准，暗部提得起来、高光滚降自然、色彩在
// 高亮度下有轻微去饱和（真实胶片和人眼都有这个特性）。按 T 键切换对比，
// 差别在明亮场景里非常明显。

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSceneTex;   // HDR 场景色
uniform sampler2D uBloomTex;   // 模糊后的亮部
uniform sampler2D uSsaoTex;    // 遮蔽因子（仅调试可视化用）

uniform bool  uUseBloom;
uniform float uBloomStrength;
uniform float uExposure;
uniform int   uTonemap;   // 0 = Reinhard, 1 = ACES 近似
uniform int   uMode;      // 见 main.cpp 的按键说明

/// ACES filmic 的曲线拟合（Krzysztof Narkowicz 版本）。
vec3 acesApprox(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    const vec3 scene = texture(uSceneTex, vUV).rgb;
    const vec3 bloom = texture(uBloomTex, vUV).rgb;

    // ---- 调试可视化：直接输出中间产物，跳过整条映射流程 ----------------------
    // 这些通道是排查屏幕空间效果的主要手段。SSAO 不对就看 2/3，
    // bloom 不对就看 4/5，一层层往前排除，比盯着最终画面猜要快得多。
    if (uMode == 2 || uMode == 3) {
        // SSAO：单通道当灰度看。理想效果是墙角、物体接触处发暗，
        // 开阔平面接近纯白。若整屏发灰 → uRadius 太大；
        // 若平面上有摩尔纹条纹 → uBias 太小。
        const float ao = texture(uSsaoTex, vUV).r;
        FragColor = vec4(vec3(ao), 1.0);
        return;
    }
    if (uMode == 4 || uMode == 5) {
        // 亮部图 / 模糊后的亮部。模式 4 时 main.cpp 把 uBloomTex 绑成
        // **未模糊**的亮部原图，模式 5 绑模糊结果，所以这里统一显示 bloom
        // 这一个变量就够了。
        //
        // 这两张图本身是 HDR，直接输出会大面积过曝，所以做一次 Reinhard
        // 只为了「能看」，不代表管线里流动的真实数值。
        const vec3 mapped = bloom / (bloom + vec3(1.0));
        FragColor = vec4(pow(mapped, vec3(1.0 / 2.2)), 1.0);
        return;
    }

    // ---- 正常合成 -----------------------------------------------------------
    vec3 color = scene;
    if (uUseBloom) {
        color += bloom * uBloomStrength;   // ① 线性空间相加
    }

    color *= uExposure;                     // 曝光：模拟快门/感光度

    vec3 mapped;                            // ② 色调映射
    if (uTonemap == 1) {
        mapped = acesApprox(color);
    } else {
        mapped = color / (color + vec3(1.0));
    }

    // ③ gamma 校正。项目里贴图是按 sRGB 加载的（loadFromFile 的 srgb=true），
    // 采样时硬件已经解码到线性空间，所以整条管线都在线性空间里计算，
    // 到这最后一步才编码回 sRGB。少了这一步画面会明显偏暗、对比过强。
    FragColor = vec4(pow(mapped, vec3(1.0 / 2.2)), 1.0);
}
