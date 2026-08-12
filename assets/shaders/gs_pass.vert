#version 460 core
// gs_pass.vert —— 「给几何着色器供货」的顶点着色器（L22 使用）。
//
// 与普通顶点着色器最大的区别：**这里不写 gl_Position**。
// 因为管线里插入了几何着色器（GS）之后，真正决定裁剪空间坐标的是 GS
// 的输出；顶点着色器只负责把数据准备到一个方便 GS 处理的空间里。
//
// 本课选择「世界空间」作为交接空间，理由：
//   * GS 要用叉积算三角形的**面法线**，这个运算必须在做投影之前完成
//     （透视投影不保持角度，投影后叉积算出来的方向没有几何意义）。
//   * 爆炸效果要沿面法线平移顶点，世界空间下 uMagnitude 的单位就是
//     场景里的「米」，直观可控。
//
// 数据用**接口块（interface block）**传递而不是一堆散装 out 变量。
// 原因是 GS 的输入天然是数组（一个图元有多个顶点），
// 写成 `in VS_OUT { ... } gs_in[];` 比 `in vec3 vNormal[];` 成组管理更清晰，
// 加字段时也不用同时改三处声明。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

out VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec2 uv;
} vs_out;

uniform mat4 uModel;

void main() {
    vs_out.worldPos = vec3(uModel * vec4(aPos, 1.0));
    vs_out.normal   = mat3(transpose(inverse(uModel))) * aNormal;
    vs_out.uv       = aUV;
    // 故意不写 gl_Position：交给几何着色器。
}
