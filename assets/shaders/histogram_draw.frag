#version 460 core
// histogram_draw.frag —— L35：直方图柱子的纯色输出。

in vec3 vColor;
out vec4 FragColor;

void main() {
    FragColor = vec4(vColor, 1.0);
}
