#include "Model.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <assimp/material.h>

#include <cstdio>

namespace gfx {

Model::Model(const std::string& path) {
    Assimp::Importer importer;
    // Assimp 把几十种 3D 文件格式（.obj、.fbx、.gltf……）读入统一的内存
    // 场景图。下面这些后处理标志让 Assimp 在我们接触数据之前先做有用的
    // 预处理：
    //   Triangulate           ——把四边形/多边形转成三角形（GL 原生只会画
    //                            三角形/线/点）
    //   GenSmoothNormals      ——文件没有法线时计算平滑的逐顶点法线
    //   FlipUVs               ——翻转 UV 以匹配 OpenGL 左下角的纹理原点
    //   CalcTangentSpace      ——计算切线/副切线，片元着色器里的法线贴图
    //                            需要它们
    //   JoinIdenticalVertices ——合并重复顶点，让索引绘制（EBO）真正减少
    //                            顶点数量
    const aiScene* scene = importer.ReadFile(path,
        aiProcess_Triangulate
      | aiProcess_GenSmoothNormals
      | aiProcess_FlipUVs
      | aiProcess_CalcTangentSpace
      | aiProcess_JoinIdenticalVertices);

    if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE || !scene->mRootNode) {
        std::fprintf(stderr, "[Model] Assimp error: %s\n", importer.GetErrorString());
        return;
    }

    // 模型文件里记录的纹理路径是相对于模型自身所在目录的，而不是相对
    // 于程序的工作目录——所以先记下这个目录，稍后在 loadCachedTexture()
    // 里用它拼出完整路径。
    std::string directory = path.substr(0, path.find_last_of("/\\"));
    processNode(directory, scene->mRootNode, scene);
}

// Assimp 把场景组织成节点树（用于层级变换，例如角色的手臂节点挂在
// 躯干节点下），每个节点可以引用场景平面数组中的零个或多个网格。
// 这个函数递归遍历整棵树，把找到的每个网格摊平进 `meshes_`——丢弃
// 层级关系，因为这些课程不做骨骼动画，只是把所有网格按一个平铺
// 列表画出来。
void Model::processNode(const std::string& directory, const aiNode* node,
                        const aiScene* scene) {
    for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
        aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
        meshes_.push_back(processMesh(directory, mesh, scene));
    }
    for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        processNode(directory, node->mChildren[i], scene);
    }
}

// 把一个 Assimp aiMesh（Assimp 自己的顶点/索引布局）转换成我们引擎的
// Vertex/MeshData 结构，再交给 Mesh 上传到 GPU 的 VAO/VBO/EBO。
MeshPtr Model::processMesh(const std::string& directory, const aiMesh* mesh,
                           const aiScene* scene) {
    MeshData data;
    data.vertices.reserve(mesh->mNumVertices);
    for (unsigned int i = 0; i < mesh->mNumVertices; ++i) {
        Vertex v{};
        v.position = glm::vec3(mesh->mVertices[i].x, mesh->mVertices[i].y, mesh->mVertices[i].z);
        if (mesh->HasNormals()) {
            v.normal = glm::vec3(mesh->mNormals[i].x, mesh->mNormals[i].y, mesh->mNormals[i].z);
        }
        // Assimp 每个顶点最多支持 8 个 UV 通道（mTextureCoords[0..7]）；
        // 我们只关心通道 0——albedo/法线等贴图使用的主 UV 集。若网格
        // 完全没有 UV，该指针为 null。
        if (mesh->mTextureCoords[0]) {
            v.texCoord = glm::vec2(mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y);
        }
        if (mesh->HasTangentsAndBitangents()) {
            v.tangent   = glm::vec3(mesh->mTangents[i].x, mesh->mTangents[i].y, mesh->mTangents[i].z);
            v.bitangent = glm::vec3(mesh->mBitangents[i].x, mesh->mBitangents[i].y, mesh->mBitangents[i].z);
        }
        data.vertices.push_back(v);
    }

    // 每个 aiFace 是一个三角形（经过 aiProcess_Triangulate 之后），保存
    // 3 个指向上面顶点数组的索引——这正是 EBO（索引缓冲）需要的数据。
    for (unsigned int i = 0; i < mesh->mNumFaces; ++i) {
        const aiFace& face = mesh->mFaces[i];
        for (unsigned int j = 0; j < face.mNumIndices; ++j) {
            data.indices.push_back(face.mIndices[j]);
        }
    }

    // 为每个网格加载对应材质, 保证 materials_ 与 meshes_ 一一对应
    if (mesh->mMaterialIndex < scene->mNumMaterials) {
        materials_.push_back(
            processMaterial(directory, scene->mMaterials[mesh->mMaterialIndex]));
    } else {
        materials_.emplace_back();  // 默认材质
    }

    return std::make_shared<Mesh>(data, mesh->mName.C_Str());
}

