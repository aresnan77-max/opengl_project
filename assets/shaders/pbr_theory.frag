#version 460 core
// pbr_theory.frag —— L29：Cook-Torrance 微表面 BRDF 的逐项拆解。
//
// 反射方程（对每个光源求和）：
//   Lo = Σ  ( kD * albedo/π + DFG/(4·NoL·NoV) ) · radiance · NoL
//
// 右边那坨 DFG/(...) 就是镜面项，由三个函数相乘：
//   D  法线分布（NDF）—— 有多少微表面朝向恰好把光反射进眼睛（GGX/Trowbridge-Reitz）。
//   F  菲涅尔       —— 掠射角反射增强，同时充当镜面/漫反射的能量分配 kS。
//   G  几何遮蔽     —— 微表面互相遮挡/阴影造成的能量损失（Smith + Schlick-GGX）。
//
// 金属工作流的关键约定：
//   * F0（垂直入射反射率）：非金属≈0.04，金属= albedo（金属没有漫反射，
//     其"颜色"来自有色的镜面反射）。用 metallic 在两者间插值。
//   * kD = (1 - F) * (1 - metallic)：金属的漫反射被彻底压到 0。
//   * 线性空间计算，最后 Reinhard 色调映射 + gamma 校正回到显示空间。
//
// uDebugMode 把方程拆开可视化，帮助建立对每一项的直觉。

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

// 0=完整 1=D 2=G 3=F 4=漫反射 5=镜面 6=法线
uniform int   uDebugMode;

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a  = roughness * roughness;      // 迪士尼约定：粗糙度平方后手感更线性
    float a2 = a * a;
    float NoH = max(dot(N, H), 0.0);
    float d  = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float geometrySchlickGGX(float NoV, float roughness) {
    // 直接光照用 (r+1)^2/8 的 k；IBL 用 r^2/2（见 L31）。
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NoV / (NoV * (1.0 - k) + k);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    // Smith 法：视线方向遮蔽 × 光线方向遮蔽。
    float NoV = max(dot(N, V), 0.0);
    float NoL = max(dot(N, L), 0.0);
    return geometrySchlickGGX(NoV, roughness) * geometrySchlickGGX(NoL, roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);

    // 金属的 F0 取自身反照率，非金属统一 0.04。
    vec3 F0 = mix(vec3(0.04), uAlbedo, uMetallic);

    vec3  Lo = vec3(0.0);
    float dbgD = 0.0, dbgG = 0.0;
    vec3  dbgF = vec3(0.0), dbgDiffuse = vec3(0.0), dbgSpecular = vec3(0.0);

    for (int i = 0; i < uLightCount && i < kMaxLights; ++i) {
        vec3  L = normalize(uLightPositions[i] - vWorldPos);
        vec3  H = normalize(V + L);
        float dist = length(uLightPositions[i] - vWorldPos);
        float attenuation = 1.0 / (dist * dist);          // 物理平方反比衰减
        vec3  radiance = uLightColors[i] * attenuation;

        float D = distributionGGX(N, H, uRoughness);
        float G = geometrySmith(N, V, L, uRoughness);
        vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);

        vec3  numerator   = D * G * F;
        float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
        vec3  specular    = numerator / denominator;

        vec3 kS = F;                       // 菲涅尔即镜面能量占比
        vec3 kD = (vec3(1.0) - kS) * (1.0 - uMetallic);

        float NoL = max(dot(N, L), 0.0);
        vec3 diffuse = kD * uAlbedo / PI;
        Lo += (diffuse + specular) * radiance * NoL;

        dbgD += D; dbgG += G; dbgF += F;
        dbgDiffuse  += diffuse  * radiance * NoL;
        dbgSpecular += specular * radiance * NoL;
    }

    if (uDebugMode == 1) { FragColor = vec4(vec3(clamp(dbgD, 0.0, 1.0)), 1.0); return; }
    if (uDebugMode == 2) { FragColor = vec4(vec3(dbgG), 1.0); return; }
    if (uDebugMode == 3) { FragColor = vec4(dbgF, 1.0); return; }
    if (uDebugMode == 4) { FragColor = vec4(dbgDiffuse, 1.0); return; }
    if (uDebugMode == 5) { FragColor = vec4(dbgSpecular, 1.0); return; }
    if (uDebugMode == 6) { FragColor = vec4(N * 0.5 + 0.5, 1.0); return; }

    vec3 ambient = vec3(0.03) * uAlbedo * uAO;   // 常量环境光占位（IBL 在 L31 替换它）
    vec3 color   = ambient + Lo;

    color = color / (color + vec3(1.0));         // Reinhard 色调映射
    color = pow(color, vec3(1.0 / 2.2));         // gamma 校正
    FragColor = vec4(color, 1.0);
}
