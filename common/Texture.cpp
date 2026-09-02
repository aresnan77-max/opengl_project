#include "Texture.h"
#include "Debug.h"

// stb_image 是流行的单头文件图像加载库（PNG/JPG/BMP……）。
// STB_IMAGE_IMPLEMENTATION 在整个程序中必须且只能在一个 .cpp 里定义——
// 正是它让函数体（而不仅是声明）在这里真正被编译。本文件就是那个位置。
#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include <stb_image.h>

#include <cstdio>
#include <cstring>

namespace gfx {

Texture::Texture(GLenum target) : target_(target) {
    // 向驱动申请一个纹理“名字”（整数句柄）。此时还没有任何像素
    // 数据——下面的 glTexImage2D 才真正上传像素。
    glGenTextures(1, &id_);
}

Texture::~Texture() {
    // RAII 清理：Texture 对象析构时同时释放 GPU 侧的句柄，
    // 避免泄漏 GPU 上的纹理显存。
    if (id_) glDeleteTextures(1, &id_);
}

TexturePtr Texture::loadFromFile(const std::string& path, bool srgb, bool generateMipmaps) {
    // OpenGL 的纹理原点 (0,0) 在左下角，而大多数图片文件是从左上角开始
    // 存储的。加载时垂直翻转后，着色器里的 UV (0,0) 采到的就是视觉上
    // 左下角的那个像素，与惯例一致。
    stbi_set_flip_vertically_on_load(true);
    int width, height, channels;
    unsigned char* data = stbi_load(path.c_str(), &width, &height, &channels, 0);
    if (!data) {
        std::fprintf(stderr, "[Texture] Failed to load '%s': %s\n",
                     path.c_str(), stbi_failure_reason());
        return nullptr;
    }

    // 根据 stb_image 检测到的颜色通道数选择 GPU 像素格式。
    // internalFormat 是 GPU 的存储格式；format 是源数据的布局。
    // sRGB 格式告诉 GPU 数据是 gamma 编码的（颜色/albedo 贴图的典型情况），
    // 采样时会自动线性化——法线/粗糙度等数据贴图不应使用 sRGB。
    GLenum internalFormat = 0, format = 0;
    if (channels == 1) {
        internalFormat = GL_R8;
        format         = GL_RED;
    } else if (channels == 3) {
        internalFormat = srgb ? GL_SRGB8 : GL_RGB8;
        format         = GL_RGB;
    } else if (channels == 4) {
        internalFormat = srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8;
        format         = GL_RGBA;
    }

    auto tex = std::make_shared<Texture>(GL_TEXTURE_2D);
    tex->type_  = Type::Texture2D;
    tex->width_ = width;
    tex->height_= height;

    // 尽可能使用不可变存储（glTexStorage2D）——现代路径。
    glBindTexture(GL_TEXTURE_2D, tex->id_);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, GL_UNSIGNED_BYTE, data);

    // 环绕方式：UV 坐标超出 [0,1] 时如何采样——GL_REPEAT 平铺纹理，
    // 适合砖墙、草地这类需要重复的纹理。
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    // 过滤方式：纹理被缩小（远处，一个像素覆盖多个纹素）或放大（近处，
    // 一个纹素跨越多个像素）时如何混合像素。Mipmap 是预先生成的一系列
    // 逐级缩小的纹理副本，让远处表面更平滑，减少锯齿/闪烁。
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, generateMipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    if (generateMipmaps) glGenerateMipmap(GL_TEXTURE_2D);

    // 像素数据已被上面的 glTexImage2D 拷入 GPU 内存，
    // stb_image 在 CPU 侧分配的缓冲区不再需要。
    stbi_image_free(data);
    gfx::labelObject(GL_TEXTURE, path, tex->id_);
    return tex;
}

