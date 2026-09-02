// =============================================================================
// 第 23 课 — 实例化渲染（Instancing）：一次 draw call 画出几万个物体
// =============================================================================
//
// 学习目标：
//   * 理解「draw call 开销」到底贵在哪里，以及实例化如何把它摊薄。
//   * 掌握实例化的两种数据供给方式，并知道各自的适用规模：
//       (a) uniform 数组 + gl_InstanceID —— 简单，但受 uniform 容量硬限制；
//       (b) 实例化数组（instanced array）+ glVertexAttribDivisor —— 工业标准。
//   * 亲手对比三条路径的帧率：逐个 draw / uniform 数组 / 实例化数组。
//
// 原理 —— 为什么 60000 次 draw call 会卡，一次却不会：
//   每次 glDrawElements 都要走一遍「驱动校验状态 → 组装命令 → 写入命令缓冲」。
//   这部分工作发生在 **CPU** 上，与三角形数量几乎无关。
//   一个小立方体只有 36 个索引，GPU 画它的时间远小于 CPU 提交它的时间 ——
//   于是瓶颈完全在 CPU 侧，GPU 大部分时间在空等。这就是典型的
//   「CPU bound / draw call bound」。
//   实例化把 N 次提交压成 1 次：驱动开销只付一次，GPU 内部循环 N 遍顶点处理。
//   变化的数据（每个实例的模型矩阵）预先放进显存，GPU 自己按实例索引去取。
//
// 关键 API：
//   glDrawElementsInstanced(mode, count, type, indices, instanceCount)
//   glVertexAttribDivisor(location, divisor)
//       divisor = 0 → 逐顶点前进（普通属性，默认）
//       divisor = 1 → 每个实例前进一格（逐实例属性）
//       divisor = 2 → 每 2 个实例前进一格（少见，可用于成对实例）
//
// 常见陷阱：
//   1. mat4 属性只配了第一个 location。mat4 占 4 个连续槽位，
//      4 个都要 Enable + Pointer + Divisor，漏配的部分是垃圾数据。
//   2. 忘了调 glVertexAttribDivisor。此时属性按顶点前进，
//      结果是「第 0 个实例的顶点各自读到不同实例的矩阵」—— 网格被撕成乱麻。
//   3. 属性配置没绑在正确的 VAO 上。divisor 和属性指针都是 **VAO 状态**，
//      必须先 glBindVertexArray(目标 VAO) 再配置。
//   4. 以为实例化能省 GPU 的顶点处理量。并不能 —— 顶点还是要处理 N 份，
//      省下的是 **CPU 提交开销**。若本来就是 GPU bound（例如每个实例
//      有几万三角形），实例化的收益会小得多。
//   5. 实例数超过 uniform 数组长度还继续画。GLSL 不做越界检查，
//      读到未定义数据，表现为满屏乱飞的物体。
//
// 操作方式：
//   1           — 切换供给方式：逐个 draw / uniform 数组 / 实例化数组
//   2           — 实例数据每帧更新（演示 glBufferSubData 的流式上传成本）
//   [ / ]       — 减少 / 增加实例数量
//   3           — 切换实例网格：立方体 / 二十面体（改变每实例三角形数）
//   WASD+鼠标   — 移动视角（飞进小行星带里看）
//   R           — 热重载着色器
//   ESC         — 退出
//
// 观察建议：
//   把实例数调到 20000 以上，然后按 1 在三条路径间切换，看控制台的帧率。
//   逐个 draw 会明显掉到个位数，而实例化数组几乎不受影响 ——
//   这个差距就是 draw call 开销的真实体积。
// =============================================================================

#include "Camera.h"
#include "Debug.h"
#include "Geometry.h"
#include "Mesh.h"
#include "Shader.h"
#include "Window.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace {

// uniform 数组路径的容量。必须与 instanced_uniform.vert 里
// `uniform mat4 uModels[64]` 的长度一致。
constexpr int kUniformCapacity = 64;

// 逐个 draw call 的路径上限：再多会把窗口卡到无法操作，
// 而结论在几千个的时候已经足够明显了。
constexpr int kNaiveCap = 5000;

// 可切换的实例数量档位，跨越三个数量级，方便观察拐点出现在哪。
/**
 *
 */
constexpr int kCountLevels[] = {64, 512, 4096, 20000, 60000};
constexpr int kLevelCount = static_cast<int>(std::size(kCountLevels));

