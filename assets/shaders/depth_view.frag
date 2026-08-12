#version 460 core
// depth_view.frag —— 把深度纹理画成可看的灰度图（L26 调试小窗口）。
//
// 直接显示深度值常常「几乎全白」，原因分两种：
//
//   1. 正交投影（定向光）：深度是**线性**的，全白通常意味着
//      正交范围（near/far）比场景大得多，所有物体都挤在很窄的深度区间。
//      解决办法是收紧 near/far，或者像这里一样做对比度拉伸。
//
//   2. 透视投影：深度是**非线性**的（1/z 分布），近处占掉了绝大部分精度。
//      要看清必须先线性化：
//        z_ndc = depth * 2 - 1
//        z_eye = 2*near*far / (far + near - z_ndc*(far - near))
//      这也顺带解释了为什么 near 平面设得太小会毁掉整个深度精度。
//
// 本课的定向光走第 1 种（uLinearize=false），
// L27 的透视深度可以复用第 2 种。

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uDepthMap;
uniform bool  uLinearize;
uniform float uNear;
uniform float uFar;
uniform float uContrast;   // 对比度拉伸：把 [1-1/c, 1] 拉到 [0,1]

void main() {
    float d = texture(uDepthMap, vUV).r;

    if (uLinearize) {
        float zNdc = d * 2.0 - 1.0;
        float zEye = 2.0 * uNear * uFar /
                     (uFar + uNear - zNdc * (uFar - uNear));
        d = zEye / uFar;   // 归一化回 [0,1] 便于显示
    } else if (uContrast > 1.0) {
        // 线性深度常挤在靠近 1.0 的一小段，拉伸一下才看得出层次。
        d = clamp((d - (1.0 - 1.0 / uContrast)) * uContrast, 0.0, 1.0);
    }

    FragColor = vec4(vec3(d), 1.0);
}
