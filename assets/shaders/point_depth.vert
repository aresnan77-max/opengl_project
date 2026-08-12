#version 460 core
// point_depth.vert —— 点光源阴影「逐面渲染 6 趟」路线的顶点着色器（L27）。
//
// 这条路线不用几何着色器：CPU 侧循环 6 次，每次
//   1. 把立方体贴图的第 i 面挂成 FBO 的深度附件
//   2. 用第 i 面的 proj*view 画一遍场景
// 更啰嗦，但更容易理解，也更容易做逐面的视锥剔除优化。
//
// 输出的 FragPos 与 point_depth.geom 的输出同名同语义（世界空间），
// 因此两条路线可以共用同一个片元着色器 point_depth.frag。

layout (location = 0) in vec3 aPos;

out vec4 FragPos;   // 世界空间

uniform mat4 uModel;
uniform mat4 uShadowMatrix;   // 当前这一面的 proj * view

void main() {
    FragPos     = uModel * vec4(aPos, 1.0);
    gl_Position = uShadowMatrix * FragPos;
}
