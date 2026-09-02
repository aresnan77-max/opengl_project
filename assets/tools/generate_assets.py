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
           用于演示 gfx::Material 的标量回退值。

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
    # Assimp 会把它读成 aiTextureType_DIFFUSE → gfx::Material::albedo。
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
    # gfx::Material::albedo 为空，着色器回退到 baseColor（Kd）。
    with open(os.path.join(directory, "sphere.mtl"), "w", encoding="utf-8") as f:
        f.write("# 球体材质 —— 纯色（无贴图），用于演示材质标量回退\n"
                "newmtl sphere_mat\n"
                "Kd 1.0 0.5 0.31\n"
                "Ks 0.5 0.5 0.5\n"
                "Ns 64.0\n")


# ---------------------------------------------------------------------------
# 确定性伪随机数 —— 让每一次生成出的“噪声”图案完全一致（便于版本管理）。
# 用一个简单的整数散列 + xorshift，不依赖 Python 的 random 模块（其种子
# 跨平台不稳定）。所有图案（天空云朵、PBR 粗糙度、法线贴图）都可复现。
# ---------------------------------------------------------------------------
def _hash_seed(x, y, seed):
    h = seed * 374761393 + x * 668265263
    h = (h ^ (h >> 13)) * 1274126177
    return (h ^ (h >> 16)) & 0xFFFFFFFF


def _noise2(x, y, seed):
    """值噪声：把整数栅格上的随机值做双线性插值，得到平滑的 [0,1) 波动。"""
    xi, yi = int(x), int(y)
    fx, fy = x - xi, y - yi
    fx = fx * fx * (3.0 - 2.0 * fx)   # smoothstep 平滑插值
    fy = fy * fy * (3.0 - 2.0 * fy)
    a = (_hash_seed(xi, yi, seed) & 0xFFFF) / 65536.0
    b = (_hash_seed(xi + 1, yi, seed) & 0xFFFF) / 65536.0
    c = (_hash_seed(xi, yi + 1, seed) & 0xFFFF) / 65536.0
    d = (_hash_seed(xi + 1, yi + 1, seed) & 0xFFFF) / 65536.0
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy


# ---------------------------------------------------------------------------
# 天空盒：6 张面组成一个立方体环境（带太阳圆盘 + 云层）。
# L21 用它做天空盒；L26 反射；L30–32 用它当 PBR 的环境源（亮度偏低，
# 但对教学足够——阴影与反射的方向感清晰可见）。
# 面序按 gl 约定：+X, -X, +Y, -Y, +Z, -Z。
# ---------------------------------------------------------------------------
SKY_FACES = ("px", "nx", "py", "ny", "pz", "nz")


def _sky_color(dx, dy, dz, sun_dir):
    """给定一个朝外单位方向 (dx,dy,dz) 返回天空 RGB 像素。太阳放 +Z 天顶偏上。"""
    y = dy   # 屏幕向上 = 世界 +Y
    # 垂直渐变：地平线偏白暖，越高越深蓝。
    t = max(0.0, min(1.0, (y + 0.15) / 1.2))
    base_r = 0.32 + 0.30 * t
    base_g = 0.48 + 0.30 * t
    base_b = 0.62 + 0.30 * t

    # 云层：两个不同尺度的噪声叠加，只在 y 较高处才显云。
    n = _noise2(dx * 9.0 + 0.3, dz * 9.0, 101) * 0.7 \
        + _noise2(dx * 23.0, dz * 23.0, 202) * 0.3
    cloud = max(0.0, (n - 0.55) * 3.0)
    cloud *= max(0.0, (y - 0.05))
    r = base_r + cloud * 0.35
    g = base_g + cloud * 0.35
    b = base_b + cloud * 0.40

    # 太阳圆盘：方向接近 sun_dir 时叠加亮黄色。
    d = (dx * sun_dir[0] + dy * sun_dir[1] + dz * sun_dir[2])
    sun = max(0.0, (d - 0.995) / 0.005)      # 只在高亮区域出现
    r = r * (1 - sun) + 1.00 * sun
    g = g * (1 - sun) + 0.85 * sun
    b = b * (1 - sun) + 0.45 * sun

    return (min(255, int(r * 255)), min(255, int(g * 255)), min(255, int(b * 255)))


