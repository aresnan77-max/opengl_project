#version 460 core
// instanced_uniform.vert —— 实例化的「入门写法」：uniform 数组 + gl_InstanceID。
//
// gl_InstanceID 是实例化绘制时唯一的内建输入：
//   glDrawElementsInstanced(..., N) 会让顶点着色器跑 N 遍，
//   第 i 遍里 gl_InstanceID == i。拿它当下标去查 uniform 数组，
//   就能给每个实例不同的变换 —— 一行代码，不需要动 VAO。
//
// 这个写法的价值和它的天花板：
//   优点 —— 最容易理解、CPU 侧零改动（不用配 divisor、不用额外 VBO）。
//   缺点 —— uniform 存储空间非常有限。
//     GL_MAX_VERTEX_UNIFORM_COMPONENTS 的**规范下限只有 1024 个 float**，
//     一个 mat4 就要 16 个，理论上只够放 64 个矩阵（还没算 uView/uProjection）。
//     课程 main.cpp 会把机器的实际上限打印出来，可以自己看一眼。
//   缺点 —— 更新成本高。每帧改变换要重新上传整个数组，
//     而 uniform 更新走的是「驱动逐个校验」的路径，不像 VBO 那样能整块 DMA。
//
// 所以：几十个实例用它很合适（例如场景里的一批路灯）；
// 上千个就必须换 instanced array（见 instanced.vert）或 SSBO。
//
// 数组大小必须与 main.cpp 里的 kUniformCapacity 保持一致 ——
// GLSL 这边是编译期常量，改一处就要改两处，这是这种写法的又一个摩擦点。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out vec3 vFragPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4 uView;
uniform mat4 uProjection;
uniform mat4 uModels[64];       // == kUniformCapacity

void main() {
    // 数组下标用内建的实例编号。注意 GLSL 不做越界检查：
    // 若实例数超过数组长度，读到的是未定义数据（画面会出现乱飞的物体），
    // 因此 CPU 侧必须自己把实例数 clamp 到容量以内。
    mat4 model = uModels[gl_InstanceID];

    vFragPos = vec3(model * vec4(aPos, 1.0));
    vNormal  = normalize(mat3(model) * aNormal);
    vUV      = aUV;
    gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
}
