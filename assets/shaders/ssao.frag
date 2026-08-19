#version 460 core
// ssao.frag —— L41：屏幕空间环境光遮蔽（Screen-Space Ambient Occlusion）。
//
// ## 它在解决什么问题
// 前面所有课的环境光都是一个常数：`albedo * uAmbient`。现实里不是这样——
// 墙角、缝隙、物体接触面能接收到的环境光更少，因为周围的几何把天光挡住
// 了。少了这层暗，画面就「飘」，物体像是浮在空中而不是放在地上。
//
// 真算这个需要对每个点做半球积分（光线追踪的活）。SSAO 用一个近似：
// **只看 G-Buffer**。在该点的法线半球内随机撒一堆采样点，把每个采样点
// 投影回屏幕，读出那个位置深度缓冲里实际记录的几何深度——如果实际几何
// 比采样点更靠近相机，说明采样点被挡住了，遮蔽 +1。
//
// 于是「周围有多少几何挡着我」就变成了一次纯 2D 的纹理采样统计，代价与
// 场景复杂度无关，只与分辨率和采样数有关。这是屏幕空间技术的共同套路。
//
// ## 为什么必须转到视图空间
// G-Buffer 里存的是世界坐标。但 SSAO 要做「把采样点投影回屏幕」这一步，
// 而投影矩阵吃的是视图空间坐标。所以这里先把世界坐标和法线乘上 uView
// 转成视图空间再算。
//
// 视图空间里相机在原点、朝 -Z 看，所以片元的 z 是**负值**，越远越负。
// 下面所有深度比较都建立在这个符号约定上，改一个符号整个效果就反了
// （画面变成「凸起处发黑」——这是最常见的 SSAO 调试现场）。
//
// ## 噪声纹理与「4×4 平铺」
// 每个片元用 64 个采样点还是不够，直接用会有明显的条带。做法是给每个
// 片元一个随机旋转（绕法线转一下），让相邻片元的采样图案互不相同——
// 噪声被「抹开」成高频颗粒，再用一次 4×4 模糊就抹平了。
//
// 噪声纹理只有 4×4，靠 GL_REPEAT 在屏幕上平铺，所以 uNoiseScale =
// 屏幕尺寸 / 4。**噪声纹理的环绕方式必须是 GL_REPEAT**，用默认的
// CLAMP_TO_EDGE 就只有左下角那 4×4 个像素有随机性，其余整屏共用同一个
// 采样图案，条带纹路会明晃晃地摆在画面上。

in vec2 vUV;

// 单通道输出：遮蔽因子。1.0 = 完全开阔，0.0 = 完全被围住。
out float FragColor;

uniform sampler2D gPosition;   // rgb = 世界坐标, a = 是否有几何
uniform sampler2D gNormal;     // rgb = 世界法线
uniform sampler2D uNoiseTex;   // 4×4 随机切向量，GL_REPEAT

const int kMaxSamples = 64;
uniform vec3  uSamples[kMaxSamples];
uniform int   uSampleCount;
uniform float uRadius;         // 采样半球半径（世界/视图空间单位）
uniform float uBias;           // 深度比较偏移，抗自遮蔽条纹
uniform float uStrength;       // 遮蔽强度指数
uniform vec2  uNoiseScale;     // 屏幕尺寸 / 噪声纹理尺寸
uniform mat4  uView;
uniform mat4  uProjection;

void main() {
    const vec4 posSample = texture(gPosition, vUV);
    if (posSample.a < 0.5) {
        // 背景：没有几何，谈不上被遮蔽。必须显式输出 1.0，否则天空会
        // 被算成"全遮蔽"而发黑。
        FragColor = 1.0;
        return;
    }

    // ---- 转到视图空间 -------------------------------------------------------
    const vec3 fragPos = (uView * vec4(posSample.rgb, 1.0)).xyz;
    // 法线只受旋转影响，取 uView 的 3×3 部分即可（view 矩阵没有缩放）。
    const vec3 normal  = normalize(mat3(uView) * texture(gNormal, vUV).rgb);

    // ---- 构造随机旋转的切线空间（TBN）--------------------------------------
    const vec3 randomVec = texture(uNoiseTex, vUV * uNoiseScale).xyz;
    // Gram-Schmidt：把随机向量投影到法线的切平面上，得到一个随机方向的
    // 切线。randomVec 的 z 必须为 0（CPU 端生成时就这么做的），否则减去
    // 法线分量后可能接近零向量，normalize 出 NaN，画面出现黑色噪点。
    const vec3 tangent   = normalize(randomVec - normal * dot(randomVec, normal));
    const vec3 bitangent = cross(normal, tangent);
    const mat3 TBN       = mat3(tangent, bitangent, normal);

    float occlusion = 0.0;
    for (int i = 0; i < uSampleCount; ++i) {
        // 切线空间的采样点 → 视图空间。核向量已经落在 +Z 半球内，
        // 乘上 TBN 后就朝着法线方向张开。
        const vec3 samplePos = fragPos + (TBN * uSamples[i]) * uRadius;

        // 视图空间 → 裁剪空间 → NDC → [0,1] 的屏幕 UV。
        vec4 offset = uProjection * vec4(samplePos, 1.0);
        offset.xyz /= offset.w;
        offset.xyz  = offset.xyz * 0.5 + 0.5;

        // 采样点投到了屏幕外：这一票弃权，否则会读到 CLAMP 后的边缘像素，
        // 屏幕四周出现一圈假的暗边。
        if (offset.x < 0.0 || offset.x > 1.0 || offset.y < 0.0 || offset.y > 1.0) {
            continue;
        }

        const vec4 occluderSample = texture(gPosition, offset.xy);
        if (occluderSample.a < 0.5) continue;   // 那个方向是天空，不构成遮挡

        // 该屏幕位置上**实际几何**的视图空间深度（负值，越远越负）。
        const float sampleDepth = (uView * vec4(occluderSample.rgb, 1.0)).z;

        // 实际几何比采样点更靠近相机（z 更大）→ 采样点被挡在了后面。
        // uBias 把比较面往前推一点，避免平面因为深度精度自己遮自己，
        // 那会表现为平坦表面上出现摩尔纹一样的暗色条纹。
        const float occluded = (sampleDepth >= samplePos.z + uBias) ? 1.0 : 0.0;

        // 距离衰减：远处那面墙确实"挡住"了采样点，但它离得太远，物理上
        // 不该让这里变暗。没有这个 rangeCheck，物体边缘会出现一圈黑晕。
        const float rangeCheck =
            smoothstep(0.0, 1.0, uRadius / abs(fragPos.z - sampleDepth));

        occlusion += occluded * rangeCheck;
    }

    occlusion = 1.0 - occlusion / float(uSampleCount);
    // 指数调节对比度：uStrength = 1 是物理近似值，加大让效果更明显。
    FragColor = pow(clamp(occlusion, 0.0, 1.0), uStrength);
}
