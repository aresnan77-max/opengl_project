#version 460 core
// culled.vert —— L38：用 gl_BaseInstance 索引物体数据。
//
// 为什么不用 L36 的 gl_DrawID？
//   剔除压缩之后，命令列表被重排了：第 k 条命令画的是「第 k 个**可见**
//   物体」，而不是「第 k 个物体」。gl_DrawID 只知道自己是第几条命令，
//   没法反推回物体索引。
//
// 解决办法是让生成命令的那一方把物体索引写进命令的 baseInstance 字段，
// 顶点着色器再用 gl_BaseInstance 读回来。这是 GPU 驱动渲染里的标准手法：
// baseInstance 本来是给实例属性做偏移用的，在没有实例属性的情况下
// 它就是一个免费的「每条命令 32 位载荷」。
//
// 前提：本课的 VAO 里没有任何 divisor > 0 的实例化属性，所以把
// baseInstance 当自定义数据用是安全的。若真有实例属性，改这个字段会
// 连带改变属性取值——那时就得另找出路（比如再加一个索引 SSBO）。
//
// gl_BaseInstance / gl_DrawID 都来自 GL_ARB_shader_draw_parameters，
// 在 OpenGL 4.6 里已是核心特性，直接用即可。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

struct ObjectData {
    mat4 model;
    vec4 color;
    vec4 bounds;
};

layout (std430, binding = 0) readonly buffer ObjectBuffer {
    ObjectData objects[];
};

uniform mat4 uView;
uniform mat4 uProjection;

out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vColor;

void main() {
    int idx = gl_BaseInstance;

    mat4 model = objects[idx].model;
    vec4 world = model * vec4(aPos, 1.0);

    vWorldPos = world.xyz;
    vNormal   = mat3(model) * aNormal;
    vColor    = objects[idx].color.rgb;

    gl_Position = uProjection * uView * world;
}
