#version 460 core
// flat.frag —— 整网格统一颜色。配合 glPolygonMode 的线框/点模式，
// 用来观察网格拓扑结构（L14）。

out vec4 FragColor;
uniform vec3 uColor;

void main() {
    FragColor = vec4(uColor, 1.0);
}
