cmake_minimum_required(VERSION 3.20)
project(opengl_learn LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Global flags
# ---------------------------------------------------------------------------
if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

# Force the loader to use the highest available context on the machine.
add_compile_definitions(
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    GLM_ENABLE_EXPERIMENTAL
)

# ---------------------------------------------------------------------------
# Dependency fetching (everything is downloaded at configure time)
# ---------------------------------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# Silence warnings from third-party headers.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(OPGL_WARN_DISABLE -Wno-deprecated-declarations)
endif()

# --- GLFW -----------------------------------------------------------------
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(glfw)

# --- GLM ------------------------------------------------------------------
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG        1.0.1
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(glm)

# --- GLAD v2 --------------------------------------------------------------
# glad_add_library() is the supported entry point: it generates the loader
# sources and creates the `glad` target.  We request gl:core=4.6 so the
# loader covers everything from the 3.3 fundamentals through the 4.6
# advanced lessons (compute, SSBO, DSA, bindless, …).
#
# glad's real project file lives in the `cmake/` subdirectory, so we use
# SOURCE_SUBDIR to point FetchContent there.
FetchContent_Declare(
    glad
    GIT_REPOSITORY https://github.com/Dav1dde/glad.git
    GIT_TAG        v2.0.8
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  cmake
)
FetchContent_MakeAvailable(glad)

# Generate a static glad loader for OpenGL 4.6 core.  This produces the
# `glad/gl.h` header and `glad.c` source under the build directory.
glad_add_library(glad STATIC API gl:core=4.6)

# --- stb_image (header-only) ---------------------------------------------
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        master
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(stb)
# stb is header-only; expose its include directory through the common lib.
set(STB_INCLUDE_DIR ${stb_SOURCE_DIR})

# --- Assimp ---------------------------------------------------------------
# Assimp enables -Werror by default, which breaks on MinGW because its
# bundled poly2tri contrib emits MSVC-specific `#pragma warning` directives
# that GCC flags as unknown-pragmas.  Disable warnings-as-errors here.
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    assimp
    GIT_REPOSITORY https://github.com/assimp/assimp.git
    GIT_TAG        v5.4.3
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(assimp)

# ---------------------------------------------------------------------------
# Common static library — utilities shared by every lesson
# ---------------------------------------------------------------------------
add_library(opengl_common STATIC
    common/Shader.cpp
    common/Camera.cpp
    common/Texture.cpp
    common/Mesh.cpp
    common/Model.cpp
    common/Debug.cpp
    common/Window.cpp
    common/Geometry.cpp
    common/Framebuffer.cpp
)
target_include_directories(opengl_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${STB_INCLUDE_DIR}
)
target_link_libraries(opengl_common PUBLIC
    glfw
    glm::glm
    glad
    assimp::assimp
)

# --- MinGW GCC 13 + C++23 链接问题规避 ------------------------------------
# C++23 下 <typeinfo> 把 std::type_info::operator== 改成了 inline 定义
# （头文件中的条件是 __GXX_TYPEINFO_EQUALITY_INLINE || __cplusplus > 202002L）。
# 于是任何用到 std::make_shared 的翻译单元（例如 common/Model.cpp 中
# make_shared<Mesh> 实例化的 _M_get_deleter 会做 typeid 比较）都会生成一份
# 该符号的弱副本；而 Assimp 要求 MinGW 下静态链接 libstdc++，
# libstdc++.a(tinfo.o) 里又有一份强定义，MinGW 的 PE 链接器会报
# multiple definition 错误（该工具链组合的已知问题，前 12 课不引用
# Model.cpp 所以从未触发）。两个定义的行为完全等价，允许链接器取第一份即可。
# 该选项加在 opengl_common 的 INTERFACE 上，所有课程目标（包括以后新增的）
# 都会自动继承，避免学习者日后自己写 make_shared 时再次踩坑。
if(MINGW)
    target_link_options(opengl_common INTERFACE -Wl,--allow-multiple-definition)
endif()

# ---------------------------------------------------------------------------
# Per-lesson targets
# ---------------------------------------------------------------------------
set(OPENGL_LESSONS
    stage1_fundamentals/01_hello_window
    stage1_fundamentals/02_hello_triangle
    stage1_fundamentals/03_shaders_textures
    stage1_fundamentals/04_transformations
    stage1_fundamentals/05_coordinate_systems
    stage1_fundamentals/06_camera
    stage2_lighting/07_colors
    stage2_lighting/08_basic_lighting
    stage2_lighting/09_materials
    stage2_lighting/10_lighting_maps
    stage2_lighting/11_light_casters
    stage2_lighting/12_multiple_lights
    stage3_model_loading/13_assimp
    stage3_model_loading/14_mesh
    stage3_model_loading/15_model
    stage4_advanced_opengl/16_depth_testing
    stage4_advanced_opengl/17_stencil_testing
    stage4_advanced_opengl/18_blending
    stage4_advanced_opengl/19_face_culling
    stage4_advanced_opengl/20_framebuffers
    stage4_advanced_opengl/21_cubemaps
    stage4_advanced_opengl/22_geometry_shader
    stage4_advanced_opengl/23_instancing

    # --- Stage 5：高级光照 -------------------------------------------------
    stage5_advanced_lighting/24_normal_mapping
    stage5_advanced_lighting/25_parallax_mapping
    stage5_advanced_lighting/26_shadow_mapping
    stage5_advanced_lighting/27_point_shadows
    stage5_advanced_lighting/28_normal_mapping_shadows

    # --- Stage 6：PBR（基于物理的渲染）----------------------------------
    stage6_pbr/29_pbr_theory
    stage6_pbr/30_pbr_lighting
    stage6_pbr/31_pbr_ibl
    stage6_pbr/32_pbr_textured

    # --- Stage 7：计算与高级特性 ------------------------------------------
    stage7_compute/33_compute_shaders
    stage7_compute/34_ssbo
    stage7_compute/35_atomic_counters
    stage7_compute/36_indirect_drawing
    stage7_compute/37_bindless_textures
    stage7_compute/38_gpu_driven_culling

    # --- Stage 8：综合与优化 --------------------------------------------
    stage8_advanced_pipeline/39_deferred_rendering
    stage8_advanced_pipeline/40_forward_plus
    stage8_advanced_pipeline/41_screen_space_effects
    stage8_advanced_pipeline/42_multipass_pipeline
    stage8_advanced_pipeline/43_performance_profiling
)

set(LESSON_COUNTER 0)
foreach(lesson ${OPENGL_LESSONS})
    math(EXPR LESSON_COUNTER "${LESSON_COUNTER} + 1")
    get_filename_component(lesson_dir ${lesson} DIRECTORY)
    get_filename_component(lesson_name ${lesson} NAME)
    set(target_name "lesson_${LESSON_COUNTER}_${lesson_name}")

    add_executable(${target_name} ${lesson}/main.cpp)
    target_link_libraries(${target_name} PRIVATE opengl_common)
    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lessons
        OUTPUT_NAME ${lesson_name}
    )
endforeach()

message(STATUS "opengl_learn: configured ${LESSON_COUNTER} lesson targets")