def make_skybox(directory, size=256):
    """生成 6 张方形天空面 PNG。太陽位置固定为 +Z 偏上，任何相机角度都一致。"""
    os.makedirs(directory, exist_ok=True)
    sun_dir = (0.0, 0.35, 1.0)  # 大致 +Z 偏上
    norm = math.sqrt(sum(c * c for c in sun_dir))
    sun_dir = tuple(c / norm for c in sun_dir)

    # 各面的局部坐标系：方向向量 (dx,dy,dz) = u*u_axis + v*v_axis + w*w_axis
    face_axes = {
        # 名: (该面朝外的轴向, U 方向, V 方向)
        "px": ((1, 0, 0), (0, 0, -1), (0, 1, 0)),
        "nx": ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
        "py": ((0, 1, 0), (1, 0, 0), (0, 0, 1)),
        "ny": ((0, -1, 0), (1, 0, 0), (0, 0, -1)),
        "pz": ((0, 0, 1), (1, 0, 0), (0, 1, 0)),
        "nz": ((0, 0, -1), (-1, 0, 0), (0, 1, 0)),
    }
    for f in SKY_FACES:
        w_axis, u_axis, v_axis = face_axes[f]
        rows = []
        for vy in range(size):
            row = bytearray()
            # 画像素：v 从顶(1)→底(-1)
            v = 1.0 - 2.0 * vy / (size - 1)
            for vx in range(size):
                u = 2.0 * (vx / (size - 1)) - 1.0
                dx = u * u_axis[0] + v * v_axis[0] + w_axis[0]
                dy = u * u_axis[1] + v * v_axis[1] + w_axis[1]
                dz = u * u_axis[2] + v * v_axis[2] + w_axis[2]
                n = math.sqrt(dx * dx + dy * dy + dz * dz)
                row += bytes(_sky_color(dx / n, dy / n, dz / n, sun_dir))
            rows.append(row)
        write_png(os.path.join(directory, f + ".png"), size, size, rows)
    print(f"  - skybox/  天空盒 6 面 ({size}x{size})")


# ---------------------------------------------------------------------------
# 法线贴图 + 高度贴图：用于 L24（法线贴图）与 L25（视差贴图）。
# 图案选择“石砖”——法线偏转与高度起伏都比较明显，便于观察效果。
# ---------------------------------------------------------------------------
def make_normal_height(directory, size=256, bricks=5):
    """生成一张法线贴图(fN.png)与一张高度贴图(fH.png)。"""
    os.makedirs(directory, exist_ok=True)
    mortar = size / bricks / 6.0   # 灰缝宽度
    brick_w = size / bricks
    brick_h = size / bricks * 0.5
    rows_n, rows_h = [], []
    # 砖缝错位：奇数行偏移半块
    for vy in range(size):
        y = vy / size
        row_n = bytearray()
        row_h = bytearray()
        for vx in range(size):
            x = vx / size
            bcol = int(y / brick_h)          # 行号
            offset = 0.5 * (bcol % 2) * brick_w
            bx = (x * size - offset) % brick_w
            by = (y * size) % brick_h
            # 到最近砖缝的距离
            dm = max(brick_w / 2 - abs(bx - brick_w / 2),
                     brick_h / 2 - abs(by - brick_h / 2))
            in_mortar = dm < mortar / 2

            # 砖面的细噪声：既影响高度也影响法线，让表面不那么光秃。
            n = _noise2(x * 60, y * 60, 7)
            h = (0.75 + 0.25 * n) if not in_mortar else 0.15
            hv = int(h * 255)
            row_h += bytes((hv, hv, hv))

            # 法线：默认朝 +Z；在砖面上依据噪声做轻微偏转，凹陷处平缓。
            if in_mortar:
                nx, ny = 0, 0
            else:
                nx = (n - 0.5) * 0.6
                ny = (n - 0.5) * 0.6
            # 从高度图近似梯度（左/上邻之差）——这更接近真实世界的法线来源。
            nl = _noise2((x - 1.0 / size) * 60, y * 60, 7)
            nu = _noise2(x * 60, (y - 1.0 / size) * 60, 7)
            gx = n - nl
            gy = n - nu
            nx = gx * 2.2
            ny = gy * 2.2
            # 单位化并映射到 RGB（法线贴图存的是 [0,1]）
            m = math.sqrt(nx * nx + ny * ny + 1.0)
            r = int((nx / m * 0.5 + 0.5) * 255)
            g = int((ny / m * 0.5 + 0.5) * 255)
            b = int((1.0 / m * 0.5 + 0.5) * 255)
            row_n += bytes((r, g, b))
        rows_n.append(row_n)
        rows_h.append(row_h)

    write_png(os.path.join(directory, "normal.png"), size, size, rows_n)
    write_png(os.path.join(directory, "height.png"), size, size, rows_h)
    print(f"  - texgen/  法线贴图 normal.png + 高度贴图 height.png ({size}x{size})")


