#version 460 core
// normal_lines.frag —— 法线可视化的线段配色（L22 使用）。
// 颜色由几何着色器决定（顶点法线青色 / 面法线黄色），
// 这里只是原样输出 —— 线段不需要光照。

in vec3 vLineColor;
out vec4 FragColor;

void main() {
    FragColor = vec4(vLineColor, 1.0);
}
