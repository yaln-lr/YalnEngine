cmake_minimum_required(VERSION 3.10)
#ind_package(Vulkan REQUIRED)
# 共享着色器目

set(SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders)

set(STAGE_VERT "-fshader-stage=vert")
set(STAGE_FRAG "-fshader-stage=frag")

set(SPV_DIR ${CMAKE_BINARY_DIR}/shaders)

file(MAKE_DIRECTORY ${SPV_DIR})

set(GRAPHICS_VERT_SHADER ${SHADER_DIR}/graphics.vert.glsl)
set(GRAPHICS_FRAG_SHADER ${SHADER_DIR}/graphics.frag.glsl)
set(GRAPHICS_SPIRV_VERT ${SPV_DIR}/graphics.vert.spv)
set(GRAPHICS_SPIRV_FRAG ${SPV_DIR}/graphics.frag.spv)



find_program(GLSLC_EXECUTABLE glslc)

# 编译共享着色器（输出到 build/shaders）
if(GLSLC_EXECUTABLE)
    add_custom_command(
            OUTPUT ${GRAPHICS_SPIRV_VERT}
            COMMAND ${Vulkan_GLSLC_EXECUTABLE} ${STAGE_VERT} ${GRAPHICS_VERT_SHADER} -o ${GRAPHICS_SPIRV_VERT}
            COMMENT "Compiling graphics.vert.glsl to graphics.vert.spv"
            DEPENDS ${GRAPHICS_VERT_SHADER}
    )

    add_custom_command(
            OUTPUT ${GRAPHICS_SPIRV_FRAG}
            COMMAND ${Vulkan_GLSLC_EXECUTABLE} ${STAGE_FRAG} ${GRAPHICS_FRAG_SHADER} -o ${GRAPHICS_SPIRV_FRAG}
            COMMENT "Compiling graphics.frag.glsl to graphics.frag.spv"
            DEPENDS ${GRAPHICS_FRAG_SHADER}
    )

    add_custom_target(CompileShaders ALL
            DEPENDS ${GRAPHICS_SPIRV_VERT} ${GRAPHICS_SPIRV_FRAG}
    )

    add_custom_command(OUTPUT ${SPV_DIR}/shader.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER_DIR}/shader.vert -o ${SPV_DIR}/shader.vert.spv
        DEPENDS ${SHADER_DIR}/shader.vert COMMENT "Compiling vertex shader")

    add_custom_command(OUTPUT ${SPV_DIR}/shader.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER_DIR}/shader.frag -o ${SPV_DIR}/shader.frag.spv
        DEPENDS ${SHADER_DIR}/shader.frag COMMENT "Compiling fragment shader")

    # 白膜专用片元着色器（忽略顶点色，输出中性白 + 光照）
    add_custom_command(OUTPUT ${SPV_DIR}/white.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER_DIR}/white.frag -o ${SPV_DIR}/white.frag.spv
        DEPENDS ${SHADER_DIR}/white.frag COMMENT "Compiling white-model fragment shader")

    # PCN 顶点格式演示（位置 + 颜色 + 法线）
    add_custom_command(OUTPUT ${SPV_DIR}/vertex_pcn.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER_DIR}/vertex_pcn.vert -o ${SPV_DIR}/vertex_pcn.vert.spv
        DEPENDS ${SHADER_DIR}/vertex_pcn.vert COMMENT "Compiling PCN vertex shader")
    add_custom_command(OUTPUT ${SPV_DIR}/vertex_pcn.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${SHADER_DIR}/vertex_pcn.frag -o ${SPV_DIR}/vertex_pcn.frag.spv
        DEPENDS ${SHADER_DIR}/vertex_pcn.frag COMMENT "Compiling PCN fragment shader")

    # 视角角落坐标轴指示器（gizmo，YalnForwardFramePipeline 懒初始化加载）
    add_custom_command(OUTPUT ${SPV_DIR}/gizmo.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${STAGE_VERT} ${SHADER_DIR}/gizmo.vert -o ${SPV_DIR}/gizmo.vert.spv
        DEPENDS ${SHADER_DIR}/gizmo.vert COMMENT "Compiling gizmo vertex shader")

    add_custom_command(OUTPUT ${SPV_DIR}/gizmo.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${STAGE_FRAG} ${SHADER_DIR}/gizmo.frag -o ${SPV_DIR}/gizmo.frag.spv
        DEPENDS ${SHADER_DIR}/gizmo.frag COMMENT "Compiling gizmo fragment shader")

    # 方向光阴影贴图（纯深度 Pass）
    add_custom_command(OUTPUT ${SPV_DIR}/shadow.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${STAGE_VERT} ${SHADER_DIR}/shadow.vert -o ${SPV_DIR}/shadow.vert.spv
        DEPENDS ${SHADER_DIR}/shadow.vert COMMENT "Compiling shadow vertex shader")

    add_custom_command(OUTPUT ${SPV_DIR}/shadow.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${STAGE_FRAG} ${SHADER_DIR}/shadow.frag -o ${SPV_DIR}/shadow.frag.spv
        DEPENDS ${SHADER_DIR}/shadow.frag COMMENT "Compiling shadow fragment shader")

    add_custom_target(compile_shaders ALL
        DEPENDS ${SPV_DIR}/shader.vert.spv ${SPV_DIR}/shader.frag.spv ${SPV_DIR}/white.frag.spv
                ${SPV_DIR}/vertex_pcn.vert.spv ${SPV_DIR}/vertex_pcn.frag.spv
                ${SPV_DIR}/gizmo.vert.spv ${SPV_DIR}/gizmo.frag.spv
                ${SPV_DIR}/shadow.vert.spv ${SPV_DIR}/shadow.frag.spv)
        
else()
    message(WARNING "glslc not found, shader compilation skipped")
endif()

# 安装着色器
install(DIRECTORY ${SPV_DIR}/ DESTINATION shaders/)