TexturePtr Model::loadCachedTexture(const std::string& directory,
                                    const std::string& file, bool srgb) {
    // Assimp 可能返回反斜杠路径; 统一到正斜杠后拼接
    std::string rel = file;
    for (char& c : rel) if (c == '\\') c = '/';
    const std::string full = directory + "/" + rel;

    // 一个模型中的多个网格常复用同一张纹理（如角色的多个部件都用
    // “skin.png”）——按拼好的完整路径缓存，保证每张唯一的图片只
    // 上传 GPU 一次。
    if (auto it = textureCache_.find(full); it != textureCache_.end()) {
        return it->second;
    }
    TexturePtr tex = Texture::loadFromFile(full, srgb);
    textureCache_[full] = tex;   // 失败也缓存 (nullptr), 避免重复尝试
    return tex;
}

// 读取一个 Assimp 材质，把它提供的贴图和标量回退值填进我们自己的
// Material 结构（见 Model.h）。不同文件格式对概念上相同的贴图使用不同
// 的“类型”标签（如老式 OBJ 的 diffuse 与 glTF 的 PBR base color）——
// 下面的表负责把这些命名差异统一调和到我们单一的
// albedo/normal/metallic/roughness/ao/emissive 槽位方案上。
Material Model::processMaterial(const std::string& directory,
                                const aiMaterial* material) {
    Material m;

    // 表中每行是“这种 Assimp 纹理类型”→“Material 的这个字段”的映射。
    // `TexturePtr Material::*slot` 是指向成员的指针：它让下面的循环每次
    // 迭代写入*不同*的 Material 字段（m.*(entry.slot) = ...），避免为每种
    // 纹理类型写一大串 if/else。
    // 按纹理类型取第一张贴图; 颜色类 (albedo/emissive) 用 sRGB,
    // 数据类 (normal/metallic/roughness/ao) 用线性空间
    const struct { aiTextureType type; TexturePtr Material::*slot; bool srgb; } table[] = {
        {aiTextureType_DIFFUSE,           &Material::albedo,    true},
        {aiTextureType_BASE_COLOR,        &Material::albedo,    true},
        {aiTextureType_NORMALS,           &Material::normal,    false},
        {aiTextureType_HEIGHT,            &Material::normal,    false},  // OBJ 惯例: bump 存在 HEIGHT
        {aiTextureType_METALNESS,         &Material::metallic,  false},
        {aiTextureType_DIFFUSE_ROUGHNESS, &Material::roughness, false},
        {aiTextureType_SHININESS,         &Material::roughness, false},
        {aiTextureType_AMBIENT_OCCLUSION, &Material::ao,        false},
        {aiTextureType_LIGHTMAP,          &Material::ao,        false},
        {aiTextureType_EMISSIVE,          &Material::emissive,  true},
    };
    for (const auto& entry : table) {
        if (m.*(entry.slot)) continue;  // 已由更高优先级的类型填充
        if (material->GetTextureCount(entry.type) == 0) continue;
        aiString path;
        if (material->GetTexture(entry.type, 0, &path) == AI_SUCCESS && path.length > 0) {
            m.*(entry.slot) = loadCachedTexture(directory, path.C_Str(), entry.srgb);
        }
    }

    // 标量参数 (无贴图时的回退值)
    aiColor3D color(1.0f, 1.0f, 1.0f);
    if (material->Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS) {
        m.baseColor = glm::vec3(color.r, color.g, color.b);
    }
    float scalar = 0.0f;
    if (material->Get(AI_MATKEY_METALLIC_FACTOR, scalar) == AI_SUCCESS) {
        m.metallicF = scalar;
    }
    if (material->Get(AI_MATKEY_ROUGHNESS_FACTOR, scalar) == AI_SUCCESS) {
        m.roughnessF = scalar;
    }
    return m;
}

void Model::draw(const Shader& shader) const {
    for (size_t i = 0; i < meshes_.size(); ++i) {
        if (i < materials_.size()) {
            const Material& m = materials_[i];
            // 把每张存在的纹理绑到固定单元（0-5）；着色器的 sampler
            // uniform 必须设为同样的单元号（通常在链接后设置一次），
            // 采样才能正常工作。
            if (m.albedo)    m.albedo->bind(0);
            if (m.normal)    m.normal->bind(1);
            if (m.metallic)  m.metallic->bind(2);
            if (m.roughness) m.roughness->bind(3);
            if (m.ao)        m.ao->bind(4);
            if (m.emissive)  m.emissive->bind(5);
        }
        meshes_[i]->draw();
    }
}

}  // namespace gfx
