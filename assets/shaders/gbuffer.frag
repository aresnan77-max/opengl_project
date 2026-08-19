#version 460 core
// gbuffer.frag —— L39：把表面属性写进多张纹理（MRT）。
//
// ── 这一课的核心：一次绘制，多个输出 ───────────────────────────────
// 片元着色器可以声明多个 out 变量，每个用 layout(location = i) 绑到
// 帧缓冲的第 i 个颜色附件（glDrawBuffers 数组的第 i 项）。于是一遍
// 几何绘制就能同时填满位置图、法线图、颜色图。
//
// 这里不做任何光照计算——延迟渲染的全部意义就是把「算表面属性」和
// 「算光照」拆成两个 pass。几何 pass 的开销只与场景复杂度有关，
// 光照 pass 的开销只与屏幕像素数和光源数有关，两者彻底解耦。
//
// ── G-Buffer 的成本意识 ─────────────────────────────────────────
// 每个像素都要写下面这些字节，1920×1080 下：
//   gPosition   RGBA16F = 8 B/px  →  约 15.8 MB
//   gNormal     RGBA16F = 8 B/px  →  约 15.8 MB
//   gAlbedoSpec RGBA8   = 4 B/px  →  约  7.9 MB
// 合计约 40 MB **每帧写一遍、光照 pass 再读一遍**。这就是延迟渲染的
// 代价：省下了重复着色，换来了巨大的显存带宽压力。真实引擎会拼命压缩
// G-Buffer：法线用八面体编码存两个通道、位置干脆不存而是从深度缓冲
// 反推（deferred 的标准做法，省掉整张 RGBA16F）、粗糙度/金属度打包
// 进同一个 RGBA8。本课为了直观才铺开存。
//
// ── 常见陷阱 ───────────────────────────────────────────────────
// 1. 位置和法线**不能**用 RGBA8。RGBA8 只有 [0,1] 且 8 位精度，世界
//    坐标存进去会被截断成一团糊。必须用浮点格式（RGBA16F 起）。
// 2. G-Buffer 纹理的过滤方式要设成 GL_NEAREST。全屏 pass 是 1:1 采样，
//    线性插值本身不会出错，但一旦做半分辨率之类的优化，插值出来的
//    「平均法线 / 平均位置」是没有物理意义的垃圾值。
// 3. 忘了 glDrawBuffers 声明多个输出，location 1、2 会被静默丢弃——
//    表现为除第一张 G-Buffer 外全黑，而且不报任何 GL 错误。

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

// 三个输出对应三个颜色附件。location 必须与 glDrawBuffers 的顺序一致。
layout (location = 0) out vec4 gPosition;    // rgb = 世界坐标
layout (location = 1) out vec4 gNormal;      // rgb = 世界法线
layout (location = 2) out vec4 gAlbedoSpec;  // rgb = 漫反射颜色, a = 高光强度

uniform sampler2D uAlbedoTex;
uniform vec3  uTint;        // 与贴图相乘，让每个物体颜色不同
uniform float uSpecular;    // 高光强度，塞进 albedo 图的 alpha 通道

void main() {
    vec3 albedo = texture(uAlbedoTex, vUV).rgb * uTint;

    gPosition   = vec4(vWorldPos, 1.0);
    // 插值会破坏单位长度，必须重新归一化后再存。
    gNormal     = vec4(normalize(vNormal), 1.0);
    gAlbedoSpec = vec4(albedo, uSpecular);
}
