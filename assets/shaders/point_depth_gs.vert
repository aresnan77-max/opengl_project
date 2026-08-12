#version 460 core
// point_depth_gs.vert —— 点光源阴影「一趟分层渲染」路线的顶点着色器（L27）。
//
// 这个 VS 只做一件事：把顶点变到**世界空间**，然后交给几何着色器。
// 投影矩阵故意不在这里乘 —— 因为 6 个面各有各的投影矩阵，
// 该由 GS 逐面决定。
//
// 注意这里把世界坐标塞进了 gl_Position。这不是"正确"的用法
// （gl_Position 语义上是裁剪空间），但在有 GS 的管线里，
// VS 的 gl_Position 只是给 GS 的输入，不会被光栅化器直接使用，
// 所以这是 layered shadow 的标准惯用写法。
// 想更清晰也可以用自定义 out 变量，效果等价。

layout (location = 0) in vec3 aPos;

uniform mat4 uModel;

void main() {
    gl_Position = uModel * vec4(aPos, 1.0);
}
