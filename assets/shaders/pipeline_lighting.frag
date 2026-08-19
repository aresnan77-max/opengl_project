#version 460 core
// pipeline_lighting.frag —— L42：整条管线的汇合点。
//
// 到这一课，前面所有阶段的产物第一次全部同时出现在一个着色器里：
//   - G-Buffer 三张图（L39）        → 表面属性
//   - SSAO 遮蔽因子（L41）          → 环境光的可见度
//   - 方向光阴影贴图（L26）         → 直接光的可见度
//   - 光源 SSBO（L34）              → 点光源列表
//   - MRT 双输出（L39 / L41）       → HDR 场景色 + 亮部图
//
// ## 「可见度」的两个来源必须分开算
//     环境光可见度 = SSAO           （间接光被附近几何挡了多少）
//     直接光可见度 = 阴影贴图        （这个点能不能看见光源）
// 两者物理含义完全不同，代码里也要分开乘：
//     lighting = albedo * ambient * occlusion            ← 只乘 AO
//              + sunLight * (1 - shadow)                 ← 只乘阴影
//              + Σ pointLights                           ← 本课点光源不投影
// 把它们混在一起（比如用 min(ao, 1-shadow) 当一个统一的可见度）会让
// 墙角在没有阳光照射时也被压黑两次，暗部糊成一团。
//
// ## 为什么点光源在本课不投影
// 每个点光源都要一张立方体阴影贴图（L27），6 个面 × N 个光源的深度 pass
// 开销和显存都很大。真实引擎的做法是分级：主光（太阳）用高质量 CSM，
// 重要的近处点光源用较小的立方体图，其余点光源干脆不投影。
// 这种「按重要性分配预算」的思路，比任何单项技术都更接近实际工程。

in vec2 vUV;

layout (location = 0) out vec4 FragColor;
layout (location = 1) out vec4 BrightColor;

uniform sampler2D gPosition;
uniform sampler2D gNormal;
uniform sampler2D gAlbedoSpec;
uniform sampler2D uSsaoTex;
uniform sampler2D uShadowMap;

struct Light {
    vec4 posRadius;
    vec4 color;
};
layout (std430, binding = 0) readonly buffer LightBuffer {
    Light lights[];
};

uniform int   uLightCount;
uniform vec3  uCamPos;
uniform float uAmbient;

uniform bool  uUseSsao;
uniform bool  uUseShadow;

uniform vec3  uSunDir;      // 指向光源的方向（已归一化）
uniform vec3  uSunColor;
uniform mat4  uLightSpaceMatrix;
uniform float uShadowBias;

uniform float uBloomThreshold;
uniform float uBloomKnee;

float luminance(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

/// 3×3 PCF 阴影查询。返回 1.0 = 完全在阴影里，0.0 = 完全被照亮。
float sunShadow(vec3 worldPos, vec3 N) {
    const vec4 lightClip = uLightSpaceMatrix * vec4(worldPos, 1.0);
    // 正交投影下 w 恒为 1，这一步除法在定向光里是多余的——但写上它，
    // 换成聚光灯的透视投影时这段代码不用改。
    vec3 proj = lightClip.xyz / lightClip.w;
    proj = proj * 0.5 + 0.5;

    // 超出阴影贴图覆盖范围的地方一律当作「被照亮」。
    // 少了这个判断，远处会出现一大片突然变黑的区域（采样越界被 CLAMP 到
    // 边缘纹素，那个深度值与实际几何毫无关系）。
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        return 0.0;
    }

    // 斜面偏移：光线越斜射，同一个纹素覆盖的深度跨度越大，需要的偏移越大。
    // 固定偏移要么在斜面上留下阴影失真（shadow acne），要么在平面上让阴影
    // 脱离物体（peter-panning）。按 N·L 缩放能同时兼顾两头。
    const float cosTheta = max(dot(N, uSunDir), 0.0);
    const float bias = max(uShadowBias * (1.0 - cosTheta), uShadowBias * 0.15);

    const vec2 texelSize = 1.0 / vec2(textureSize(uShadowMap, 0));
    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            const float closest =
                texture(uShadowMap, proj.xy + vec2(x, y) * texelSize).r;
            shadow += (proj.z - bias > closest) ? 1.0 : 0.0;
        }
    }
    return shadow / 9.0;
}

/// 单个点光源的 Blinn-Phong 贡献。公式与 L39/L40/L41 逐字一致。
vec3 shadePoint(int i, vec3 worldPos, vec3 albedo, float specular, vec3 N, vec3 V) {
    const vec3  lightPos = lights[i].posRadius.xyz;
    const float radius   = lights[i].posRadius.w;
    const vec3  lightCol = lights[i].color.rgb;

    const vec3  toLight = lightPos - worldPos;
    const float dist    = length(toLight);
    if (dist > radius) return vec3(0.0);

    const vec3  L    = toLight / max(dist, 1e-4);
    const float diff = max(dot(N, L), 0.0);
    const vec3  H    = normalize(L + V);
    const float spec = pow(max(dot(N, H), 0.0), 32.0) * specular;

    float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
    attenuation *= pow(clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0), 2.0);

    return (albedo * diff + vec3(spec)) * lightCol * attenuation;
}

void main() {
    const vec4 posSample = texture(gPosition, vUV);
    if (posSample.a < 0.5) {
        FragColor   = vec4(0.03, 0.04, 0.06, 1.0);
        BrightColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    const vec3  worldPos   = posSample.rgb;
    const vec3  N          = normalize(texture(gNormal, vUV).rgb);
    const vec4  albedoSpec = texture(gAlbedoSpec, vUV);
    const vec3  albedo     = albedoSpec.rgb;
    const float specular   = albedoSpec.a;

    const vec3  V         = normalize(uCamPos - worldPos);
    const float occlusion = uUseSsao   ? texture(uSsaoTex, vUV).r : 1.0;
    const float shadow    = uUseShadow ? sunShadow(worldPos, N)   : 0.0;

    // ① 环境项 —— 只受 AO 影响
    vec3 lighting = albedo * uAmbient * occlusion;

    // ② 方向光（太阳）—— 只受阴影影响
    {
        const float diff = max(dot(N, uSunDir), 0.0);
        const vec3  H    = normalize(uSunDir + V);
        const float spec = pow(max(dot(N, H), 0.0), 32.0) * specular;
        lighting += (albedo * diff + vec3(spec)) * uSunColor * (1.0 - shadow);
    }

    // ③ 点光源
    for (int i = 0; i < uLightCount; ++i) {
        lighting += shadePoint(i, worldPos, albedo, specular, N, V);
    }

    FragColor = vec4(lighting, 1.0);

    const float lum  = luminance(lighting);
    const float soft = smoothstep(uBloomThreshold,
                                  uBloomThreshold + max(uBloomKnee, 1e-4), lum);
    BrightColor = vec4(lighting * soft, 1.0);
}
