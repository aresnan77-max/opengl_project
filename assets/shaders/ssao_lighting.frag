#version 460 core
// ssao_lighting.frag —— L41：延迟光照 + SSAO，并且**同时**输出亮部图。
//
// 这是本课两个效果的交汇点，一个 pass 里有三件事值得注意。
//
// ## 一、SSAO 只乘在环境项上
//     lighting = albedo * uAmbient * occlusion + Σ(每个光源的直接光照)
// AO 描述的是「这个点能看到多少天光」，属于**间接光**的范畴。直接光照
// 有没有被挡住，那是阴影贴图（L24-L25）的职责，两者不能混。
// 把 occlusion 乘到直接光上是初学者最常见的用法错误：结果是墙角的高光
// 也被压黑，画面像蒙了层脏东西，而且光源移动时暗部不跟着变——一眼就
// 能看出物理上不对。
//
// ## 二、输出的是 HDR，不做色调映射
// L39 的光照 pass 结尾直接 Reinhard + gamma 就送屏幕了。本课不行：
// bloom 必须在**线性 HDR** 空间里提取亮部。
//   - 如果先 tonemap，所有亮度都被压进 [0,1]，「超过 1 的部分」这个概念
//     就没了，阈值提取只能靠「接近白」来猜，结果整片浅色墙面都在发光。
//   - 如果先 gamma，加法混合就发生在非线性空间里，光晕的能量叠加是错的。
// 所以色调映射和 gamma 一律推到管线最后一个 pass（composite.frag）。
// 这条「线性空间做计算、最后一步才转显示空间」的纪律，是整条 HDR 管线
// 的基础。
//
// ## 三、亮部提取用 MRT 顺手做掉
// 亮部图完全可以单开一个全屏 pass 来算，但那要把整张 HDR 场景图再读一遍
// （1920×1080 的 RGBA16F 就是 16 MB 的额外读带宽）。既然此刻着色结果就在
// 寄存器里，直接用第二个颜色附件写出去，一分钱额外带宽都不用花——这正是
// MRT（L39 搭 G-Buffer 用的那套机制）的另一类典型用法。

in vec2 vUV;

layout (location = 0) out vec4 FragColor;    // HDR 场景色
layout (location = 1) out vec4 BrightColor;  // 亮部（供 bloom 模糊）

uniform sampler2D gPosition;
uniform sampler2D gNormal;
uniform sampler2D gAlbedoSpec;
uniform sampler2D uSsaoTex;

struct Light {
    vec4 posRadius;   // xyz = 世界坐标, w = 影响半径
    vec4 color;       // rgb = 颜色 × 强度
};
layout (std430, binding = 0) readonly buffer LightBuffer {
    Light lights[];
};

uniform int   uLightCount;
uniform vec3  uCamPos;
uniform float uAmbient;
uniform bool  uUseSsao;
uniform float uBloomThreshold;   // 亮度超过它的部分参与泛光
uniform float uBloomKnee;        // 阈值附近的软过渡宽度

/// Rec.709 亮度权重。人眼对绿色最敏感，所以绿色占 71%。
/// 用 (r+g+b)/3 当亮度会让纯蓝的强光提取不足、纯绿的弱光过度发光。
float luminance(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

void main() {
    const vec4 posSample = texture(gPosition, vUV);
    if (posSample.a < 0.5) {
        // 背景：给个暗底色，且不参与泛光。
        FragColor   = vec4(0.02, 0.02, 0.03, 1.0);
        BrightColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    const vec3  worldPos = posSample.rgb;
    const vec3  N        = normalize(texture(gNormal, vUV).rgb);
    const vec4  albedoSpec = texture(gAlbedoSpec, vUV);
    const vec3  albedo   = albedoSpec.rgb;
    const float specular = albedoSpec.a;

    // 关掉 SSAO 时用 1.0 —— 保持公式结构不变，方便 A/B 对比时确认
    // 「差别只来自 occlusion 这一个乘数」。
    const float occlusion = uUseSsao ? texture(uSsaoTex, vUV).r : 1.0;

    const vec3 V = normalize(uCamPos - worldPos);

    // 环境项：唯一被 AO 影响的部分。
    vec3 lighting = albedo * uAmbient * occlusion;

    for (int i = 0; i < uLightCount; ++i) {
        const vec3  lightPos = lights[i].posRadius.xyz;
        const float radius   = lights[i].posRadius.w;
        const vec3  lightCol = lights[i].color.rgb;

        const vec3  toLight = lightPos - worldPos;
        const float dist    = length(toLight);
        if (dist > radius) continue;

        const vec3  L    = toLight / max(dist, 1e-4);
        const float diff = max(dot(N, L), 0.0);

        const vec3  H    = normalize(L + V);
        const float spec = pow(max(dot(N, H), 0.0), 32.0) * specular;

        float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
        attenuation *= pow(clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0), 2.0);

        lighting += (albedo * diff + vec3(spec)) * lightCol * attenuation;
    }

    FragColor = vec4(lighting, 1.0);

    // ---- 亮部提取 -----------------------------------------------------------
    // 硬阈值（step）会让光晕边界随着物体移动一格一格地跳（「popping」）。
    // 这里用 smoothstep 做一段软过渡，阈值附近的亮度按比例渐入。
    const float lum  = luminance(lighting);
    const float soft = smoothstep(uBloomThreshold,
                                  uBloomThreshold + max(uBloomKnee, 1e-4), lum);
    BrightColor = vec4(lighting * soft, 1.0);
}
