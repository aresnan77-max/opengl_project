#version 460 core
// pbr_textured.vert —— L32：贴图版 PBR 的顶点着色器（带 TBN）。
//
// 完整材质管线要在片元里采样法线贴图，因此这里除了世界位置/法线/UV，
// 还要算出 TBN 基（切线空间→世界空间），做法与 L24 法线贴图一致：
// 用模型矩阵逆转置变换法线与切线，再 Gram-Schmidt 让切线对法线正交。
// 几何法线单独传出去，供不使用法线贴图时回退。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec3 aTangent;

out vec3 vWorldPos;
out vec2 vUV;
out vec3 vNormalGeom;
out mat3 vTBN;

uniform mat4  uModel;
uniform mat4  uView;
uniform mat4  uProjection;
uniform float uUVScale;

void main() {
    vWorldPos = vec3(uModel * vec4(aPos, 1.0));
    vUV       = aUV * uUVScale;

    mat3 nm = mat3(transpose(inverse(uModel)));
    vec3 N = normalize(nm * aNormal);
    vec3 T = normalize(nm * aTangent);
    T = normalize(T - dot(T, N) * N);
    vec3 B = cross(N, T);

    vNormalGeom = N;
    vTBN        = mat3(T, B, N);
    gl_Position = uProjection * uView * vec4(vWorldPos, 1.0);
}
