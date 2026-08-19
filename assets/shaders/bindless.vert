#version 460 core
// bindless.vert —— L37：实例数据放 SSBO，用 gl_InstanceID 索引。
//
// 与 L36 的 indirect.vert 是同一个思路，区别只在索引来源：
//   L36 用 gl_DrawID  —— 一次多绘制里的第几条命令
//   L37 用 gl_InstanceID —— 一次实例化绘制里的第几个实例
// 两者都让「per-object 数据」彻底脱离 uniform，变成显存里的一张表。
//
// 每个物体除了变换矩阵，还带一个**材质索引**。这个索引在片元着色器里
// 会被用来从句柄表中取出对应的纹理——正是无绑定纹理要解决的问题。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

struct ObjectData {
    mat4  model;
    uvec4 texIndex;   // .x = 材质索引，其余三个分量仅用于凑齐 16 字节对齐
};

layout (std430, binding = 0) readonly buffer ObjectBuffer {
    ObjectData objects[];
};

uniform mat4 uView;
uniform mat4 uProjection;

// 传统路径（逐个绘制）没有 gl_InstanceID 可用，退回到 CPU 传索引。
uniform bool uUseInstancing;
uniform int  uObjectIndex;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;

// flat：材质索引在整个图元上是常量，不能被插值——插值出的小数索引
// 会取到错误的纹理。整数类型的 varying 必须加 flat，否则链接失败。
flat out uint vTexIndex;

void main() {
    int idx = uUseInstancing ? gl_InstanceID : uObjectIndex;

    mat4 model = objects[idx].model;
    vec4 world = model * vec4(aPos, 1.0);

    vWorldPos = world.xyz;
    // 这里的模型矩阵只含平移与均匀缩放，用 mat3 直接变换法线即可；
    // 若存在非均匀缩放需改用法线矩阵（见 L08）。
    vNormal   = mat3(model) * aNormal;
    vUV       = aUV;
    vTexIndex = objects[idx].texIndex.x;

    gl_Position = uProjection * uView * world;
}
