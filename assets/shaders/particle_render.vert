#version 460 core
// particle_render.vert —— L34：顶点着色器**直接从 SSBO 读顶点数据**。
//
// 这是本课最值得注意的地方：整个绘制过程**没有 VBO、没有顶点属性**。
// CPU 侧只调用 glDrawArrays(GL_POINTS, 0, N)，顶点着色器靠 gl_VertexID
// 去 SSBO 里索引自己那一份数据。
//
// 这种「用 ID 索引缓冲」的思路是 GPU-Driven 渲染的核心：
//   * 数据始终留在显存里，计算着色器改完渲染就能直接用，无需回读 CPU；
//   * 顶点布局不再由 VAO 描述，而是由着色器里的结构体声明，灵活得多。
// 代价是失去了顶点属性的自动类型转换与缓存优化，需要自己保证布局一致。

struct Particle {
    vec4 position;
    vec4 velocity;
};

// 与 particle_update.comp 完全相同的声明与 binding，读的是同一块显存。
layout (std430, binding = 0) buffer ParticleBuffer {
    Particle particles[];
};

out vec3 vColor;

uniform mat4  uView;
uniform mat4  uProjection;
uniform float uPointSize;

void main() {
    Particle p = particles[gl_VertexID];

    // 按速度大小上色：慢=青蓝，快=橙黄，直观看出力场的强弱分布。
    float speed = length(p.velocity.xyz);
    vColor = mix(vec3(0.15, 0.55, 0.95), vec3(1.0, 0.65, 0.15),
                 clamp(speed / 6.0, 0.0, 1.0));
    // 生命值当亮度，让重生的粒子有淡入效果。
    vColor *= clamp(p.velocity.w, 0.15, 1.0);

    vec4 viewPos = uView * vec4(p.position.xyz, 1.0);
    gl_Position  = uProjection * viewPos;

    // 透视点精灵：近处的点大、远处的点小。除以观察空间深度即可。
    gl_PointSize = uPointSize / max(-viewPos.z, 0.5);
}
