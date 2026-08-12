#version 460 core
// overlay_quad.vert —— 把一个 quad 摆到屏幕角落（用于画调试小窗口）。
//
// 输入用 gl::geometry::quad(2.0f)：顶点跨度正好是 NDC 的 [-1,1]。
// 乘 uScale 缩小、加 uOffset 平移，就能把它塞到屏幕的任意角落。
// 不需要任何 MVP —— 我们直接在 NDC 里摆放。
//
// 画调试小窗口是图形调试里性价比最高的习惯：
// 阴影贴图、G-buffer、SSAO 中间结果都值得随手贴在角落，
// 比停下来开 RenderDoc 快得多。

layout (location = 0) in vec3 aPos;
layout (location = 2) in vec2 aUV;

out vec2 vUV;

uniform vec2 uOffset;   // NDC 平移
uniform vec2 uScale;    // NDC 缩放（含长宽比补偿）

void main() {
    vUV = aUV;
    gl_Position = vec4(aPos.xy * uScale + uOffset, 0.0, 1.0);
}
