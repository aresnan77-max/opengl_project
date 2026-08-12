#version 460 core
// post.vert —— 后处理 pass 的顶点着色器（L20 使用）。
//
// 后处理不需要任何 MVP 变换：输入本来就是一个已经覆盖整个屏幕的
// quad（或三角形），顶点坐标直接就是 NDC 空间的 [-1,1]。
// 所以这里只是把位置原样传下去，再把 UV 交给片元着色器采样
// 上一 pass 渲染出来的那张颜色纹理。

layout (location = 0) in vec3 aPos;
layout (location = 2) in vec2 aUV;

out vec2 vUV;

void main() {
    vUV = aUV;
    // gl::geometry::quad(2.0f) 的顶点跨度正好是 [-1,1]，
    // 直接当 NDC 坐标用，w = 1 即可。
    gl_Position = vec4(aPos.xy, 0.0, 1.0);
}