TexturePtr Texture::loadCubemap(const std::string& directory,
                                const std::string (&faces)[6]) {
    // 立方体贴图由 6 张正方形图片组成，像一个盒子的内壁，用于天空盒和
    // 环境反射。GL_TEXTURE_CUBE_MAP_POSITIVE_X..NEGATIVE_Z 是连续的枚举值，
    // 所以 POSITIVE_X + i 可以遍历全部 6 个面（i 取 0..5；顺序必须与
    // `faces` 一致：约定为 +X, -X, +Y, -Y, +Z, -Z）。
    auto tex = std::make_shared<Texture>(GL_TEXTURE_CUBE_MAP);
    tex->type_ = Type::Cubemap;

    // 立方体贴图用 3D 方向向量采样而不是 2D UV，
    // 所以普通 2D 纹理需要的上下翻转在这里不适用。
    stbi_set_flip_vertically_on_load(false);

    // 必须先绑定纹理对象，后续的 glTexImage2D / glTexParameteri 才能
    // 作用于正确的纹理（构造函数只做了 glGenTextures，没有绑定）。
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex->id_);

    for (int i = 0; i < 6; ++i) {
        std::string path = directory + "/" + faces[i];
        int w, h, channels;
        unsigned char* data = stbi_load(path.c_str(), &w, &h, &channels, 0);
        if (!data) {
            std::fprintf(stderr, "[Texture] Cubemap failed to load '%s'\n", path.c_str());
            continue;
        }
        GLenum format = (channels == 4) ? GL_RGBA : GL_RGB;
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, format,
                     w, h, 0, format, GL_UNSIGNED_BYTE, data);
        stbi_image_free(data);
    }

    // GL_CLAMP_TO_EDGE（而不是 GL_REPEAT）可避免两个立方体贴图面
    // 相接处出现可见接缝。
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    gfx::labelObject(GL_TEXTURE, "cubemap", tex->id_);
    return tex;
}

TexturePtr Texture::createEmpty2D(int width, int height,
                                  GLenum internalFormat, GLenum format, GLenum type) {
    // 与 loadFromFile 相同，但不传像素数据（nullptr）——只按给定的
    // 尺寸/格式在 GPU 上预留存储。用于渲染目标（如帧缓冲的颜色附件）
    // 或稍后备着色器程序化填充的纹理。
    auto tex = std::make_shared<Texture>(GL_TEXTURE_2D);
    tex->width_ = width;
    tex->height_= height;

    glBindTexture(GL_TEXTURE_2D, tex->id_);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, nullptr);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return tex;
}

TexturePtr Texture::createEmptyCubemap(int size,
                                       GLenum internalFormat,
                                       GLenum format,
                                       GLenum type) {
    // 6 张方形面，尺寸相同。用于（1）把一张等距柱状图（equirect）环境
    // 贴图转换成立方体、做辐照度/预滤波卷积；（2）点光源阴影的深度立方体。
    auto tex = std::make_shared<Texture>(GL_TEXTURE_CUBE_MAP);
    tex->type_   = Type::Cubemap;
    tex->width_  = size;
    tex->height_ = size;

    glBindTexture(GL_TEXTURE_CUBE_MAP, tex->id_);
    for (int i = 0; i < 6; ++i) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0,
                     internalFormat, size, size, 0, format, type, nullptr);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    gfx::labelObject(GL_TEXTURE, "empty_cubemap", tex->id());
    return tex;
}

void Texture::bind(GLuint unit) const {
    // GPU 有多个纹理“单元”（槽位），同一次绘制可以让着色器采样多张
    // 纹理（如 albedo + 法线贴图）。glActiveTexture 选定后续的
    // glBindTexture 作用于*哪个*单元——这就是 bind() 接收单元索引而不
    // 总用 0 号单元的原因。记住 `unit_` 以便 unbind() 撤销同一槽位。
    unit_ = unit;
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(target_, id_);
}

void Texture::unbind() const {
    glActiveTexture(GL_TEXTURE0 + unit_);
    glBindTexture(target_, 0);
}

}  // namespace gfx
