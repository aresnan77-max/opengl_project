#version 460 core
// irradiance_convolution.frag —— L31：把环境立方体卷积成"辐照度图"。
//
// PBR 的间接漫反射需要知道：从某个法线方向 N 望出去的半球范围内，
// 环境总共送来多少光。把整个半球的入射辐射按 cos 加权积分一遍，
// 得到的就是该方向的辐照度（irradiance）。这积分与视角无关、非常平滑，
// 所以结果可以存进一张很小的立方体贴图（本课 32×32）供运行时直接查表。
//
// 做法：以 N 为极轴建一个切线坐标系，在半球上按 (phi, theta) 均匀撒点，
// 每个方向采样环境贴图，乘以 cos(theta)（Lambert 投影）·sin(theta)
// （球面积分的雅可比），累加后乘 PI / 样本数归一化。

in vec3 vLocalPos;
out vec4 FragColor;

uniform samplerCube uEnvMap;

const float PI = 3.14159265359;

void main() {
    vec3 N = normalize(vLocalPos);

    // 以 N 为极轴构造切线基（up 与 N 平行时换一个参考轴避免退化）。
    vec3 up    = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 right = normalize(cross(up, N));
    up         = normalize(cross(N, right));

    vec3  irradiance = vec3(0.0);
    float sampleDelta = 0.025;
    float nrSamples   = 0.0;

    for (float phi = 0.0; phi < 2.0 * PI; phi += sampleDelta) {
        for (float theta = 0.0; theta < 0.5 * PI; theta += sampleDelta) {
            // 切线空间方向 → 世界方向。
            vec3 tangentSample = vec3(sin(theta) * cos(phi),
                                      sin(theta) * sin(phi),
                                      cos(theta));
            vec3 sampleVec = tangentSample.x * right +
                             tangentSample.y * up +
                             tangentSample.z * N;
            irradiance += texture(uEnvMap, sampleVec).rgb * cos(theta) * sin(theta);
            nrSamples  += 1.0;
        }
    }
    irradiance = PI * irradiance * (1.0 / nrSamples);
    FragColor = vec4(irradiance, 1.0);
}
