#version 460 core
// normal_map.frag —— 切线空间法线贴图 + 点光源 Blinn-Phong（L24 使用）。
//
// 法线贴图的解码只有一行：
//   vec3 n = texture(uNormalMap, uv).rgb * 2.0 - 1.0;
// 因为法线的分量范围是 [-1,1]，而 8 位纹理只能存 [0,1]，
// 所以生成贴图时做了 (n+1)/2 的编码，采样后必须解回来。
// 这也解释了法线贴图为什么普遍偏蓝紫色：平坦区域法线是 (0,0,1)，
// 编码后是 (0.5, 0.5, 1.0) —— 淡蓝。
//
// 三个必须记住的坑：
//   1. 法线贴图**绝不能**按 sRGB 加载。sRGB 会对采样值做 gamma 解码，
//      把 0.5 变成约 0.21，解码出的法线方向整体歪掉。
//      法线/粗糙度/金属度/高度这类「数据贴图」都必须是线性的，
//      只有 albedo/emissive 这类「颜色贴图」才用 sRGB。
//   2. 绿通道方向有两套约定。OpenGL 风格（+Y 向上）与 DirectX 风格
//      （+Y 向下）互为镜像。用错时凹凸会**整体反过来**：
//      本该凸起的砖面看起来像凹槽。本课用数字键 3 可以现场对比。
//   3. 法线贴图只改变**着色**，不改变几何。掠射角下看，表面依然是平的，
//      凹凸没有遮挡关系也没有轮廓起伏 —— 这正是下一课视差贴图要补的短板。

in vec3 vFragPos;
in vec2 vUV;
in vec3 vNormal;
in mat3 vTBN;

out vec4 FragColor;

uniform sampler2D uNormalMap;   // 单元 0：切线空间法线贴图
uniform sampler2D uHeightMap;   // 单元 1：高度图（本课当作砖/灰缝遮罩用）

uniform vec3  uLightPos;
uniform vec3  uLightColor;
uniform vec3  uViewPos;

uniform int   uMode;            // 0=关闭法线贴图 1=用法线贴图
uniform int   uDebugView;       // 0=光照 1=世界空间法线 2=贴图原始 RGB
uniform bool  uFlipGreen;       // DirectX 风格法线贴图需要翻转绿通道
uniform float uNormalStrength;  // 凹凸强度（0=平坦，1=原样，>1 夸张）

void main() {
    // --- 基础色：没有专门的 albedo 贴图，就用高度图当砖面/灰缝的遮罩。
    // 高度大的地方是砖面（偏红），低洼处是灰缝（偏灰）。
    float h = texture(uHeightMap, vUV).r;
    vec3 mortar = vec3(0.42, 0.40, 0.38);
    vec3 brick  = vec3(0.62, 0.26, 0.18);
    vec3 albedo = mix(mortar, brick, smoothstep(0.3, 0.6, h));

    // --- 法线 ------------------------------------------------------------
    vec3 N;
    vec3 tangentNormal = texture(uNormalMap, vUV).rgb * 2.0 - 1.0;
    if (uFlipGreen) tangentNormal.g = -tangentNormal.g;

    if (uMode == 0) {
        // 关闭法线贴图：只有几何法线。整面墙是一个平面，
        // 于是光照在整面墙上几乎是均匀的 —— 砖缝彻底消失。
        N = normalize(vNormal);
    } else {
        // 强度调节：只缩放切向分量（xy），保留 z=1 后再归一化。
        // 这比直接乘整个向量正确 —— 后者只是改变长度，归一化后毫无变化。
        tangentNormal.xy *= uNormalStrength;
        N = normalize(vTBN * normalize(tangentNormal));
    }

    // --- 调试视图：把中间量直接画出来，比猜快得多 ---------------------------
    if (uDebugView == 1) {
        // 世界空间法线：墙面朝 +Z 时整体偏蓝，凹凸让颜色出现细密扰动。
        FragColor = vec4(N * 0.5 + 0.5, 1.0);
        return;
    }
    if (uDebugView == 2) {
        // 贴图原始 RGB：应当是「淡蓝为底 + 轻微色偏」。
        // 如果这里看到的是灰度图或强烈的彩色噪点，说明贴错了纹理
        // 或者错误地按 sRGB 加载了。
        FragColor = vec4(texture(uNormalMap, vUV).rgb, 1.0);
        return;
    }

    // --- 点光源 Blinn-Phong ------------------------------------------------
    vec3  L = normalize(uLightPos - vFragPos);
    vec3  V = normalize(uViewPos - vFragPos);
    vec3  H = normalize(L + V);

    float dist  = length(uLightPos - vFragPos);
    float atten = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);

    vec3  ambient  = 0.12 * albedo;
    float diff     = max(dot(N, L), 0.0);
    vec3  diffuse  = diff * albedo * uLightColor;
    float spec     = pow(max(dot(N, H), 0.0), 48.0);
    vec3  specular = 0.35 * spec * uLightColor;

    FragColor = vec4(ambient + (diffuse + specular) * atten, 1.0);
}
