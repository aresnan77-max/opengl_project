#version 460 core
// skybox.vert —— 天空盒（L21 使用）。
//
// 天空盒的三个技巧全在这个文件里：
//
// 1) 立方体的**局部坐标就是采样方向**。
//    立方体贴图不用 UV，而是用一个从原点出发的三维方向向量采样。
//    以原点为中心的立方体，其顶点坐标 (x,y,z) 天然就是该顶点的方向，
//    所以直接把 aPos 传给片元着色器当方向用即可。
//
// 2) 剥掉 view 矩阵的**平移**分量。
//    天空无限远，相机走多远都不该「靠近」它，只有转头才改变所见。
//    mat4 → mat3 → mat4 的转换正好丢弃第 4 列（平移），只留旋转。
//
// 3) 把深度强行写成最远。
//    透视除法后 gl_Position.z / gl_Position.w 就是 NDC 深度。
//    令 z = w，则结果恒为 1.0 —— 也就是深度缓冲的最远值。
//    配合 glDepthFunc(GL_LEQUAL)（而不是默认的 GL_LESS），
//    天空盒就能在「最后绘制」的同时被所有实体几何正确遮挡。
//    这样做的好处是：屏幕上已经被物体占据的像素会直接被深度测试
//    丢弃，天空盒的片元着色器一次都不会为它们执行 —— 比「先画天空盒」
//    省下大量无用的填充。

layout (location = 0) in vec3 aPos;

out vec3 vDirection;

uniform mat4 uView;         // 已在 CPU 侧剥离平移
uniform mat4 uProjection;

void main() {
    vDirection = aPos;
    vec4 clip  = uProjection * uView * vec4(aPos, 1.0);
    // 技巧 3：令 z == w，使 NDC 深度恒为 1.0（最远平面）。
    gl_Position = vec4(clip.xy, clip.w, clip.w);
}
