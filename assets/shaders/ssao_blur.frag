#version 460 core
// ssao_blur.frag —— L41：把 SSAO 的高频噪点抹平。
//
// SSAO 那一 pass 用 4×4 的噪声给每个片元一个随机旋转，代价是结果带着
// 明显的颗粒。既然噪声的周期正好是 4×4，那么用一个 4×4 的均值滤波就能
// 把一个完整周期内的所有采样图案平均掉，噪点消失、遮蔽形状保留。
//
// 这是「噪声 + 模糊」这一经典组合的关键：模糊核的尺寸要**匹配噪声的
// 周期**。核太小噪点残留，核太大遮蔽细节被糊掉（墙角那条暗线会晕开）。
//
// 更进一步：工业界这里通常用「双边模糊」——比较邻居的深度/法线，只对
// 属于同一个表面的像素做平均，这样物体轮廓处的遮蔽不会渗到背景上。
// 本课用简单均值，够看清原理，也能看出它的局限（凑近看物体边缘的
// 遮蔽会有一点点溢出）。

in vec2 vUV;
out float FragColor;

uniform sampler2D uSsaoTex;

void main() {
    // textureSize 拿到的是纹理实际尺寸，取倒数得到「一个像素的 UV 步长」。
    // 硬编码 1.0/1280 之类的常数在窗口缩放后就错了。
    const vec2 texelSize = 1.0 / vec2(textureSize(uSsaoTex, 0));

    float result = 0.0;
    for (int x = -2; x < 2; ++x) {
        for (int y = -2; y < 2; ++y) {
            const vec2 offset = vec2(float(x), float(y)) * texelSize;
            result += texture(uSsaoTex, vUV + offset).r;
        }
    }
    FragColor = result / 16.0;   // 4×4 = 16 个样本
}
