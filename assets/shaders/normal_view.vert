#version 460 core
// normal_view.vert —— 把顶点位置变换到裁剪空间，并把法线变换到世界空间。
// 配套 normal_view.frag：把法线直接可视化（调试着色器，L13 使用）。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

out vec3 vNormal;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;

void main() {
    // 法线矩阵：model 的逆转置的 3x3 部分。
    // 与 mat3(uModel) 的区别：当模型矩阵包含*非均匀*缩放时，
    // 直接用 mat3(uModel) 会把法线“拉歪”（不再垂直于表面）；
    // 逆转置矩阵保证变换后的法线仍然垂直。
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
    gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
}
