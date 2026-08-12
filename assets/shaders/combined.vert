#version 460 core
// combined.vert —— L28：法线贴图 + 定向光阴影的组合顶点着色器。
//
// 这一课把 L24（法线贴图 / TBN）和 L26（阴影贴图 / 光空间坐标）
// 需要的所有 varying 一次性算齐：
//   * vTBN         —— 给法线贴图用（切线空间 → 世界空间）
//   * vLightSpace  —— 给阴影查表用（世界 → 光的裁剪空间）
//
// 两套技术互相独立、互不干扰，但都作用在同一个「世界空间法线 N」上：
//   法线贴图负责**扰动** N（增加高频细节）；
//   阴影负责**遮蔽**由 N 算出的直接光。
// 组合后的关键收获：阴影用的应该是**几何法线**做 bias（斜率偏移），
// 而不是被扰动后的高频法线 —— 否则 bias 会随凹凸乱跳，acne 反而更糟。
// 所以这里同时把几何法线 vNormalGeom 也传下去。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec3 aTangent;

out VS_OUT {
    vec3 fragPos;
    vec2 uv;
    vec3 normalGeom;     // 世界空间几何法线（阴影 bias 用）
    mat3 TBN;            // 切线空间 → 世界空间
    vec4 lightSpacePos;
} vs_out;

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform mat4  uLightSpaceMatrix;
uniform float uUVScale;

void main() {
    vs_out.fragPos = vec3(uModel * vec4(aPos, 1.0));
    vs_out.uv      = aUV * uUVScale;

    mat3 normalMatrix = mat3(transpose(inverse(uModel)));
    vec3 N = normalize(normalMatrix * aNormal);
    vec3 T = normalize(normalMatrix * aTangent);
    T = normalize(T - dot(T, N) * N);
    vec3 B = cross(N, T);

    vs_out.normalGeom    = N;
    vs_out.TBN           = mat3(T, B, N);
    vs_out.lightSpacePos = uLightSpaceMatrix * vec4(vs_out.fragPos, 1.0);

    gl_Position = uProjection * uView * vec4(vs_out.fragPos, 1.0);
}
