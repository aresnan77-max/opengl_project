#version 460 core
// brdf_lut.frag —— L31：预计算 split-sum 的第二部分——BRDF 积分查找表。
//
// split-sum 把镜面 IBL 拆成 (预滤波环境色) × (这张 LUT)。这张 2D 表
// 只依赖两个量：N·V（横轴）与 roughness（纵轴），与具体环境无关，
// 因此可一次性算好、任何场景通用。输出两个通道 (scale, bias)，
// 运行时按 F0 * scale + bias 组合出最终的镜面反射率。
//
// 每个纹素用 GGX 重要性采样对 BRDF 的几何项 G 做蒙特卡洛积分。
// 注意这里 G 用的 k 是 IBL 版：k = roughness^2 / 2（与直接光照不同）。

in vec2 vUV;
out vec2 FragColor;   // (scale, bias)，写入 RG16F

const float PI = 3.14159265359;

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

float geometrySchlickGGX(float NoV, float roughness) {
    float k = (roughness * roughness) / 2.0;    // IBL 版 k
    return NoV / (NoV * (1.0 - k) + k);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, L), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, V), 0.0), roughness);
}

vec2 integrateBRDF(float NoV, float roughness) {
    // 固定 V 在 XZ 平面上，N = +Z。
    vec3 V = vec3(sqrt(1.0 - NoV * NoV), 0.0, NoV);
    vec3 N = vec3(0.0, 0.0, 1.0);

    float A = 0.0, B = 0.0;
    const uint SAMPLE_COUNT = 1024u;
    for (uint i = 0u; i < SAMPLE_COUNT; ++i) {
        vec2 Xi = hammersley(i, SAMPLE_COUNT);
        vec3 H  = importanceSampleGGX(Xi, N, roughness);
        vec3 L  = normalize(2.0 * dot(V, H) * H - V);

        float NoL = max(L.z, 0.0);
        float NoH = max(H.z, 0.0);
        float VoH = max(dot(V, H), 0.0);

        if (NoL > 0.0) {
            float G     = geometrySmith(N, V, L, roughness);
            float G_Vis = (G * VoH) / (NoH * NoV);
            float Fc    = pow(1.0 - VoH, 5.0);
            A += (1.0 - Fc) * G_Vis;
            B += Fc * G_Vis;
        }
    }
    return vec2(A, B) / float(SAMPLE_COUNT);
}

void main() {
    FragColor = integrateBRDF(vUV.x, vUV.y);
}
