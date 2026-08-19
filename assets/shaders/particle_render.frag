#version 460 core
// particle_render.frag —— L34：把方形的点精灵裁成圆形并做柔和边缘。
//
// gl_PointCoord 是点精灵内部的归一化坐标（[0,1]²，左上原点）。
// 光栅化器给点生成的是一个正方形，想要圆形粒子就得自己按半径 discard。

in vec3 vColor;
out vec4 FragColor;

void main() {
    // 到点中心的距离，0 = 中心，0.5 = 正方形边缘的内切圆
    float d = length(gl_PointCoord - vec2(0.5));
    if (d > 0.5) discard;                       // 裁成圆

    // 边缘柔化 + 中心提亮，让密集处自然叠出发光感（配合加法混合）。
    float alpha = smoothstep(0.5, 0.15, d);
    FragColor = vec4(vColor * (0.4 + 0.6 * alpha), alpha);
}
