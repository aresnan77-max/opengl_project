#version 460 core
// flat.vert —— 最简单的 MVP 变换（L14 纯色/线框渲染使用）。

layout (location = 0) in vec3 aPos;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;

void main() {
    gl_Position = uProjection * uView * uModel * vec4(aPos, 1.0);
}
