#version 460 core
// pbr.vert —— Stage 6 直接光照 PBR 的通用顶点着色器（L29 / L30 / L31 复用）。
//
// PBR 的片元着色器只需要三样东西：世界空间位置、世界空间法线、UV。
//   * 世界位置  —— 算光线方向 L 和视线方向 V。
//   * 世界法线  —— 算 N·L、N·V、N·H 这些微表面 BRDF 的核心夹角。
//   * UV        —— 贴图版 PBR（L32）用；解析材质版本忽略它也无妨。
// 法线用「模型矩阵逆转置」变换，才能在非等比缩放下保持垂直于表面。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;

void main() {
    vWorldPos = vec3(uModel * vec4(aPos, 1.0));
    vNormal   = mat3(transpose(inverse(uModel))) * aNormal;
    vUV       = aUV;
    gl_Position = uProjection * uView * vec4(vWorldPos, 1.0);
}
