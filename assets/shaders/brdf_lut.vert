#version 460 core
// brdf_lut.vert —— L31：渲染 BRDF 积分查找表用的全屏三角形直通顶点着色器。
// gl::geometry::fullscreenTriangle() 的顶点已经在 NDC [-1,1]，UV 铺满 [0,1]，
// 所以位置原样输出、UV 传给片元着色器即可。

layout (location = 0) in vec3 aPos;
layout (location = 2) in vec2 aUV;

out vec2 vUV;

void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 1.0);
}
