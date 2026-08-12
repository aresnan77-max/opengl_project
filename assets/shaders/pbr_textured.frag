#version 460 core
// pbr_textured.frag —— L32：完整贴图 PBR 材质管线（Stage 6 收官）。
//
// 把前几课的两条线彻底合流：
//   材质来源：albedo/metallic/roughness 全部改为**从贴图采样**（不再是标量），
//             再加一张法线贴图扰动表面（L24 的技术）。
//   光照来源：直接光（点光源）+ IBL（辐照度 / 预滤波 / BRDF LUT，L31 的技术）。
// 这正是现代实时渲染器里一个 PBR 物体的标准着色路径。
//
// 采样的两个关键约定：
//   * albedo 是"颜色"，贴图存的是 sRGB，必须以 sRGB 加载让 GPU 线性化；
//   * metallic/roughness/normal 是"数据"，必须以线性（srgb=false）加载，
//     否则数值会被错误地 gamma 解码，材质表现全错。（CPU 侧负责选对格式。）

in vec3 vWorldPos;
in vec2 vUV;
in vec3 vNormalGeom;
in mat3 vTBN;

out vec4 FragColor;

const float PI = 3.14159265359;
const int   kMaxLights = 4;

uniform vec3  uCamPos;
uniform vec3  uLightPositions[kMaxLights];
uniform vec3  uLightColors[kMaxLights];
uniform int   uLightCount;

uniform sampler2D uAlbedoMap;      // 单元 0
uniform sampler2D uMetallicMap;    // 单元 1
uniform sampler2D uRoughnessMap;   // 单元 2
uniform sampler2D uNormalMap;      // 单元 3

uniform samplerCube uIrradianceMap;   // 单元 4
uniform samplerCube uPrefilterMap;    // 单元 5
uniform sampler2D   uBrdfLUT;         // 单元 6
uniform float       uMaxReflectionLod;

uniform bool uUseNormalMap;
uniform bool uUseIBL;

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
vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    vec3 fr = max(vec3(1.0 - roughness), F0);
    return F0 + (fr - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

void main() {
    // ---- 从贴图取材质 ----
    vec3  albedo    = texture(uAlbedoMap, vUV).rgb;
    float metallic  = texture(uMetallicMap, vUV).r;
    float roughness = texture(uRoughnessMap, vUV).r;

    vec3 N = normalize(vNormalGeom);
    if (uUseNormalMap) {
        vec3 tn = texture(uNormalMap, vUV).rgb * 2.0 - 1.0;
        N = normalize(vTBN * tn);
    }

    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 R = reflect(-V, N);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // ---- 直接光照 ----
    vec3 Lo = vec3(0.0);
    for (int i = 0; i < uLightCount && i < kMaxLights; ++i) {
        vec3  L = normalize(uLightPositions[i] - vWorldPos);
        vec3  H = normalize(V + L);
        float dist = length(uLightPositions[i] - vWorldPos);
        vec3  radiance = uLightColors[i] / (dist * dist);

        float D = distributionGGX(N, H, roughness);
        float G = geometrySmith(N, V, L, roughness);
        vec3  F = fresnelSchlick(max(dot(H, V), 0.0), F0);
        vec3  specular = (D * G * F) /
            (4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001);

        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        float NoL = max(dot(N, L), 0.0);
        Lo += (kD * albedo / PI + specular) * radiance * NoL;
    }

    // ---- 间接光照（IBL）----
    vec3 ambient;
    if (uUseIBL) {
        vec3 F  = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        vec3 diffuse = texture(uIrradianceMap, N).rgb * albedo;
        vec3 prefiltered = textureLod(uPrefilterMap, R, roughness * uMaxReflectionLod).rgb;
        vec2 brdf = texture(uBrdfLUT, vec2(max(dot(N, V), 0.0), roughness)).rg;
        vec3 specular = prefiltered * (F * brdf.x + brdf.y);
        ambient = kD * diffuse + specular;
    } else {
        ambient = vec3(0.03) * albedo;
    }

    vec3 color = ambient + Lo;
    color = color / (color + vec3(1.0));
    color = pow(color, vec3(1.0 / 2.2));
    FragColor = vec4(color, 1.0);
}
