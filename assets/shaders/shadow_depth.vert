#version 460 core
// shadow_depth.vert —— 阴影贴图的「深度 pass」顶点着色器（L26 使用）。
//
// 深度 pass 做的事只有一件：站在**光源的位置**把场景画一遍，
// 只记录「每个方向上最近的表面有多远」。这张深度图就是阴影贴图。
//
// 关键点：这里的 uLightSpaceMatrix = 光源投影矩阵 × 光源视图矩阵。
//   * 定向光（本课）用**正交投影**：定向光没有位置，光线互相平行，
//     透视投影会错误地让光线发散。
//   * 点光源/聚光灯用透视投影（见 L27）。
//
// 正交投影的范围（near/far/left/right/...）决定了阴影的覆盖区域与精度：
//   范围越大 → 同样分辨率下每个纹素覆盖的世界空间面积越大 → 阴影越糊、
//   自遮挡瑕疵越明显。因此实际引擎会做 CSM（级联阴影）把范围切成几段。
//
// 注意这个 pass **不需要** 法线、UV、切线：只写深度，什么颜色都不算。
// 光栅化 + 深度测试会自动完成「取最近」的工作。

layout (location = 0) in vec3 aPos;

uniform mat4 uModel;
uniform mat4 uLightSpaceMatrix;

void main() {
    gl_Position = uLightSpaceMatrix * uModel * vec4(aPos, 1.0);
}
