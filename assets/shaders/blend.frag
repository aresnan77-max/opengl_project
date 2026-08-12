#version 460 core
// blend.frag —— L18 混合课使用：同一份着色器演示三种透明处理方式。
//
// uAlphaMode:
//   0 = 不透明        —— alpha 直接丢弃（写成 1.0）
//   1 = alpha 裁剪    —— alpha < 阈值就 discard，不写颜色也不写深度
//   2 = alpha 混合    —— 输出真实 alpha，交给固定管线的混合器
//
// 为什么裁剪要用 discard 而不是靠混合：
//   草叶这类贴图的边缘 alpha 是 0（完全透明），如果走混合路径，
//   这些片元虽然「看不见」，却照样写入了深度缓冲，于是站在它后面的
//   草会被这块透明区域挡住 —— 出现「透明处露出背景色」的经典 bug。
//   discard 让片元彻底不进入后续阶段（包括深度写入），干净地解决。

in vec3 vFragPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

uniform sampler2D uTex;         // 纹理单元 0
uniform bool  uHasTexture;
uniform vec3  uColor;
uniform float uAlpha;           // 纯色物体的整体不透明度

uniform int   uAlphaMode;
uniform float uCutoff;          // 裁剪阈值（uAlphaMode == 1 时生效）

uniform vec3  uLightDir;
uniform vec3  uViewPos;

void main() {
    vec4 base = uHasTexture ? texture(uTex, vUV) : vec4(uColor, uAlpha);

    if (uAlphaMode == 1 && base.a < uCutoff) {
        // 彻底放弃这个片元：不写颜色、不写深度、不参与混合。
        discard;
    }

    // 透明物体通常是薄片（玻璃、叶子），做完整的高光反而奇怪，
    // 这里只用「环境光 + 漫反射」保留体积感。
    vec3  N    = normalize(vNormal);
    vec3  L    = normalize(-uLightDir);
    float diff = max(dot(N, L), 0.0);
    // 薄片正反两面都要受光，取绝对值避免背面全黑。
    diff = max(diff, 0.35 * abs(dot(N, L)));
    vec3  rgb  = base.rgb * (0.35 + 0.65 * diff);

    float outAlpha = (uAlphaMode == 2) ? base.a : 1.0;
    FragColor = vec4(rgb, outAlpha);
}
