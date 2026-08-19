#version 460 core
// indirect.vert —— L36：间接绘制的顶点着色器，用 gl_DrawID 取自己的实例数据。
//
// gl_DrawID 是 OpenGL 4.6 核心内建变量（早期需要
// GL_ARB_shader_draw_parameters 扩展），它的含义是：
//   「在这次 glMultiDraw* 调用里，我属于第几条绘制命令」。
//
// 这一个变量就是间接绘制的关键：一次 glMultiDrawElementsIndirect 提交了
// N 条命令，所有命令共用同一个 program 和同一份 uniform，无法逐条设置
// 模型矩阵。于是改用「把 N 份实例数据放进 SSBO，各条命令用 gl_DrawID
// 索引自己那一份」——CPU 不再需要为每个物体单独发一次 uniform + draw。
//
// 对照的 CPU 路径下 gl_DrawID 恒为 0，因此这里留了 uObjectIndex 作回退，
// 由 CPU 每次绘制前显式设置——两条路径的开销差异正是本课要量化的东西。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

struct ObjectData {
    mat4 model;
    vec4 color;   // rgb = 颜色，a = 未用
};

layout (std430, binding = 0) buffer ObjectBuffer {
    ObjectData objects[];
};

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;

uniform mat4 uView;
uniform mat4 uProjection;
uniform bool uUseDrawID;     // true=间接绘制路径，false=逐个绘制路径
uniform int  uObjectIndex;   // 仅逐个绘制路径使用

void main() {
    int idx = uUseDrawID ? gl_DrawID : uObjectIndex;

    mat4 model = objects[idx].model;
    vColor     = objects[idx].color.rgb;

    vWorldPos = vec3(model * vec4(aPos, 1.0));
    vNormal   = mat3(transpose(inverse(model))) * aNormal;

    gl_Position = uProjection * uView * vec4(vWorldPos, 1.0);
}
