#version 460 core
// explode.geom —— 沿面法线把每个三角形整体推出去（「爆炸」效果，L22 使用）。
//
// 管线位置：顶点着色器 → **几何着色器** → 光栅化 → 片元着色器。
// 几何着色器一次处理**一个完整图元**，可以改动它、丢弃它、或者复制出多个。
// 这是可编程管线里唯一能「凭空造出顶点」的阶段（不算细分着色器）。
//
// 两条声明决定了 GS 的输入输出形态：
//   layout (triangles) in;                      → 每次调用拿到 3 个顶点
//   layout (triangle_strip, max_vertices = 3) out;  → 最多吐出 3 个顶点
// max_vertices 必须是**编译期常量且不能超过实际输出量**，
// 驱动会据此分配输出缓冲。写小了会被截断（图元缺失），
// 写得过大则会显著降低 GS 的并行度 —— 这是 GS 性能差的主要原因之一。
//
// 为什么爆炸能「整块散开」而不是把网格撕开：
//   平移是按**图元**而不是按顶点算的 —— 同一个三角形的 3 个顶点
//   共享同一个 offset，所以三角形保持形状完整，只是整体挪了位置。
//   相邻三角形因为面法线不同，挪的方向不同，于是网格自然裂开成碎片。
//
// 性能提醒（比效果更值得记住）：
//   几何着色器在现代 GPU 上普遍很慢 —— 它破坏了顶点着色器那种
//   「一进一出、完全并行」的模型，需要可变长度的输出缓冲和图元重组。
//   实际项目里，法线可视化用它做调试没问题，但要生成大量几何
//   （草地、粒子）应优先考虑实例化（见 L23）或计算着色器。

layout (triangles) in;
layout (triangle_strip, max_vertices = 3) out;

in VS_OUT {
    vec3 worldPos;
    vec3 normal;
    vec2 uv;
} gs_in[];

// 输出变量名与 lit.frag 的 in 变量一一对应 ——
// 插入 GS 之后，片元着色器的「上游」就从 VS 变成了 GS，
// 但只要名字和类型对得上，lit.frag 完全不需要修改。
out vec3 vFragPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4  uView;
uniform mat4  uProjection;
uniform float uMagnitude;   // 沿面法线推出的距离（0 = 完整模型）

// 用三角形的两条边做叉积得到面法线。
// 顶点顺序（绕行方向）决定叉积的朝向：本项目的几何体从外部看是 CCW，
// 因此 cross(b-a, c-a) 指向模型外部 —— 正好是我们想要的爆炸方向。
vec3 faceNormal() {
    vec3 a = gs_in[1].worldPos - gs_in[0].worldPos;
    vec3 b = gs_in[2].worldPos - gs_in[0].worldPos;
    return normalize(cross(a, b));
}

void main() {
    vec3 offset = faceNormal() * uMagnitude;

    for (int i = 0; i < 3; ++i) {
        vFragPos = gs_in[i].worldPos + offset;
        vNormal  = gs_in[i].normal;
        vUV      = gs_in[i].uv;
        gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
        // EmitVertex：把当前这组 out 变量的**快照**写进输出流。
        // 之后再改 vFragPos 不会影响已经发射的顶点。
        EmitVertex();
    }
    // EndPrimitive：结束当前 strip。只有一个三角形时可以省略
    // （GS 结束时会隐式收尾），但显式写出来在输出多个图元时是必需的，
    // 养成习惯不吃亏。
    EndPrimitive();
}
