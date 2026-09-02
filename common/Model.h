#pragma once

#include "Mesh.h"
#include "Texture.h"
#include "Shader.h"

#include <glm/glm.hpp>

#include <unordered_map>

// 前向声明私有 API 用到的 Assimp 类型。Assimp 的类型在全局命名空间中，
// 所以这些前向声明不能写进 namespace gfx——否则名称查找会去找并不存在
// 的 gfx::aiNode。
struct aiNode;
struct aiMesh;
struct aiScene;
struct aiMaterial;

namespace gfx {

/**
 * @struct Material
 * @brief 一个网格的材质：纹理贴图 + 标量参数。
 *
 * 对应 PBR 风格的材质：albedo（基础色）、normal（法线）、metallic
 * （金属度）、roughness（粗糙度）、AO（环境光遮蔽），外加 emissive
 * （自发光）。较简单的课程只绑定 `albedo`；着色器按需取用。
 */
struct Material {
    TexturePtr albedo;
    TexturePtr normal;
    TexturePtr metallic;
    TexturePtr roughness;
    TexturePtr ao;
    TexturePtr emissive;

    glm::vec3 baseColor   {1.0f};
    float     metallicF   {0.0f};
    float     roughnessF  {1.0f};
};

/**
 * @class Model
 * @brief 通过 Assimp 加载 3D 模型并绘制其所有网格。
 *
 * 每个 Assimp 网格被转为一个 `gfx::Mesh`，并配上一个 `Material`
 * （引用从模型同目录加载的纹理）。绘制时遍历网格，把相关纹理绑到
 * 着色器的采样器槽位，然后发起绘制调用。
 */
class Model {
public:
    Model() = default;
    explicit Model(const std::string& path);

    /// 用已绑定的 @shader 绘制全部网格。
    void draw(const Shader& shader) const;

    [[nodiscard]] const std::vector<MeshPtr>& meshes() const { return meshes_; }
    [[nodiscard]] const std::vector<Material>& materials() const { return materials_; }
    [[nodiscard]] bool loaded() const { return !meshes_.empty(); }

private:
    void processNode(const std::string& directory, const aiNode* node,
                     const aiScene* scene);
    MeshPtr processMesh(const std::string& directory, const aiMesh* mesh,
                        const aiScene* scene);
    Material processMaterial(const std::string& directory,
                             const aiMaterial* material);
    TexturePtr loadCachedTexture(const std::string& directory,
                                 const std::string& file, bool srgb);

    std::vector<MeshPtr>   meshes_;
    std::vector<Material>  materials_;   // 与 meshes_ 一一对应
    std::unordered_map<std::string, TexturePtr> textureCache_;  // 避免重复加载
};

using ModelPtr = std::shared_ptr<Model>;

}  // namespace gfx
