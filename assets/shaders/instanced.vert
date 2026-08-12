#version 460 core
// instanced.vert —— 实例化数组（instanced array）版本（L23 使用）。
//
// 核心机制只有一句话：
//   顶点属性可以按**实例**推进，而不是按**顶点**推进。
//   glVertexAttribDivisor(loc, 1) 就是在说「这个属性每画完 1 个实例
//   才前进一格」，于是同一个实例内的所有顶点读到同一个值。
//   divisor = 0（默认）则是每个顶点前进一格 —— 也就是普通顶点属性。
//
// 属性槽位的分配（本项目 Mesh 固定占用 0~4）：
//   0 位置 / 1 法线 / 2 UV / 3 切线 / 4 副切线   ← 逐顶点
//   5..8 实例模型矩阵                            ← 逐实例
//
// 为什么 mat4 要占 4 个槽位：
//   顶点属性的粒度是 vec4，一个 mat4 = 4 个 vec4。
//   声明 `layout (location = 5) in mat4` 时，GL 会**隐式**占用 5、6、7、8。
//   CPU 侧必须为这 4 个槽位分别调用 glEnableVertexAttribArray +
//   glVertexAttribPointer + glVertexAttribDivisor —— 这是本课最容易漏的一步：
//   只配了 location 5 的话，矩阵的后三行是垃圾数据，物体会诡异地被拉伸或消失。
//
// 属性总数是有上限的（GL_MAX_VERTEX_ATTRIBS，保证至少 16）。
// 这里 0~8 共用掉 9 个，仍有余量；但如果每个实例还要带颜色、UV 偏移等，
// 就要开始算账了 —— 数据量再大就该换 SSBO / 纹理缓冲了。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
// 逐实例：完整的模型矩阵（含平移、旋转、缩放）。
layout (location = 5) in mat4 aInstanceModel;

out vec3 vFragPos;
out vec3 vNormal;
out vec2 vUV;

uniform mat4 uView;
uniform mat4 uProjection;

void main() {
    vFragPos = vec3(aInstanceModel * vec4(aPos, 1.0));
    // 注意：这里用 mat3(aInstanceModel) 而不是逆转置。
    // 逆矩阵在顶点着色器里是**很贵**的运算（每个顶点算一次 4x4 求逆），
    // 而本课的实例矩阵只含**均匀**缩放 —— 均匀缩放下 mat3(model) 变换
    // 法线只会改变长度不会改变方向，归一化后完全正确。
    // 需要非均匀缩放时，正确做法是在 CPU 侧预先算好法线矩阵，
    // 再作为另一个逐实例属性传进来，而不是在 GPU 上求逆。
    vNormal  = normalize(mat3(aInstanceModel) * aNormal);
    vUV      = aUV;
    gl_Position = uProjection * uView * vec4(vFragPos, 1.0);
}
