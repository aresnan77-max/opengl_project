#version 460 core
// cubemap.vert —— L31：把立方体的局部坐标当作方向，渲染立方体贴图的 6 个面。
//
// IBL 预计算需要"逐面渲染一个立方体"：用一个 90° FOV、朝向 6 个轴的相机，
// 把结果写进 cubemap 的每一面。片元着色器需要知道当前片元对应的**方向**，
// 而以原点为中心的立方体，其顶点局部坐标恰好就是从中心指向该点的方向。
// 所以这里把未经变换的 aPos 直接传给片元着色器作采样方向。

layout (location = 0) in vec3 aPos;

out vec3 vLocalPos;

uniform mat4 uProjection;   // perspective(90°, aspect=1, ...)
uniform mat4 uView;         // 6 个面各一个 lookAt

void main() {
    vLocalPos = aPos;
    gl_Position = uProjection * uView * vec4(aPos, 1.0);
}
