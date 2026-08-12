#version 460 core
// facing.frag —— L19 面剔除课使用：把「这个片元来自正面还是背面」直接画出来。
//
// gl_FrontFacing 是片元着色器的内建布尔量，由光栅化阶段根据三角形在
// 屏幕上的**绕行方向**（winding order）填好：
//   逆时针（CCW，默认的 GL_CCW）→ 正面 → gl_FrontFacing == true
//   顺时针（CW）                 → 背面 → gl_FrontFacing == false
//
// 有了它就能在**不开启剔除**的情况下，先看清「哪些面是背面」，
// 再打开 glCullFace 验证被剔掉的正好是这些面 —— 这比直接看
// 「少画了几个三角形」直观得多。

in vec3 vFragPos;
in vec3 vNormal;
in vec2 vUV;

out vec4 FragColor;

uniform vec3  uFrontColor;   // 正面用色
uniform vec3  uBackColor;    // 背面用色
uniform bool  uColorByFacing;// false 时退化为普通单色光照
uniform vec3  uColor;

uniform vec3  uLightDir;

void main() {
    vec3 base = uColorByFacing
              ? (gl_FrontFacing ? uFrontColor : uBackColor)
              : uColor;

    // 背面的几何法线指向物体内部，直接拿去做光照会全黑。
    // 翻转背面的法线，让被观察到的内壁也有正常的明暗层次。
    vec3 N = normalize(vNormal);
    if (!gl_FrontFacing) N = -N;

    vec3  L    = normalize(-uLightDir);
    float diff = max(dot(N, L), 0.0);

    FragColor = vec4(base * (0.35 + 0.65 * diff), 1.0);
}
