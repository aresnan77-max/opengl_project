#version 460 core
// prefilter.frag —— L31：把环境立方体按粗糙度预滤波成"镜面 IBL"的第一部分。
//
// 间接镜面反射被拆成两半（split-sum 近似）：
//   ∫ Li·BRDF  ≈  (预滤波环境色)  ×  (BRDF 积分 LUT)
// 本着色器算前一半：对给定粗糙度，用 GGX 重要性采样在反射方向附近
// 采集并加权平均环境颜色。粗糙度越大，采样越发散、结果越模糊——
// 于是把不同粗糙度的结果存进 cubemap 的不同 mip 层：
//   mip 0 = 最光滑（近似镜子），mip 越高越粗糙越糊。
// 运行时用 roughness 映射到 mip 级别做三线性采样即可。

in vec3 vLocalPos;
out vec4 FragColor;

uniform samplerCube uEnvMap;
uniform float uRoughness;

const float PI = 3.14159265359;

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a2 = roughness * roughness; a2 *= a2;
    float NoH = max(dot(N, H), 0.0);
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Van der Corput 序列（位反转），配合 Hammersley 生成低差异 2D 采样点。
float radicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec2 hammersley(uint i, uint n) {
    return vec2(float(i) / float(n), radicalInverseVdC(i));
}

// 按 GGX 分布在 N 附近重要性采样一个半程向量 H。
vec3 importanceSampleGGX(vec2 Xi, vec3 N, float roughness) {
    float a = roughness * roughness;
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (a * a - 1.0) * Xi.y));
    float sinTheta = sqrt(1.0 - cosTheta * cosTheta);

    vec3 H = vec3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);

    vec3 up        = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent   = normalize(cross(up, N));
    vec3 bitangent = cross(N, tangent);
    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

void main() {
    vec3 N = normalize(vLocalPos);
    // 预滤波的关键近似：假设观察方向 = 反射方向 = 法线。
    vec3 R = N;
    vec3 V = R;

    const uint SAMPLE_COUNT = 1024u;
    vec3  prefilteredColor = vec3(0.0);
    float totalWeight = 0.0;

    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        vec2 Xi = hammersley(i, SAMPLE_COUNT);
        vec3 H  = importanceSampleGGX(Xi, N, uRoughness);
        vec3 L  = normalize(2.0 * dot(V, H) * H - V);

        float NoL = max(dot(N, L), 0.0);
        if (NoL > 0.0) {
            // 按 mip 采样以抑制高频噪点（依据采样立体角选 mip 级别）。
            float D   = distributionGGX(N, H, uRoughness);
            float NoH = max(dot(N, H), 0.0);
            float HoV = max(dot(H, V), 0.0);
            float pdf = (D * NoH / (4.0 * HoV)) + 0.0001;

            float resolution = 512.0;               // 源环境每面的分辨率（近似）
            float saTexel  = 4.0 * PI / (6.0 * resolution * resolution);
            float saSample = 1.0 / (float(SAMPLE_COUNT) * pdf + 0.0001);
            float mipLevel = uRoughness == 0.0 ? 0.0 : 0.5 * log2(saSample / saTexel);

            prefilteredColor += textureLod(uEnvMap, L, mipLevel).rgb * NoL;
            totalWeight      += NoL;
        }
    }

    prefilteredColor = prefilteredColor / totalWeight;
    FragColor = vec4(prefilteredColor, 1.0);
}
