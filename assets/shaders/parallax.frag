#version 460 core
// parallax.frag —— 视差贴图三级演进：简单视差 → 陡峭视差 → POM（L25 使用）。
//
// 法线贴图的短板：它只改「着色」。凸起不会挡住后面的凹陷，
// 于是贴近了斜看，整个立体感瞬间崩塌成一张贴纸。
// 视差贴图补的就是这一点 —— 它改的是「采样哪个 UV」。
//
// -----------------------------------------------------------------------------
// 一、高度图 vs 深度图（本课最容易踩的坑）
// -----------------------------------------------------------------------------
// 视差算法的推导全都基于**深度图**：值越大 = 表面越往里凹。
// 而本项目 assets/textures/texgen/height.png 是**高度图**：
// 砖面 h≈0.75~1.0（凸出），灰缝 h≈0.15（凹陷）。
// 所以必须先取反：depth = 1.0 - height。
// 忘了取反的症状：砖缝看起来鼓出来、砖面凹下去，整个凹凸反向。
//
// -----------------------------------------------------------------------------
// 二、简单视差（Parallax Mapping）
// -----------------------------------------------------------------------------
//   offset = V.xy / V.z * depth(uv) * scale;   uv' = uv - offset;
// 只采样一次。假设「表面在这一点的深度就代表整条视线路径的深度」——
// 这个假设在深度变化平缓时还行，在陡峭处完全错误，
// 表现为凹凸边缘剧烈扭曲、图案「游动」。
// 除以 V.z 在掠射角下会趋于无穷，很多实现干脆不除（Parallax with Offset
// Limiting），代价是掠射角下视差不足，但比爆掉好。
//
// -----------------------------------------------------------------------------
// 三、陡峭视差（Steep Parallax）
// -----------------------------------------------------------------------------
// 把「一次猜测」换成「沿视线分层步进的光线求交」：
// 从表面(层深 0)开始，每步前进固定的 UV 增量与固定的层深增量，
// 直到「当前层深 > 该处贴图深度」，说明视线已经钻进了高度场里面。
// 相交精度取决于层数，层数不足会出现明显的**阶梯状分层**。
// 优化：掠射角需要的步数更多 → 用 mix() 按 V.z 动态决定层数。
//
// -----------------------------------------------------------------------------
// 四、POM（Parallax Occlusion Mapping）
// -----------------------------------------------------------------------------
// 在陡峭视差找到的「跨过交点的那一步」上，用前后两步的深度差做**线性插值**，
// 把交点位置补到亚层精度。一行代码就消掉了阶梯感，是性价比最高的一步。
//
// -----------------------------------------------------------------------------
// 五、视差自阴影
// -----------------------------------------------------------------------------
// 交点找到后，再从交点沿**光线方向**向外步进：若途中有更高的表面挡住，
// 说明该点处于凸起的背光侧 → 变暗。这是法线贴图完全做不到的效果，
// 也是让砖缝真正「有深度」的关键一笔。
//
// 常见陷阱：
//   1. 偏移后的 UV 会跑出 [0,1]。平铺(GL_REPEAT)时表现为边缘图案错位，
//      不平铺时会拉伸出条纹。业界做法是 discard 越界像素（本课按 5 切换）。
//   2. heightScale 调太大 → 交点求解失败，出现「熔化」「拖影」。
//      经验值 0.05~0.1，本课默认 0.06。
//   3. 视差改变了 UV，法线贴图必须用**同一个偏移后的 UV** 采样，
//      否则光照与几何错位。
//   4. 视差不改变深度缓冲，所以物体轮廓仍然是平的 ——
//      真正修好轮廓需要 Displacement Mapping（真位移几何）。

in VS_OUT {
    vec3 fragPos;
    vec2 uv;
    vec3 tangentLightPos;
    vec3 tangentViewPos;
    vec3 tangentFragPos;
} fs_in;

out vec4 FragColor;

uniform sampler2D uNormalMap;   // 单元 0
uniform sampler2D uHeightMap;   // 单元 1（高度图，使用时取反成深度）

uniform vec3  uLightColor;
uniform int   uMode;            // 0=关闭 1=简单 2=陡峭 3=POM
uniform float uHeightScale;
uniform bool  uSelfShadow;
uniform bool  uDiscardOutside;
uniform bool  uShowUVOffset;    // 调试：把 UV 偏移量画成颜色

// 深度 = 1 - 高度。整个文件只在这里做一次取反，其余逻辑全按深度语义写。
float depthAt(vec2 uv) {
    return 1.0 - texture(uHeightMap, uv).r;
}

// --- 简单视差：一次采样 -------------------------------------------------------
vec2 parallaxSimple(vec2 uv, vec3 V) {
    float d = depthAt(uv);
    // 除以 V.z：掠射角下偏移放大。max 防止除零。
    vec2 p = V.xy / max(V.z, 0.05) * (d * uHeightScale);
    return uv - p;
}

