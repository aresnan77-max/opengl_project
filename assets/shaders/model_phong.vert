#version 460 core
// model_phong.vert —— 标准光照顶点着色器（L15 使用）。
// 输出世界空间片元位置、世界空间法线、UV，供片元着色器做 Phong 光照。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out vec3 vFragPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;

void main() {
    vFragPos = vec3(uModel * vec4(aPos, 1.0));
    // 法线矩阵（model 的逆转置），保证非均匀缩放下法线仍垂直于表面。
    vNormal  = mat3(transpose(inverse(uModel))) * aNormal;
    vUV      = aUV;
    gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
}
