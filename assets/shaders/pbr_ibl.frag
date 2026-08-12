#version 460 core
// pbr_ibl.frag —— L31：直接光照 + 基于图像的光照（IBL）的完整 PBR。
//
// L30 的球阵在粗糙金属上偏暗，因为它只有几个点光源、没有"环境"。
// 现实中物体还会被整个环境（天空、墙壁）照亮。IBL 就是把环境当作光源：
//   * 间接漫反射：从辐照度图按法线 N 查一次，乘 albedo。
//   * 间接镜面：split-sum 近似 = 预滤波环境色(按 R 和 roughness 选 mip)
//               × BRDF LUT(按 N·V 和 roughness 查)。
// 环境光的能量分配同样用菲涅尔，但要用"含粗糙度"的版本 fresnelSchlickRoughness，
// 否则粗糙表面边缘会出现不该有的强反射。
//
// 直接光照部分与 L29/L30 相同，这里作为对照一并保留，可用开关对比
// "只有直接光" vs "直接光 + IBL"。

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

const float PI = 3.14159265359;
const int   kMaxLights = 4;

uniform vec3  uCamPos;
uniform vec3  uLightPositions[kMaxLights];
uniform vec3  uLightColors[kMaxLights];
uniform int   uLightCount;

uniform vec3  uAlbedo;
uniform float uMetallic;
uniform float uRoughness;
uniform float uAO;

uniform samplerCube uIrradianceMap;   // 单元 0
uniform samplerCube uPrefilterMap;    // 单元 1
uniform sampler2D   uBrdfLUT;         // 单元 2
uniform float       uMaxReflectionLod;
uniform bool        uUseIBL;

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a2 = roughness * roughness; a2 *= a2;
    float NoH = max(dot(N, H), 0.0);
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float geometrySchlickGGX(float NoV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NoV / (NoV * (1.0 - k) + k);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// 含粗糙度的菲涅尔：粗糙表面在掠射角的环境反射应被抑制。
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    vec3 fr = max(vec3(1.0 - roughness), F0);
    return F0 + (fr - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 R = reflect(-V, N);
    vec3 F0 = mix(vec3(0.04), uAlbedo, uMetallic);

    // ---- 直接光照 -------------------------------------------------------
    vec3 Lo = vec3(0.0);
    for (int i = 0; i < uLightCount && i < kMaxLights; ++i) {
        vec3  L = normalize(uLightPositions[i] - vWorldPos);
        vec3  H = normalize(V + L);
        float dist = length(uLightPositions[i] - vWorldPos);
        vec3  radiance = uLightColors[i] / (dist * dist);

        float D = distributionGGX(N, H, uRoughness);
        float G = geometrySmith(N, V, L, uRoughness);
        vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);
        vec3  specular = (D * G * F) /
            (4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001);

        vec3 kD = (vec3(1.0) - F) * (1.0 - uMetallic);
        float NoL = max(dot(N, L), 0.0);
        Lo += (kD * uAlbedo / PI + specular) * radiance * NoL;
    }

    // ---- 间接光照（IBL）------------------------------------------------
    vec3 ambient;
    if (uUseIBL) {
        vec3 F  = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, uRoughness);
        vec3 kD = (vec3(1.0) - F) * (1.0 - uMetallic);

        // 间接漫反射：辐照度 × albedo。
        vec3 irradiance = texture(uIrradianceMap, N).rgb;
        vec3 diffuse    = irradiance * uAlbedo;

        // 间接镜面：预滤波环境色 × BRDF LUT。
        vec3 prefiltered = textureLod(uPrefilterMap, R,
                                      uRoughness * uMaxReflectionLod).rgb;
        vec2 brdf = texture(uBrdfLUT, vec2(max(dot(N, V), 0.0), uRoughness)).rg;
        vec3 specular = prefiltered * (F * brdf.x + brdf.y);

        ambient = (kD * diffuse + specular) * uAO;
    } else {
        ambient = vec3(0.03) * uAlbedo * uAO;
    }

    vec3 color = ambient + Lo;
    color = color / (color + vec3(1.0));     // Reinhard 色调映射
    color = pow(color, vec3(1.0 / 2.2));     // gamma
    FragColor = vec4(color, 1.0);
}
