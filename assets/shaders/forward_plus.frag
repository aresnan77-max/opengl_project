#version 460 core
// forward_plus.frag —— L40：只遍历本 tile 光源名单的前向着色。
//
// 和 forward_lights.frag（L39 的纯前向版本）对比着看，差别只有一行半：
//   纯前向  ：for (i = 0; i < uLightCount; ++i)          遍历全场光源
//   Forward+：for (k = 0; k < tileCount;   ++k)          只遍历本 tile 名单
//              uint i = tileLightIndices[base + k];
//
// 就这么点改动，多光源场景的着色开销从「像素 × 全部光源」降到
// 「像素 × 本地光源」。典型场景里一个 tile 只被几个光源照到，即使全场
// 有上千个光源也不影响单个像素的开销。
//
// ── 片元怎么知道自己属于哪个 tile ────────────────────────────────
// gl_FragCoord.xy 是片元的窗口坐标（像素为单位，左下原点），除以分块
// 尺寸再取整就是 tile 坐标。注意这必须与计算着色器里的分块方式**完全
// 一致**：同样的 16、同样的原点。差一个像素或者 Y 轴翻转，就会取到邻居
// tile 的名单，表现为画面上出现规则的方格状光照错误——这是 Forward+
// 最典型的调试现场。
//
// ── 为什么它比延迟渲染更适合某些场景 ──────────────────────────────
//   - 透明物体能正常参与（前向着色，不依赖 G-Buffer 的单层限制）
//   - 硬件 MSAA 直接可用（着色发生在光栅化阶段内）
//   - 每个物体可以用完全不同的材质模型，不受 G-Buffer 布局约束
//   - 不需要 G-Buffer，省下每帧几十 MB 的读写带宽（移动端的决定性优势）
// 代价是它依赖深度预 pass，几何要提交两遍；而且没有解决 overdraw
// 的着色浪费——所以深度预 pass 之后必须配合 depth mask 关闭 + 深度
// 测试，让每个像素只被着色一次（见 main.cpp 的说明）。

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

const uint kMaxLightsPerTile = 256u;   // 必须与 light_cull.comp 一致

struct Light {
    vec4 posRadius;
    vec4 color;
};

layout (std430, binding = 0) readonly buffer LightBuffer {
    Light lights[];
};
layout (std430, binding = 1) readonly buffer TileLightBuffer {
    uint tileLightIndices[];
};
layout (std430, binding = 2) readonly buffer TileCountBuffer {
    uint tileLightCount[];
};

uniform sampler2D uAlbedoTex;
uniform vec3  uTint;
uniform float uSpecular;

uniform vec3  uCamPos;
uniform float uAmbient;
uniform ivec2 uTileCount;
uniform int   uTileSize;
uniform int   uLightCount;     // 纯前向模式用
uniform int   uMode;           // 0=纯前向 1=Forward+ 2=tile 光源数热力图

/// 把 [0,1] 的比例映射成蓝→青→绿→黄→红的热力图配色。
vec3 heatmap(float t) {
    t = clamp(t, 0.0, 1.0);
    return clamp(vec3(smoothstep(0.5, 0.9, t) + t * 0.3,
                      t < 0.5 ? smoothstep(0.0, 0.5, t) : smoothstep(1.0, 0.6, t),
                      1.0 - smoothstep(0.1, 0.6, t)),
                 0.0, 1.0);
}

/// 单个光源的 Blinn-Phong 贡献。公式与 L39 的两个着色器保持一致，
/// 这样三条路径（前向 / 延迟 / Forward+）的画面才具备可比性。
vec3 shadeLight(uint i, vec3 albedo, vec3 N, vec3 V) {
    const vec3  lightPos = lights[i].posRadius.xyz;
    const float radius   = lights[i].posRadius.w;
    const vec3  lightCol = lights[i].color.rgb;

    const vec3  toLight = lightPos - vWorldPos;
    const float dist    = length(toLight);
    if (dist > radius) return vec3(0.0);

    const vec3  L    = toLight / max(dist, 1e-4);
    const float diff = max(dot(N, L), 0.0);

    const vec3  H    = normalize(L + V);
    const float spec = pow(max(dot(N, H), 0.0), 32.0) * uSpecular;

    float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
    attenuation *= pow(clamp(1.0 - pow(dist / radius, 4.0), 0.0, 1.0), 2.0);

    return (albedo * diff + vec3(spec)) * lightCol * attenuation;
}

void main() {
    // 片元 → tile 坐标 → tile 索引。分块方式必须与计算着色器完全一致。
    const ivec2 tileID = ivec2(gl_FragCoord.xy) / uTileSize;
    const int tileIndex = clamp(tileID.y, 0, uTileCount.y - 1) * uTileCount.x
                        + clamp(tileID.x, 0, uTileCount.x - 1);
    const uint localCount = tileLightCount[tileIndex];

    if (uMode == 2) {
        // 热力图：直接把「这个 tile 命中了几个光源」画出来。
        // 这是 Forward+ 最有价值的可视化——一眼就能看出剔除有没有生效、
        // 哪些区域的光源过度堆叠、名单有没有接近溢出。
        const float t = float(localCount) / float(kMaxLightsPerTile);
        // 用 sqrt 拉伸低端，让常见的「几个光源」也能看出层次。
        FragColor = vec4(heatmap(sqrt(t)), 1.0);
        return;
    }

    const vec3 albedo = texture(uAlbedoTex, vUV).rgb * uTint;
    const vec3 N      = normalize(vNormal);
    const vec3 V      = normalize(uCamPos - vWorldPos);

    vec3 lighting = albedo * uAmbient;

    if (uMode == 0) {
        // 纯前向：遍历全场光源。
        for (int i = 0; i < uLightCount; ++i) {
            lighting += shadeLight(uint(i), albedo, N, V);
        }
    } else {
        // Forward+：只遍历本 tile 的名单。
        const uint base = uint(tileIndex) * kMaxLightsPerTile;
        for (uint k = 0u; k < localCount; ++k) {
            lighting += shadeLight(tileLightIndices[base + k], albedo, N, V);
        }
    }

    lighting = lighting / (lighting + vec3(1.0));
    FragColor = vec4(pow(lighting, vec3(1.0 / 2.2)), 1.0);
}
