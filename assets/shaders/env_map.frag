#version 460 core
// env_map.frag —— 环境映射：反射与折射（L21 使用）。
//
// 核心思路：把周围的立方体贴图当作「无限远的环境」，
// 根据表面法线算出光线离开/进入表面后指向哪个方向，
// 再用那个方向去采样天空盒。整个过程不需要任何真实的光线追踪，
// 只是两个向量运算 —— 这是实时渲染里「以假乱真」的经典手法。
//
// 反射（reflection）—— 镜面：
//   R = reflect(I, N)，其中 I 是从相机指向表面的入射方向。
//   GLSL 内建的 reflect 就是 I - 2*dot(N,I)*N。
//
// 折射（refraction）—— 玻璃/水：
//   R = refract(I, N, eta)，eta 是两种介质折射率之比 n1/n2。
//   空气→玻璃约为 1.00/1.52 ≈ 0.658。折射率越小，画面畸变越强。
//
// 这个近似的局限（理解它比会用更重要）：
//   1. 环境被当作无限远，因此**照不到自己也照不到邻居** ——
//      两个球互相之间不会出现在对方的反射里。
//   2. 折射只算了一次界面，真实玻璃是「进入 + 离开」两次。
//   3. 没有菲涅尔效应：真实材质在**掠射角**下反射率会趋近 100%，
//      所以纯反射的球看起来会比真实金属「太均匀」。
//      uMode == 2 就是加上菲涅尔近似后的效果，对比一下差别。

in vec3 vFragPos;      // 世界空间
in vec3 vNormal;       // 世界空间
in vec2 vUV;

out vec4 FragColor;

uniform samplerCube uSkybox;
uniform vec3  uViewPos;
uniform int   uMode;        // 0=反射 1=折射 2=反射+菲涅尔
uniform float uRefractRatio;
uniform vec3  uTint;

void main() {
    vec3 N = normalize(vNormal);
    // I：从相机指向表面的方向（注意方向，reflect/refract 都要求入射向量）
    vec3 I = normalize(vFragPos - uViewPos);

    if (uMode == 1) {
        vec3 R = refract(I, N, uRefractRatio);
        FragColor = vec4(texture(uSkybox, R).rgb * uTint, 1.0);

    } else if (uMode == 2) {
        vec3 R = reflect(I, N);
        vec3 reflectColor = texture(uSkybox, R).rgb;

        // Schlick 近似的菲涅尔项：正视时反射弱，掠射时反射强。
        // F0 = 0.04 是绝缘体（塑料/玻璃）的典型垂直入射反射率。
        float cosTheta = max(dot(-I, N), 0.0);
        float fresnel  = 0.04 + 0.96 * pow(1.0 - cosTheta, 5.0);

        // 折射部分作为「透过去看到的」颜色
        vec3 T = refract(I, N, uRefractRatio);
        vec3 refractColor = texture(uSkybox, T).rgb * uTint;

        FragColor = vec4(mix(refractColor, reflectColor, fresnel), 1.0);

    } else {
        vec3 R = reflect(I, N);
        FragColor = vec4(texture(uSkybox, R).rgb * uTint, 1.0);
    }
}
