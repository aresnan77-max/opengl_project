#version 460 core
// deferred_lighting.frag —— L39：延迟渲染的光照 pass。
//
// ── 它凭什么更快 ───────────────────────────────────────────────
// 前向渲染里，一个像素被 K 个物体先后覆盖，光照就要算 K 遍，其中 K-1
// 遍的结果最后被深度测试丢掉（这叫 overdraw，重复着色）。物体越多、
// 越互相遮挡，浪费越大。
//
// 延迟渲染让几何 pass 先靠深度测试把「每个像素最终可见的表面是谁」
// 定下来，光照只对**每个像素算一次**。于是着色开销从
//     O(像素 × 覆盖层数 × 光源数)
// 降到
//     O(像素 × 光源数)
// 场景越复杂、光源越多，差距越大。这正是本课要用数字键 1/2 对比的。
//
// ── 它的代价（延迟渲染的四个硬伤）─────────────────────────────
// 1. 透明物体做不了。G-Buffer 每像素只能存一个表面，半透明需要多层。
//    工业界的解法是「延迟画不透明 + 前向画透明」的混合管线。
// 2. MSAA 很别扭。硬件 MSAA 作用在几何光栅化阶段，而延迟渲染的着色
//    发生在之后，需要多重采样 G-Buffer 才能正确解析，代价极高。
//    所以延迟管线普遍改用后处理抗锯齿（FXAA / SMAA / TAA）。
// 3. 材质模型被 G-Buffer 布局锁死。所有物体必须能用同一套通道描述，
//    想加一种特殊材质就得加通道或者塞标记位。
// 4. 带宽压力大（见 gbuffer.frag 的算账）。低端设备和移动端上，这一项
//    经常直接把延迟渲染的收益吃光——这也是移动端偏爱 Forward+ 的原因，
//    下一课 L40 就讲它。

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D gPosition;
uniform sampler2D gNormal;
uniform sampler2D gAlbedoSpec;

// 光源用 SSBO 传（L34 学的东西直接派上用场）。UBO 有 16 KB 的典型上限，
// 存不下几百个光源；SSBO 上限是显存级别的，且支持运行时变长数组。
struct Light {
    vec4 posRadius;   // xyz = 世界位置, w = 影响半径
    vec4 color;       // rgb = 颜色 × 强度
};
layout (std430, binding = 0) readonly buffer LightBuffer {
    Light lights[];
};

uniform int   uLightCount;
uniform vec3  uCamPos;
uniform float uAmbient;

void main() {
    vec4 posSample = texture(gPosition, vUV);

    // 背景像素：几何 pass 没碰过它，alpha 还是清屏时的 0。
    // 不加这个判断的话，背景会被当成世界原点的一个表面来着色，
    // 结果是天空被点亮成一片诡异的颜色——延迟渲染最典型的新手 bug。
    if (posSample.a < 0.5) {
        FragColor = vec4(0.02, 0.02, 0.03, 1.0);
        return;
    }

    vec3  fragPos = posSample.rgb;
    vec3  N       = normalize(texture(gNormal, vUV).rgb);
    vec4  albedoSpec = texture(gAlbedoSpec, vUV);
    vec3  albedo  = albedoSpec.rgb;
    float specStrength = albedoSpec.a;

    vec3 V = normalize(uCamPos - fragPos);
    vec3 lighting = albedo * uAmbient;

    for (int i = 0; i < uLightCount; ++i) {
        vec3  lightPos = lights[i].posRadius.xyz;
        float radius   = lights[i].posRadius.w;
        vec3  lightCol = lights[i].color.rgb;

        vec3  toLight = lightPos - fragPos;
        float dist    = length(toLight);

        // 半径截断：超出影响范围直接跳过。这不只是省算力，更是延迟渲染
        // 里「光体积」优化的思想雏形——真正的实现会用光源包围球做几何
        // 绘制（或分块剔除，见 L40），让每个光源只触碰它真正照到的像素。
        // 注意这是**动态分支**：同一个 warp 里的像素若走向不同分支，
        // 两条路都得执行（线程发散，L33 讲过），所以收益不如剔除来得干脆。
        if (dist > radius) continue;

        vec3 L = toLight / max(dist, 1e-4);

        float diff = max(dot(N, L), 0.0);

        vec3  H    = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0) * specStrength;

        // 物理衰减是 1/d²，但纯粹的平方衰减在 d→0 时会爆掉，且在半径
        // 边缘不为零会形成硬边。这里用带常数项的分母 + 平滑窗函数，
        // 让光照在半径处自然收敛到 0。
        float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
        float window      = pow(clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0), 2.0);
        attenuation      *= window;

        lighting += (albedo * diff + vec3(spec)) * lightCol * attenuation;
    }

    // 光源一多就很容易超过 1.0，这里做一次 Reinhard 压一下再做 gamma。
    // 完整的 HDR 流程（浮点中间缓冲 + 曝光 + 色调映射）见 L41/L42。
    lighting = lighting / (lighting + vec3(1.0));
    FragColor = vec4(pow(lighting, vec3(1.0 / 2.2)), 1.0);
}
