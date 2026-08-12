#version 460 core
// point_shadow.frag —— 用 samplerCube 做全向阴影查询 + 三种 PCF（L27）。
//
// -----------------------------------------------------------------------------
// 一、查询流程（和 L26 的差异只在"怎么取样"）
// -----------------------------------------------------------------------------
//   vec3 fragToLight = fragPos - lightPos;          // 方向 + 长度
//   float closest = texture(uDepthCube, fragToLight).r * uFarPlane;
//   float current = length(fragToLight);
//   inShadow = current - bias > closest;
//
// 注意 samplerCube 的采样参数是**方向向量，不需要归一化**：
// 硬件会自己判断主轴、选面、算面内 UV。这也是为什么点光源阴影
// 不需要传任何矩阵到片元着色器 —— 方向本身就是"坐标"。
//
// 深度图里存的是「距离 / farPlane」，所以乘回 farPlane 才是真实距离。
//
// -----------------------------------------------------------------------------
// 二、三种 PCF 的取舍
// -----------------------------------------------------------------------------
//   1) 无 PCF          1 次采样。硬边，立方体贴图的接缝处锯齿明显。
//   2) 20 方向采样盘   20 次采样。方向是手工挑的（近似均匀分布在球面上），
//                      比规则网格更不容易出现结构化的条纹。
//                      偏移半径随「片元到相机的距离」增大 ——
//                      远处一个像素覆盖更多纹素，需要更大的滤波核。
//   3) 3x3x3 网格      27 次采样。规则网格，代码最直观，
//                      但规则性会让残留的瑕疵呈现出网格状。
// 工业界主流是 2)：固定采样盘 + 距离自适应半径。
//
// -----------------------------------------------------------------------------
// 三、点光源阴影特有的坑
// -----------------------------------------------------------------------------
//   1. farPlane 必须和深度 pass 用的完全一致，差一点点整张图就错位。
//   2. 房间内壁需要「法线翻转」，否则内壁全是背光的，
//      看起来像整个房间没有光。
//   3. bias 需要比定向光大一些：立方体贴图每个面只有 1/6 的分辨率，
//      而且透视投影下远处的纹素覆盖面积更大。
//   4. 立方体贴图的面接缝处，硬件不会跨面做双线性插值
//      （除非开 GL_ARB_seamless_cube_map），PCF 的核跨过接缝时
//      会有轻微不连续。这也是 PCF 半径不宜过大的原因之一。

in VS_OUT {
    vec3 fragPos;
    vec3 normal;
    vec2 uv;
} fs_in;

out vec4 FragColor;

uniform samplerCube uDepthCube;  // 单元 0：全向深度立方体贴图
uniform sampler2D   uDiffuseMap; // 单元 1

uniform vec3  uLightPos;
uniform vec3  uLightColor;
uniform vec3  uViewPos;
uniform vec3  uObjectColor;
uniform bool  uUseTexture;
uniform float uFarPlane;

uniform int   uPCFMode;      // 0=无 1=20 方向采样盘 2=3x3x3
uniform float uBias;
uniform int   uDebugView;    // 0=光照 1=阴影因子 2=立方体贴图存的距离

// 20 个近似均匀分布在球面上的方向。硬编码是刻意的：
// 运行时生成随机方向会导致帧间抖动（除非配合 TAA）。
const vec3 kSamplingDisk[20] = vec3[](
    vec3( 1,  1,  1), vec3( 1, -1,  1), vec3(-1, -1,  1), vec3(-1,  1,  1),
    vec3( 1,  1, -1), vec3( 1, -1, -1), vec3(-1, -1, -1), vec3(-1,  1, -1),
    vec3( 1,  1,  0), vec3( 1, -1,  0), vec3(-1, -1,  0), vec3(-1,  1,  0),
    vec3( 1,  0,  1), vec3(-1,  0,  1), vec3( 1,  0, -1), vec3(-1,  0, -1),
    vec3( 0,  1,  1), vec3( 0, -1,  1), vec3( 0, -1, -1), vec3( 0,  1, -1)
);

float computeShadow(vec3 fragToLight) {
    float currentDepth = length(fragToLight);

    if (uPCFMode == 0) {
        float closest = texture(uDepthCube, fragToLight).r * uFarPlane;
        return (currentDepth - uBias > closest) ? 1.0 : 0.0;
    }

    float shadow  = 0.0;
    float samples = 0.0;

    if (uPCFMode == 1) {
        // 偏移半径随观察距离自适应：远处像素覆盖更多纹素，核要更大。
        float viewDistance = length(uViewPos - fs_in.fragPos);
        float diskRadius = (1.0 + viewDistance / uFarPlane) / 25.0;
        for (int i = 0; i < 20; ++i) {
            float closest = texture(uDepthCube,
                                    fragToLight + kSamplingDisk[i] * diskRadius).r
                            * uFarPlane;
            shadow  += (currentDepth - uBias > closest) ? 1.0 : 0.0;
            samples += 1.0;
        }
    } else {
        // 3x3x3 规则网格。offset 用绝对世界空间距离，
        // 所以近处和远处的柔化程度不一致 —— 这正是它不如采样盘的地方。
        const float offset = 0.06;
        for (float x = -offset; x <= offset; x += offset) {
            for (float y = -offset; y <= offset; y += offset) {
                for (float z = -offset; z <= offset; z += offset) {
                    float closest = texture(uDepthCube,
                                            fragToLight + vec3(x, y, z)).r
                                    * uFarPlane;
                    shadow  += (currentDepth - uBias > closest) ? 1.0 : 0.0;
                    samples += 1.0;
                }
            }
        }
    }
    return shadow / samples;
}

void main() {
    vec3 fragToLight = fs_in.fragPos - uLightPos;
    float shadow = computeShadow(fragToLight);

    if (uDebugView == 1) {
        FragColor = vec4(vec3(shadow), 1.0);
        return;
    }
    if (uDebugView == 2) {
        // 立方体贴图里存的归一化距离。这是检查「深度 pass 是否真的
        // 填满了 6 个面」最快的办法：某个方向漆黑通常意味着那一面没画上。
        float d = texture(uDepthCube, fragToLight).r;
        FragColor = vec4(vec3(d), 1.0);
        return;
    }

    vec3 albedo = uUseTexture ? texture(uDiffuseMap, fs_in.uv).rgb : uObjectColor;

    vec3 N = normalize(fs_in.normal);
    vec3 L = normalize(uLightPos - fs_in.fragPos);
    vec3 V = normalize(uViewPos - fs_in.fragPos);
    vec3 H = normalize(L + V);

    float dist  = length(uLightPos - fs_in.fragPos);
    float atten = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);

    vec3  ambient  = 0.15 * albedo;
    float diff     = max(dot(N, L), 0.0);
    vec3  diffuse  = diff * albedo * uLightColor;
    float spec     = pow(max(dot(N, H), 0.0), 64.0);
    vec3  specular = 0.3 * spec * uLightColor;

    FragColor = vec4(ambient + (1.0 - shadow) * (diffuse + specular) * atten, 1.0);
}