# ---------------------------------------------------------------------------
# PBR 材质贴图：albedo（反照率色）/ metallic（金属度）/ roughness（粗糙度）。
# L29–L32 使用。生成两种材质：粗糙锈铁 与 光洁金板。
# ---------------------------------------------------------------------------
def make_pbr_material(directory, name, base_albedo, metallic_val, rough_a):
    """用确定噪声生成一套 PBR 三件套。base_albedo 是 RGB 三元组基调。"""
    os.makedirs(directory, exist_ok=True)
    size = 256
    rows_a, rows_m, rows_r = [], [], []
    for vy in range(size):
        row_a, row_m, row_r = bytearray(), bytearray(), bytearray()
        for vx in range(size):
            x = vx / size
            n1 = _noise2(x * 40, vy / size * 40, 11)
            n2 = _noise2(x * 80 + 3, vy / size * 80 + 7, 5)
            speck = _noise2(x * 140, vy / size * 140, 3)
            # albedo：基调上叠一点颜色起伏 + 斑点
            tint = 0.85 + 0.3 * n1 + 0.12 * n2
            speck_boost = 1.0 + 0.5 * (1.0 if speck > 0.72 else 0.0)
            ar = min(255, int(base_albedo[0] * tint * speck_boost))
            ag = min(255, int(base_albedo[1] * tint * speck_boost))
            ab = min(255, int(base_albedo[2] * tint * speck_boost))
            row_a += bytes((ar, ag, ab))
            # metallic：整体金属度之上，锈斑处降为 0（非金属）
            rust = 1.0 if n2 > 0.6 else 0.0
            mv = int((metallic_val * (1 - rust)) * 255)
            row_m += bytes((mv, mv, mv))
            # roughness：围绕一个均值波动
            rv = int(clamp01(rough_a + (n1 - 0.5) * 0.4) * 255)
            row_r += bytes((rv, rv, rv))
        rows_a.append(row_a)
        rows_m.append(row_m)
        rows_r.append(row_r)
    write_png(os.path.join(directory, name + "_albedo.png"), size, size, rows_a)
    write_png(os.path.join(directory, name + "_metallic.png"), size, size, rows_m)
    write_png(os.path.join(directory, name + "_roughness.png"), size, size, rows_r)
    print(f"  - pbr/{name}/ albedo/metallic/roughness ({size}x{size})")


def clamp01(v):
    return max(0.0, min(1.0, v))


def main():
    TEXT_DIR = os.path.normpath(os.path.join(HERE, "..", "textures"))
    write_cube_obj(os.path.join(MODELS_DIR, "cube"))
    write_sphere_obj(os.path.join(MODELS_DIR, "sphere"))
    print(f"[generate_assets] 资源已生成到: {MODELS_DIR}")
    print("  - cube/   cube.obj + cube.mtl + checker.png （带贴图）")
    print("  - sphere/ sphere.obj + sphere.mtl           （纯色材质）")
    print("[generate_assets] 附加纹理资源 -> " + TEXT_DIR)

    # L21/L26/L30-32 天空盒
    make_skybox(os.path.join(TEXT_DIR, "skybox"))
    # L24/L25 法线 + 视差贴图
    make_normal_height(os.path.join(TEXT_DIR, "texgen"))
    # L29-32 PBR 材质（粗糙锈铁 + 光洁金板）
    make_pbr_material(os.path.join(TEXT_DIR, "pbr", "rusted_iron"),
                      "rusted", (0.55, 0.35, 0.2), 0.9, 0.7)
    make_pbr_material(os.path.join(TEXT_DIR, "pbr", "gold"),
                      "gold", (0.95, 0.72, 0.18), 1.0, 0.25)


if __name__ == "__main__":
    main()
