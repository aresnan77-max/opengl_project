#version 460 core
// pbr_direct.frag —— L30：直接光照 PBR，画一整片"金属度 × 粗糙度"球阵。
//
// 着色逻辑与 L29 完全一致（同一套 Cook-Torrance），区别只在用途：
// 这里去掉调试拆解，改由 CPU 逐球传入不同的 metallic/roughness，
// 一屏之内铺出参数空间，直观看到两个维度如何独立地改变外观：
//   * 沿"金属度"轴：漫反射颜色逐渐消失，只剩带 albedo 色的镜面反射。
//   * 沿"粗糙度"轴：高光从锐利的小点逐渐糊成宽而暗的一片。
// 多光源只是把每个光的贡献线性相加——PBR 的能量守恒保证不会过曝失真
// （配合末尾的色调映射）。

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

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 F0 = mix(vec3(0.04), uAlbedo, uMetallic);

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

    vec3 ambient = vec3(0.03) * uAlbedo * uAO;
    vec3 color   = ambient + Lo;
    color = color / (color + vec3(1.0));
    color = pow(color, vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
