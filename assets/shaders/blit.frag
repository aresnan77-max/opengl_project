#version 460 core
// blit.frag —— 把一张纹理原样铺到屏幕上（Stage 7 各课共用的显示 pass）。
//
// Stage 7 的重点在于「GPU 端算出了什么」，而不是怎么把它画出来。
// 因此这些课统一用 post.vert + 本着色器做一次最朴素的全屏贴图，
// 不做任何色调映射或后处理，保证看到的就是计算结果本身。

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uTexture;

void main() {
    FragColor = vec4(texture(uTexture, vUV).rgb, 1.0);
}
