#version 460 core
// shadow_map.frag —— 阴影贴图的查表、偏移与 PCF（L26 使用）。
//
// -----------------------------------------------------------------------------
// 一、坐标变换：从 clip 空间到纹理坐标
// -----------------------------------------------------------------------------
//   proj = lightSpacePos.xyz / lightSpacePos.w;   // → NDC，范围 [-1,1]
//   proj = proj * 0.5 + 0.5;                      // → [0,1]，可当 UV 用
// 深度图里存的值也是 [0,1]（深度缓冲的范围），所以 proj.z 可以直接和
// 采样出来的深度比较。这两个「都是 [0,1]」不是巧合，是刻意对齐的。
//
// -----------------------------------------------------------------------------
// 二、阴影失真（shadow acne）与偏移（bias）
// -----------------------------------------------------------------------------
// 深度图分辨率有限：一个纹素覆盖世界空间里一小片区域，整片区域共用
// **同一个深度值**。当表面相对光线倾斜时，这片区域内真实深度是渐变的，
// 于是一半像素会算出「我比记录的深度更远」→ 误判为阴影。
// 结果就是密密麻麻的条纹（摩尔纹状），俗称 shadow acne。
//
// 解法是给比较加一点余量（bias）：
//   * 固定 bias：简单，但倾斜面需要的余量远大于正对面。
//     取大了会 peter-panning（阴影脱离物体、像悬空），取小了消不掉条纹。
//   * 斜率 bias：bias = max(k * (1 - dot(N, L)), floor)。
//     越倾斜给越多，这是工程上的标准做法。
//   * 前脸剔除（glCullFace(GL_FRONT)）画深度图：让记录的深度是物体背面，
//     从根上避开自遮挡。缺点是只适用于闭合实体（薄墙会漏）。
// 本课把前两种做成开关，第三种在 main.cpp 里作为独立开关演示。
//
// -----------------------------------------------------------------------------
// 三、PCF（Percentage-Closer Filtering）
// -----------------------------------------------------------------------------
// 硬阴影的锯齿来自「一个像素只做一次 0/1 判定」。
// PCF 把周围 N×N 个纹素各判定一次再取平均，得到 0~1 的连续遮蔽率，
// 边缘因此柔化。注意这是**采样多次比较结果再平均**，
// 而不是「先把深度图模糊再比较」—— 后者是错的（深度不能线性平均）。
// 成本是 N² 次纹理采样，3×3 = 9 次通常是性价比拐点。
//
// -----------------------------------------------------------------------------
// 四、超出光锥范围的处理
// -----------------------------------------------------------------------------
// 正交投影范围之外的片元，proj.z 会 > 1.0。若不处理，采样会被
// CLAMP 到边缘值，导致远处出现一大片错误的阴影。
// 两道保险：(a) proj.z > 1.0 时直接返回「不在阴影里」；
//          (b) 深度纹理用 GL_CLAMP_TO_BORDER + 边框值 1.0（在 main.cpp 设置）。

in VS_OUT {
    vec3 fragPos;
    vec3 normal;
    vec2 uv;
    vec4 lightSpacePos;
} fs_in;

out vec4 FragColor;

uniform sampler2D uShadowMap;   // 单元 0：光空间深度图
uniform sampler2D uDiffuseMap;  // 单元 1：地面/物体的漫反射贴图

uniform vec3 uLightDir;         // 指向光源的方向（已归一化，世界空间）
uniform vec3 uLightColor;
uniform vec3 uViewPos;
uniform vec3 uObjectColor;
uniform bool uUseTexture;

uniform int   uBiasMode;        // 0=无偏移 1=固定 2=按斜率
uniform float uBiasScale;       // 偏移量整体缩放（+/- 调节）
uniform int   uPCFRadius;       // 0=硬阴影 1=3x3 2=5x5 ...
uniform int   uDebugView;       // 0=光照 1=阴影因子灰度 2=光空间深度

float computeShadow(vec3 N, vec3 L, out vec3 projCoords) {
    // --- 透视除法 + 映射到 [0,1]
    vec3 proj = fs_in.lightSpacePos.xyz / fs_in.lightSpacePos.w;
    proj = proj * 0.5 + 0.5;
    projCoords = proj;

    // 超出光源视锥的远端：当作完全受光，避免远处整片变黑。
    if (proj.z > 1.0) return 0.0;

    float currentDepth = proj.z;

    // --- 偏移
    float bias = 0.0;
    if (uBiasMode == 1) {
        bias = 0.005 * uBiasScale;
    } else if (uBiasMode == 2) {
        // 倾斜面给更多余量。0.05 是上限，0.005 是地板值。
        bias = max(0.05 * (1.0 - dot(N, L)), 0.005) * uBiasScale;
    }

    // --- PCF
    // textureSize 拿到深度图分辨率，倒数即「一个纹素在 UV 上的跨度」。
    // 用它做步长，PCF 的模糊半径才与分辨率无关。
    vec2 texelSize = 1.0 / vec2(textureSize(uShadowMap, 0));
    float shadow = 0.0;
    float samples = 0.0;
    for (int x = -uPCFRadius; x <= uPCFRadius; ++x) {
        for (int y = -uPCFRadius; y <= uPCFRadius; ++y) {
            float closest = texture(uShadowMap, proj.xy + vec2(x, y) * texelSize).r;
            // 「我比光记录的最近深度更远」→ 被挡住。
            shadow  += (currentDepth - bias > closest) ? 1.0 : 0.0;
            samples += 1.0;
        }
    }
    return shadow / samples;
}

void main() {
    vec3 N = normalize(fs_in.normal);
    vec3 L = normalize(uLightDir);

    vec3 projCoords;
    float shadow = computeShadow(N, L, projCoords);

    if (uDebugView == 1) {
        // 阴影因子：白 = 全阴影，黑 = 全受光。
        // 条纹状的噪点就是 shadow acne，在这个视图下最容易看清。
        FragColor = vec4(vec3(shadow), 1.0);
        return;
    }
    if (uDebugView == 2) {
        // 当前片元在光空间的深度。同一深度的区域颜色一致 ——
        // 可以直观确认光源朝向和正交范围是否合理。
        FragColor = vec4(vec3(projCoords.z), 1.0);
        return;
    }

    vec3 albedo = uUseTexture ? texture(uDiffuseMap, fs_in.uv).rgb : uObjectColor;

    vec3 V = normalize(uViewPos - fs_in.fragPos);
    vec3 H = normalize(L + V);

    vec3  ambient  = 0.18 * albedo;
    float diff     = max(dot(N, L), 0.0);
    vec3  diffuse  = diff * albedo * uLightColor;
    float spec     = pow(max(dot(N, H), 0.0), 64.0);
    vec3  specular = 0.25 * spec * uLightColor;

    // 阴影只削减直接光（漫反射 + 高光），环境光必须保留 ——
    // 否则阴影里会是纯黑，看起来像贴图缺失而不是阴影。
    FragColor = vec4(ambient + (1.0 - shadow) * (diffuse + specular), 1.0);
}
