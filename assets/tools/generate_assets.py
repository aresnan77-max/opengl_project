#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 Stage 3 课程所需的示例资源（模型 + 纹理）。

用法：
    python assets/tools/generate_assets.py

生成内容：
    assets/models/cube/cube.obj + cube.mtl + checker.png
        —— 带 UV 与逐面法线的立方体，材质引用棋盘格纹理（map_Kd）。
    assets/models/sphere/sphere.obj + sphere.mtl
        —— UV 球（平滑法线），材质只有漫反射颜色 Kd（无贴图），
           用于演示 gl::Material 的标量回退值。

所有资源都是确定性的：重复运行会得到完全相同的文件，便于纳入版本管理。
"""

import math
import os
import struct
import zlib

# 输出目录：assets/models/（本脚本位于 assets/tools/ 下）
HERE = os.path.dirname(os.path.abspath(__file__))
MODELS_DIR = os.path.normpath(os.path.join(HERE, "..", "models"))


# ---------------------------------------------------------------------------
# 极简 PNG 写入器（不依赖 Pillow）
#
# PNG 结构：8 字节签名 + 若干个“块”（IHDR 头部 / IDAT 图像数据 / IEND 结束）。
# 每个块 = 长度(4) + 类型(4) + 数据 + CRC32(4)。图像数据是逐行的：
# 每行以 1 字节滤波器类型开头（0 = 无滤波），随后是该行的 RGB 字节，
# 全部行拼接后用 zlib 压缩。
# ---------------------------------------------------------------------------
def write_png(path, width, height, rows):
    """rows: 长度为 height 的列表，每项是该行 width*3 字节的 RGB 数据。"""
    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)  # 8 位 RGB
    raw = b"".join(b"\x00" + bytes(row) for row in rows)
    idat = zlib.compress(raw, 9)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
                + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


def make_checker_png(path, size=256, cells=8):
    """暖橙/冷蓝双色棋盘格，L13–L15 的立方体漫反射贴图。"""
    cell = size // cells
    rows = []
    for y in range(size):
        row = bytearray()
        for x in range(size):
            on = ((x // cell) + (y // cell)) % 2 == 0
            row += bytes((255, 128, 50)) if on else bytes((50, 128, 255))
        rows.append(row)
    write_png(path, size, size, rows)


# ---------------------------------------------------------------------------
# OBJ 生成
#
# OBJ 是纯文本格式：
#   v  x y z        —— 顶点位置
#   vt u v          —— 纹理坐标
#   vn x y z        —— 法线
#   f  v/vt/vn ...  —— 面（索引从 1 开始！）
# 这也是 L13 课程讲解 Assimp 时对照阅读的素材。
# ---------------------------------------------------------------------------
def write_cube_obj(directory):
    """24 顶点（逐面法线 + UV）36 索引的立方体，边长 1，中心在原点。"""
    os.makedirs(directory, exist_ok=True)

    # 每个面: (法线, 四个顶点位置, 对应的四个 UV)
    faces = [
        # +Z 前面
        ((0, 0, 1), [(-.5, -.5, .5), (.5, -.5, .5), (.5, .5, .5), (-.5, .5, .5)]),
        # -Z 后面
        ((0, 0, -1), [(.5, -.5, -.5), (-.5, -.5, -.5), (-.5, .5, -.5), (.5, .5, -.5)]),
        # +X 右面
        ((1, 0, 0), [(.5, -.5, .5), (.5, -.5, -.5), (.5, .5, -.5), (.5, .5, .5)]),
        # -X 左面
        ((-1, 0, 0), [(-.5, -.5, -.5), (-.5, -.5, .5), (-.5, .5, .5), (-.5, .5, -.5)]),
        # +Y 顶面
        ((0, 1, 0), [(-.5, .5, .5), (.5, .5, .5), (.5, .5, -.5), (-.5, .5, -.5)]),
        # -Y 底面
        ((0, -1, 0), [(-.5, -.5, -.5), (.5, -.5, -.5), (.5, -.5, .5), (-.5, -.5, .5)]),
    ]
    uvs = [(0, 0), (1, 0), (1, 1), (0, 1)]

    lines = ["# 教学用立方体 —— 由 generate_assets.py 生成",
             "mtllib cube.mtl", "o cube", "usemtl cube_mat"]
    vi = ti = ni = 0
    face_lines = []
    for normal, verts in faces:
        base_v = vi + 1  # OBJ 索引从 1 开始
        for p in verts:
            lines.append(f"v {p[0]:.4f} {p[1]:.4f} {p[2]:.4f}")
            vi += 1
        for uv in uvs:
            lines.append(f"vt {uv[0]:.4f} {uv[1]:.4f}")
            ti += 1
        lines.append(f"vn {normal[0]:.4f} {normal[1]:.4f} {normal[2]:.4f}")
        ni += 1
        idx = [(base_v + k, base_v + k, ni) for k in range(4)]
        # 四边形拆成两个三角形（0,1,2) 与 (0,2,3)，保持逆时针环绕
        for tri in ((0, 1, 2), (0, 2, 3)):
            face_lines.append("f " + " ".join(f"{idx[k][0]}/{idx[k][1]}/{idx[k][2]}"
                                              for k in tri))
    lines += face_lines

    with open(os.path.join(directory, "cube.obj"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    # MTL：材质文件。map_Kd 指向同目录的棋盘格贴图，
    # Assimp 会把它读成 aiTextureType_DIFFUSE → gl::Material::albedo。
    with open(os.path.join(directory, "cube.mtl"), "w", encoding="utf-8") as f:
        f.write("# 立方体材质 —— 棋盘格漫反射贴图\n"
                "newmtl cube_mat\n"
                "Kd 1.0 1.0 1.0\n"
                "Ks 0.3 0.3 0.3\n"
                "Ns 32.0\n"
                "map_Kd checker.png\n")

    make_checker_png(os.path.join(directory, "checker.png"))


def write_sphere_obj(directory, stacks=32, slices=48, radius=1.0):
    """UV 球：平滑法线（法线 = 归一化位置），无贴图（材质只有 Kd 颜色）。

    stacks 越大球面越平滑；默认参数约 3000 个三角形——足以体现
    “手写顶点不现实、必须用建模工具 + 加载库”的动机。
    """
    os.makedirs(directory, exist_ok=True)

    lines = ["# 教学用 UV 球 —— 由 generate_assets.py 生成",
             "mtllib sphere.mtl", "o sphere", "usemtl sphere_mat"]

    # 顶点：从北极 (stack 0) 到南极 (stack stacks)。
    # theta = 纬度角 [0, π]，phi = 经度角 [0, 2π)。
    for i in range(stacks + 1):
        theta = math.pi * i / stacks
        sin_t, cos_t = math.sin(theta), math.cos(theta)
        for j in range(slices):
            phi = 2.0 * math.pi * j / slices
            x = radius * sin_t * math.cos(phi)
            y = radius * cos_t
            z = radius * sin_t * math.sin(phi)
            lines.append(f"v {x:.6f} {y:.6f} {z:.6f}")
            lines.append(f"vt {j / slices:.6f} {1.0 - i / stacks:.6f}")
            # 单位球上，归一化位置即为平滑法线
            nx, ny, nz = x / radius, y / radius, z / radius
            lines.append(f"vn {nx:.6f} {ny:.6f} {nz:.6f}")

    # 索引：相邻两行顶点带之间缝出三角形（OBJ 索引从 1 开始）
    def vid(i, j):
        return i * slices + (j % slices) + 1

    for i in range(stacks):
        for j in range(slices):
            a, b = vid(i, j), vid(i, j + 1)
            c, d = vid(i + 1, j), vid(i + 1, j + 1)
            if i != 0:  # 北极处第一个三角形退化，跳过
                lines.append(f"f {a}/{a}/{a} {c}/{c}/{c} {d}/{d}/{d}")
            if i != stacks - 1:  # 南极同理
                lines.append(f"f {a}/{a}/{a} {d}/{d}/{d} {b}/{b}/{b}")

    with open(os.path.join(directory, "sphere.obj"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    # 无贴图材质：只有漫反射颜色。Assimp 读不到 map_Kd 时，
    # gl::Material::albedo 为空，着色器回退到 baseColor（Kd）。
    with open(os.path.join(directory, "sphere.mtl"), "w", encoding="utf-8") as f:
        f.write("# 球体材质 —— 纯色（无贴图），用于演示材质标量回退\n"
                "newmtl sphere_mat\n"
                "Kd 1.0 0.5 0.31\n"
                "Ks 0.5 0.5 0.5\n"
                "Ns 64.0\n")


def main():
    write_cube_obj(os.path.join(MODELS_DIR, "cube"))
    write_sphere_obj(os.path.join(MODELS_DIR, "sphere"))
    print(f"[generate_assets] 资源已生成到: {MODELS_DIR}")
    print("  - cube/   cube.obj + cube.mtl + checker.png （带贴图）")
    print("  - sphere/ sphere.obj + sphere.mtl           （纯色材质）")


if __name__ == "__main__":
    main()