std::string findAssetsRoot() {
    namespace fs = std::filesystem;
    fs::path dir = fs::current_path();
    for (int i = 0; i < 6; ++i) {
        const fs::path candidate = dir / "assets";
        if (fs::exists(candidate) && fs::is_directory(candidate)) {
            return candidate.string();
        }
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    std::fprintf(stderr, "[L23] 找不到 assets 目录（当前目录: %s）\n",
                 fs::current_path().string().c_str());
    return "assets";
}

/// 一个小行星的静态参数。每帧只需要用 time 重新算出矩阵，
/// 不必重新掷随机数 —— 否则每帧的分布都不一样，画面会闪成噪点。
struct Asteroid {
    float radius;      // 距中心的距离
    float angle;       // 初始角度
    float height;      // 环带的上下抖动
    float scale;
    float spin;        // 自转速度
    glm::vec3 axis;    // 自转轴
};

/// 生成一条小行星带。固定种子保证每次运行、每种模式下分布完全一致 ——
/// 做性能对比时，「场景必须完全相同」是最基本的前提。
std::vector<Asteroid> makeBelt(int count) {
    std::mt19937 rng(20230423u);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::uniform_real_distribution<float> signed1(-1.0f, 1.0f);

    std::vector<Asteroid> belt;
    belt.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        Asteroid a;
        a.radius = 7.0f + unit(rng) * 5.0f;
        a.angle  = unit(rng) * glm::two_pi<float>();
        a.height = signed1(rng) * 0.7f;
        a.scale  = 0.05f + unit(rng) * 0.12f;
        a.spin   = signed1(rng) * 1.5f;
        a.axis   = glm::normalize(glm::vec3(signed1(rng), signed1(rng), signed1(rng))
                                  + glm::vec3(0.001f));
        belt.push_back(a);
    }
    return belt;
}

/// 由静态参数 + 时间算出模型矩阵。
/// 只含**均匀**缩放，因此着色器里可以直接用 mat3(model) 变换法线
/// （见 instanced.vert 的注释）。
glm::mat4 asteroidMatrix(const Asteroid& a, float time, bool animate) {
    const float angle = a.angle + (animate ? time * 0.08f : 0.0f);
    const glm::vec3 pos(std::cos(angle) * a.radius,
                        a.height,
                        std::sin(angle) * a.radius);
    glm::mat4 m = glm::translate(glm::mat4(1.0f), pos);
    m = glm::rotate(m, a.angle + (animate ? time * a.spin : 0.0f), a.axis);
    m = glm::scale(m, glm::vec3(a.scale));
    return m;
}

const char* modeName(int m) {
    switch (m) {
        case 1:  return "实例化 + uniform 数组（gl_InstanceID 索引，容量受限）";
        case 2:  return "实例化 + 实例化数组（divisor，工业标准）";
        default: return "逐个 draw call（每个实例一次 glDrawElements）";
    }
}

}  // namespace