// --- 陡峭视差 / POM：分层求交 -------------------------------------------------
vec2 parallaxSteep(vec2 uv, vec3 V, bool interpolate) {
    // 视线越斜，穿过高度场的路径越长，需要越多层。
    const float minLayers = 8.0;
    const float maxLayers = 48.0;
    float numLayers = mix(maxLayers, minLayers, abs(V.z));

    float layerDepth   = 1.0 / numLayers;
    float currentDepth = 0.0;

    // 整条视线在 UV 平面上的总投影长度，按层均分。
    vec2 P = V.xy / max(V.z, 0.05) * uHeightScale;
    vec2 deltaUV = P / numLayers;

    vec2  currentUV    = uv;
    float sampledDepth = depthAt(currentUV);

    // 步进直到「层深超过贴图深度」：说明视线已经穿入表面。
    while (currentDepth < sampledDepth) {
        currentUV    -= deltaUV;
        sampledDepth  = depthAt(currentUV);
        currentDepth += layerDepth;
        // 保险：极端参数下防止死循环（GLSL 的 while 在越界时可能不收敛）。
        if (currentDepth > 1.0) break;
    }

    if (!interpolate) return currentUV;   // 陡峭视差：就停在这一层

    // POM：在跨越交点的这一步内做线性插值。
    vec2  prevUV     = currentUV + deltaUV;
    float afterDepth = sampledDepth - currentDepth;
    float beforeDepth = depthAt(prevUV) - currentDepth + layerDepth;
    float weight = afterDepth / (afterDepth - beforeDepth);
    return mix(currentUV, prevUV, weight);
}

// --- 视差自阴影：从交点沿光线向外步进 -----------------------------------------
// 返回 [0,1]：1 = 完全受光，0 = 完全被凸起遮住。
float parallaxShadow(vec2 uv, vec3 L) {
    if (L.z <= 0.0) return 0.0;          // 光在表面下方，直接算全黑

    const float numLayers = 24.0;
    float startDepth = depthAt(uv);
    if (startDepth <= 0.001) return 1.0; // 已经在最高处，不可能被遮

    float layerDepth = startDepth / numLayers;
    vec2  deltaUV    = (L.xy / max(L.z, 0.05)) * uHeightScale / numLayers;

    float currentDepth = startDepth;
    vec2  currentUV    = uv;
    float blocked      = 0.0;
    float samples      = 0.0;

    for (int i = 0; i < int(numLayers); ++i) {
        currentUV    += deltaUV;
        currentDepth -= layerDepth;
        float d = depthAt(currentUV);
        // d < currentDepth 意味着此处表面比光线当前高度更高 → 挡住了。
        // 用「被挡的比例」而非布尔值，可以得到柔和的半影过渡。
        if (d < currentDepth) blocked += 1.0;
        samples += 1.0;
    }
    return 1.0 - blocked / samples;
}

void main() {
    vec3 V = normalize(fs_in.tangentViewPos - fs_in.tangentFragPos);

    vec2 uv = fs_in.uv;
    if      (uMode == 1) uv = parallaxSimple(uv, V);
    else if (uMode == 2) uv = parallaxSteep(uv, V, false);
    else if (uMode == 3) uv = parallaxSteep(uv, V, true);

    if (uShowUVOffset) {
        // 偏移量放大后画成颜色：能直观看到掠射角下偏移如何暴涨，
        // 以及简单视差在砖缝处的偏移为何是错的（跳变而非渐变）。
        FragColor = vec4(abs(uv - fs_in.uv) * 12.0, 0.0, 1.0);
        return;
    }

    // 越界丢弃：视差把 UV 推到了这块贴图之外，采样结果没有意义。
    if (uDiscardOutside &&
        (uv.x > 1.0 || uv.y > 1.0 || uv.x < 0.0 || uv.y < 0.0)) {
        discard;
    }

    // 基础色：仍然用高度图当砖面/灰缝的遮罩（无专门 albedo 资源）。
    float hh     = texture(uHeightMap, uv).r;
    vec3  albedo = mix(vec3(0.42, 0.40, 0.38), vec3(0.62, 0.26, 0.18),
                       smoothstep(0.3, 0.6, hh));

    // 关键：法线必须用**偏移后的 uv** 采样，否则光照和几何错位。
    vec3 N = normalize(texture(uNormalMap, uv).rgb * 2.0 - 1.0);

    vec3 L = normalize(fs_in.tangentLightPos - fs_in.tangentFragPos);
    vec3 H = normalize(L + V);

    float dist  = length(fs_in.tangentLightPos - fs_in.tangentFragPos);
    float atten = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);

    float shadow = uSelfShadow ? parallaxShadow(uv, L) : 1.0;
    // 阴影不压到全黑：留一点，避免看起来像贴图缺失。
    shadow = mix(0.25, 1.0, shadow);

    vec3  ambient  = 0.12 * albedo;
    float diff     = max(dot(N, L), 0.0);
    vec3  diffuse  = diff * albedo * uLightColor;
    float spec     = pow(max(dot(N, H), 0.0), 48.0);
    vec3  specular = 0.35 * spec * uLightColor;

    FragColor = vec4(ambient + (diffuse + specular) * atten * shadow, 1.0);
}
