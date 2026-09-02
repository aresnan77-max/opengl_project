#pragma once

#include "Mesh.h"

#include <glm/glm.hpp>

#include <string>

namespace gfx {

/**
 * @namespace geometry
 * @brief 程序化网格生成器：课程中常用的基础几何体——立方体、球体、
 *        平面、四边形、圆柱、圆环。
 *
 * 所有生成器都返回 `MeshData`，可直接包进一个 `Mesh` 使用。每个顶点
 * 携带位置、法线、UV、切线和副切线，因此同一份几何体能直接用于
 * 光照、法线贴图和视差贴图等场景。
 */
namespace geometry {

/// XY 平面上朝 +Z 的 1×1 四边形。适合全屏 pass。
MeshData quad(float size = 1.0f);

/// 全屏三角形（3 个顶点）——后处理 pass 的现代替代方案，
/// 相比四边形避免了对角线接缝问题。
MeshData fullscreenTriangle();

/// 以原点为中心的单位立方体，各轴跨度 [-0.5, 0.5]。
MeshData cube(float size = 1.0f);

/// 经纬线细分生成的单位球（半径 1）。
MeshData sphere(float radius = 1.0f, int slices = 32, int stacks = 16);

/// XZ 平面上的平坦平面，细分为 @xSegments × @ySegments 格。
MeshData plane(float width = 1.0f, float depth = 1.0f,
               int xSegments = 1, int ySegments = 1);

/// 沿 Y 轴的圆柱体。
MeshData cylinder(float radius = 0.5f, float height = 1.0f,
                  int segments = 32);

/// 绕 Y 轴的圆环体。
MeshData torus(float outerRadius = 0.35f, float innerRadius = 0.15f,
               int segments = 32, int sides = 16);

/// 二十面体细分球（icosphere），比经纬球顶点分布更均匀。
MeshData icosphere(float radius = 1.0f, int subdivisions = 2);

}  // namespace geometry

}  // namespace gfx