int main() {
    gfx::Window window({"L23 — 实例化渲染", 1280, 720});
    glfwSetInputMode(window.handle(), GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    const std::string assets = findAssetsRoot();

    // 三条路径，共用同一个 lit.frag —— 光照完全相同，
    // 差别只在「模型矩阵从哪来」，这样帧率对比才有意义。
    gfx::Shader naiveShader(assets + "/shaders/lit.vert",
                           assets + "/shaders/lit.frag");
    gfx::Shader uniformShader(assets + "/shaders/instanced_uniform.vert",
                             assets + "/shaders/lit.frag");
    gfx::Shader arrayShader(assets + "/shaders/instanced.vert",
                           assets + "/shaders/lit.frag");
    if (!naiveShader.valid() || !uniformShader.valid() || !arrayShader.valid()) {
        return 1;
    }

    gfx::Mesh planet(gfx::geometry::sphere(2.6f, 48, 24), "L23.planet");
    gfx::Mesh rockCube(gfx::geometry::cube(1.0f), "L23.rockCube");
    gfx::Mesh rockIco(gfx::geometry::icosphere(0.7f, 1), "L23.rockIco");

    // --- 实例数据缓冲 -------------------------------------------------------
    // 按**最大**档位一次性分配，之后换档只用 glBufferSubData 改内容，
    // 避免反复 glBufferData 重新分配显存（那会让驱动不断做孤儿化处理）。
    const int maxInstances = kCountLevels[kLevelCount - 1];
    std::vector<glm::mat4> matrices(static_cast<std::size_t>(maxInstances));

    GLuint instanceVBO = 0;
    glGenBuffers(1, &instanceVBO);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVBO);
    // GL_DYNAMIC_DRAW：提示驱动「这块数据会被反复改写」，
    // 让它选择更适合频繁上传的显存位置。仅是提示，不影响正确性。
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(maxInstances * sizeof(glm::mat4)),
                 nullptr, GL_DYNAMIC_DRAW);
    gfx::labelObject(GL_BUFFER, "L23.instanceVBO", instanceVBO);

    // 把实例属性挂到**每一个**会被实例化绘制的网格 VAO 上。
    // 属性指针和 divisor 都属于 VAO 状态，所以换网格就要重配一次 ——
    // 这也解释了为什么引擎通常把「网格 + 实例缓冲」打包成一个渲染批次对象。
    auto attachInstanceAttribs = [&](const gfx::Mesh& mesh) {
        glBindVertexArray(mesh.vao());
        glBindBuffer(GL_ARRAY_BUFFER, instanceVBO);
        for (int col = 0; col < 4; ++col) {
            const GLuint loc = 5 + static_cast<GLuint>(col);
            glEnableVertexAttribArray(loc);
            // mat4 的每一列是一个 vec4，步长仍是整个 mat4。
            glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, sizeof(glm::mat4),
                                  reinterpret_cast<void*>(
                                      static_cast<std::size_t>(col) * sizeof(glm::vec4)));
            // 关键的一行：让这个属性按实例前进，而不是按顶点。
            glVertexAttribDivisor(loc, 1);
        }
        glBindVertexArray(0);
    };
    attachInstanceAttribs(rockCube);
    attachInstanceAttribs(rockIco);

    // uniform 数组路径需要一次性上传 64 个矩阵。
    // Shader 类只提供了单个 setMat4，这里直接取数组首元素的位置，
    // 用一次 glUniformMatrix4fv 传完 —— 否则 64 次独立的 uniform 调用
    // 本身就会成为噪声，干扰性能对比。
    const GLint uModelsLoc = glGetUniformLocation(uniformShader.id(), "uModels");

    // 打印本机的 uniform 容量，验证 instanced_uniform.vert 里说的限制。
    GLint maxVertUniformComponents = 0;
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_COMPONENTS, &maxVertUniformComponents);
    GLint maxVertexAttribs = 0;
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &maxVertexAttribs);
    std::printf("[L23] GL_MAX_VERTEX_UNIFORM_COMPONENTS = %d "
                "（≈ %d 个 mat4；规范下限只有 1024）\n",
                maxVertUniformComponents, maxVertUniformComponents / 16);
    std::printf("[L23] GL_MAX_VERTEX_ATTRIBS = %d（本课用到 0~8 共 9 个）\n",
                maxVertexAttribs);

    auto applyStaticUniforms = [&] {
        for (gfx::Shader* s : {&naiveShader, &uniformShader, &arrayShader}) {
            s->use();
            s->setBool("uHasTexture", false);
        }
        naiveShader.setFloat("uUVScale", 1.0f);
    };
    applyStaticUniforms();

    gfx::Camera camera(glm::vec3(0.0f, 4.5f, 16.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                      -90.0f, -14.0f);
    camera.setMovementSpeed(8.0f);

    // --- 本课的开关 ---------------------------------------------------------
    int  mode       = 2;      // 1（默认展示工业标准写法）
    bool animate    = false;  // 2（每帧重新上传实例矩阵）
    int  level      = 3;      // [ / ]（20000）
    bool useIco     = false;  // 3

    std::vector<Asteroid> belt = makeBelt(maxInstances);

    // 把当前档位的矩阵算好并上传。animate 关闭时每帧内容不变，
    // 因此只在切换档位/开启动画时才需要调用。
    auto uploadMatrices = [&](int count, float time) {
        for (int i = 0; i < count; ++i) {
            matrices[static_cast<std::size_t>(i)] =
                asteroidMatrix(belt[static_cast<std::size_t>(i)], time, animate);
        }
        glBindBuffer(GL_ARRAY_BUFFER, instanceVBO);
        // glBufferSubData 只改内容不重新分配，比 glBufferData 更适合每帧更新。
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        static_cast<GLsizeiptr>(count * sizeof(glm::mat4)),
                        matrices.data());
    };
    uploadMatrices(kCountLevels[level], 0.0f);

    window.setKeyCallback([&](int key, int, int action, int) {
        if (action != GLFW_PRESS) return;
        if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(window.handle(), GLFW_TRUE);
        if (key == GLFW_KEY_1) {
            mode = (mode + 1) % 3;
            std::printf("[L23] 供给方式: %s\n", modeName(mode));
            if (mode == 0 && kCountLevels[level] > kNaiveCap) {
                std::printf("       （逐个 draw 路径限制为前 %d 个，否则窗口会卡住）\n",
                            kNaiveCap);
            }
            if (mode == 1 && kCountLevels[level] > kUniformCapacity) {
                std::printf("       （uniform 数组只能装 %d 个，其余实例不会被画出）\n",
                            kUniformCapacity);
            }
        }
        if (key == GLFW_KEY_2) {
            animate = !animate;
            std::printf("[L23] 每帧更新实例数据: %s\n",
                        animate ? "开（CPU 重算 + glBufferSubData 上传）" : "关（静态）");
            uploadMatrices(kCountLevels[level], static_cast<float>(glfwGetTime()));
        }
        if (key == GLFW_KEY_3) {
            useIco = !useIco;
            std::printf("[L23] 实例网格: %s\n",
                        useIco ? "二十面体（每实例三角形更多，更偏 GPU bound）"
                               : "立方体（每实例仅 12 个三角形，更偏 CPU bound）");
        }
        if (key == GLFW_KEY_RIGHT_BRACKET) {
            level = glm::min(level + 1, kLevelCount - 1);
            std::printf("[L23] 实例数量 = %d\n", kCountLevels[level]);
            uploadMatrices(kCountLevels[level], static_cast<float>(glfwGetTime()));
        }
        if (key == GLFW_KEY_LEFT_BRACKET) {
            level = glm::max(level - 1, 0);
            std::printf("[L23] 实例数量 = %d\n", kCountLevels[level]);
            uploadMatrices(kCountLevels[level], static_cast<float>(glfwGetTime()));
        }
        if (key == GLFW_KEY_R) {
            const bool a = naiveShader.tryHotReload();
            const bool b = uniformShader.tryHotReload();
            const bool c = arrayShader.tryHotReload();
            if (a || b || c) applyStaticUniforms();
            std::printf("[L23] 热重载: naive=%s uniform=%s array=%s\n",
                        a ? "ok" : "-", b ? "ok" : "-", c ? "ok" : "-");
        }
    });

    double lastX = window.width() / 2.0, lastY = window.height() / 2.0;
    bool firstMouse = true;
    window.setMouseMoveCallback([&](double x, double y) {
        if (firstMouse) { lastX = x; lastY = y; firstMouse = false; return; }
        camera.processMouse(static_cast<float>(x - lastX),
                            static_cast<float>(lastY - y));
        lastX = x; lastY = y;
    });
    window.setScrollCallback([&](double, double yo) {
        camera.processScroll(static_cast<float>(yo));
    });

    const glm::vec3 lightDir = glm::normalize(glm::vec3(-0.5f, -0.6f, -0.4f));

    // 帧率统计：性能对比全靠它，所以每秒打印一次而不是每帧（避免 IO 干扰）。
    float  fpsTimer = 0.0f;
    int    fpsFrames = 0;

    window.setFrameCallback([&](float dt) {
        gfx::Camera::Movement m = gfx::Camera::Movement::None;
        if (window.isKeyDown(GLFW_KEY_W)) m |= gfx::Camera::Movement::Forward;
        if (window.isKeyDown(GLFW_KEY_S)) m |= gfx::Camera::Movement::Back;
        if (window.isKeyDown(GLFW_KEY_A)) m |= gfx::Camera::Movement::Left;
        if (window.isKeyDown(GLFW_KEY_D)) m |= gfx::Camera::Movement::Right;
        if (window.isKeyDown(GLFW_KEY_SPACE))      m |= gfx::Camera::Movement::Up;
        if (window.isKeyDown(GLFW_KEY_LEFT_SHIFT)) m |= gfx::Camera::Movement::Down;
        camera.processKeyboard(m, dt);

        glClearColor(0.015f, 0.02f, 0.04f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        // 小行星是封闭凸体，剔除背面能省掉一半片元 —— 实例很多时这很值钱。
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);

        const glm::mat4 view = camera.viewMatrix();
        const glm::mat4 proj = camera.projectionMatrix(window.aspect());
        const float t = static_cast<float>(glfwGetTime());
        const int  count = kCountLevels[level];
        const gfx::Mesh& rock = useIco ? rockIco : rockCube;

        // --- 中央行星（普通绘制，作为参照物） ---------------------------------
        gfx::pushDebugGroup("L23.planet");
        naiveShader.use();
        naiveShader.setMat4("uView", view);
        naiveShader.setMat4("uProjection", proj);
        naiveShader.setFloat("uUVScale", 1.0f);
        naiveShader.setVec3("uLightDir", lightDir);
        naiveShader.setVec3("uViewPos", camera.position());
        naiveShader.setVec3("uColor", glm::vec3(0.25f, 0.42f, 0.68f));
        naiveShader.setMat4("uModel",
                            glm::rotate(glm::mat4(1.0f), t * 0.06f,
                                        glm::vec3(0.0f, 1.0f, 0.0f)));
        planet.draw();
        gfx::popDebugGroup();

        // 动画开启时才需要每帧重算 + 上传。
        // 这一步是纯粹的 CPU + 传输开销，与用哪条绘制路径无关 ——
        // 开关它可以把「提交开销」和「数据更新开销」分离开来观察。
        if (animate && mode != 0) {
            gfx::pushDebugGroup("L23.upload");
            uploadMatrices(count, t);
            gfx::popDebugGroup();
        }

        const glm::vec3 rockColor(0.55f, 0.48f, 0.42f);

        if (mode == 0) {
            // 路径 A：最朴素的写法。每个实例一次 uniform 设置 + 一次 draw call。
            // 三角形总量与实例化路径完全相同，但帧率会低一个数量级 ——
            // 说明瓶颈根本不在 GPU 画三角形，而在 CPU 提交命令。
            gfx::pushDebugGroup("L23.naive_loop");
            const int drawn = glm::min(count, kNaiveCap);
            naiveShader.use();
            naiveShader.setVec3("uColor", rockColor);
            for (int i = 0; i < drawn; ++i) {
                naiveShader.setMat4("uModel",
                                    asteroidMatrix(belt[static_cast<std::size_t>(i)],
                                                   t, animate));
                rock.draw();
            }
            gfx::popDebugGroup();

        } else if (mode == 1) {
            // 路径 B：uniform 数组 + gl_InstanceID。
            // 一次 draw call，但能画的数量被 uniform 容量卡死在 64 个。
            gfx::pushDebugGroup("L23.uniform_array");
            const int drawn = glm::min(count, kUniformCapacity);
            uniformShader.use();
            uniformShader.setMat4("uView", view);
            uniformShader.setMat4("uProjection", proj);
            uniformShader.setVec3("uLightDir", lightDir);
            uniformShader.setVec3("uViewPos", camera.position());
            uniformShader.setVec3("uColor", rockColor);
            // matrices 已经是连续的 mat4 数组，直接整块上传。
            if (uModelsLoc >= 0) {
                glUniformMatrix4fv(uModelsLoc, drawn, GL_FALSE,
                                   reinterpret_cast<const GLfloat*>(matrices.data()));
            }
            rock.drawInstanced(drawn);
            gfx::popDebugGroup();

        } else {
            // 路径 C：实例化数组。矩阵早就在显存里，
            // 每帧只需要一次 draw call，实例数再大也不改变 CPU 侧成本。
            gfx::pushDebugGroup("L23.instanced_array");
            arrayShader.use();
            arrayShader.setMat4("uView", view);
            arrayShader.setMat4("uProjection", proj);
            arrayShader.setVec3("uLightDir", lightDir);
            arrayShader.setVec3("uViewPos", camera.position());
            arrayShader.setVec3("uColor", rockColor);
            rock.drawInstanced(count);
            gfx::popDebugGroup();
        }

        fpsTimer += dt;
        ++fpsFrames;
        if (fpsTimer >= 1.0f) {
            int drawn = count;
            if (mode == 0)      drawn = glm::min(count, kNaiveCap);
            else if (mode == 1) drawn = glm::min(count, kUniformCapacity);
            std::printf("[L23] %5.1f FPS | %s | 实际绘制 %d / %d 个 | draw call %d 次\n",
                        static_cast<float>(fpsFrames) / fpsTimer,
                        mode == 0 ? "逐个 draw" : (mode == 1 ? "uniform 数组" : "实例化数组"),
                        drawn, count, mode == 0 ? drawn : 1);
            fpsTimer = 0.0f;
            fpsFrames = 0;
        }
    });

    std::printf("[L23] 供给方式: %s | 实例数量: %d\n", modeName(mode), kCountLevels[level]);
    std::printf("[L23] 提示：按 1 在三条路径间切换，对比控制台打印的帧率。\n");

    window.run();

    glDeleteBuffers(1, &instanceVBO);
    return 0;
}
