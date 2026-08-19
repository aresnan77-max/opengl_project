#version 460 core
// gbuffer.vert —— L39：延迟渲染几何 pass 的顶点着色器。
//
// 几何 pass 的顶点着色器和前向渲染的完全一样：把顶点变换到裁剪空间，
// 顺便把「片元着色需要的原始材质属性」插值下去。区别全在片元着色器：
// 前向渲染在那里算光照，几何 pass 在那里把属性**写进多张纹理**。
//
// 注意这里输出的是**世界空间**的位置和法线。也可以选择存视图空间
// （SSAO 那类屏幕空间效果更喜欢视图空间，L41 会用到），两种都对，
// 关键是光照 pass 必须按同一个空间解释这些数据。

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
// 法线矩阵 = transpose(inverse(mat3(model)))。非等比缩放时直接用 mat3(model)
// 会让法线偏离表面，本课的物体有非等比缩放，所以必须传这个矩阵。
uniform mat3 uNormalMatrix;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;

void main() {
    vec4 world = uModel * vec4(aPos, 1.0);

    vWorldPos = world.xyz;
    vNormal   = uNormalMatrix * aNormal;
    vUV       = aUV;

    gl_Position = uProjection * uView * world;
}
