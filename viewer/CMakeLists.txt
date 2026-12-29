cmake_minimum_required(VERSION 3.10)
project(yalnviewer VERSION 1.0.0 LANGUAGES CXX)

# 设置 C++ 标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 启用 Qt 自动元对象编译
set(CMAKE_AUTOMOC ON)

# 查找 Qt6
set(Qt6_DIR "D:/QT6/6.11.0/mingw_64/lib/cmake/Qt6")
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

# 查找 Vulkan
find_package(Vulkan QUIET)
if(NOT Vulkan_FOUND)
    set(Vulkan_INCLUDE_DIRS "D:/VulkanSDK/1.4.341.1/Include")
endif()

# 查找 GLM
find_package(glm QUIET)
if(NOT glm_FOUND)
    set(GLM_INCLUDE_DIRS "E:/Vulkan/glm-master")
endif()

# core 模块已在父级 CMakeLists.txt 中添加

# 源文件列表
set(VIEWER_SOURCES
    src/main.cpp
    src/qtviewer.cpp
    src/yalsplithandle.cpp
    src/mainwin.cpp
    src/yalnmodelloader.cpp
    src/yalnobjloader.cpp
    src/yalnscenefactory.cpp
    src/yalnvillagetextures.cpp
    src/yalnmodematerial.cpp
    src/yalnrendermodecontroller.cpp
    src/yalnpcnmesh.cpp
    src/yalnpathio.cpp
)

set(VIEWER_HEADERS
    include/qtviewer.h
    include/yalsplithandle.h
    include/mainwin.h
    include/yalnmodelloader.h
    include/yalnobjloader.h
    include/yalnscenefactory.h
    include/yalnvillagetextures.h
    include/yalnmodematerial.h
    include/yalnrendermodecontroller.h
    include/yalnpcnmesh.h
    include/yalnpathio.h
)

# 创建可执行文件
add_executable(${PROJECT_NAME} 
    ${VIEWER_SOURCES}
    ${VIEWER_HEADERS}
)

# 头文件目录
target_include_directories(${PROJECT_NAME} PRIVATE 
    ${CMAKE_SOURCE_DIR}/core/include
    ${CMAKE_SOURCE_DIR}/viewer/include
    ${CMAKE_SOURCE_DIR}/thirdparty/rapidobj/include
    ${Vulkan_INCLUDE_DIRS}
    ${GLM_INCLUDE_DIRS}
    ${EIGEN_INCLUDE_DIRS}
)

# Vulkan 配置
configure_vulkan(${PROJECT_NAME})

# 链接库
target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    yaln_core
)

# 复制着色器到构建目录
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_SOURCE_DIR}/shader/shaders
    $<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders
)

# ---- 运行时 DLL 部署：保证 exe 目录自包含（终端 / 双击直接运行，无需配置 PATH）----
# 1) 引擎核心库（每次构建后同步最新版本）
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:yaln_core>
        $<TARGET_FILE_DIR:${PROJECT_NAME}>
)

# 2) MinGW 运行时（libgcc/libstdc++/libwinpthread），从编译器目录拷贝
get_filename_component(MINGW_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MINGW_BIN_DIR}/libgcc_s_seh-1.dll"
        "${MINGW_BIN_DIR}/libstdc++-6.dll"
        "${MINGW_BIN_DIR}/libwinpthread-1.dll"
        $<TARGET_FILE_DIR:${PROJECT_NAME}>
)

# 3) Qt 运行时：首次构建时用 windeployqt 部署（幂等，已有插件目录则跳过更新）
if(QT_DEPLOY_DONE)
    # 已部署过，跳过（避免每次构建重复跑 windeployqt）
elseif(WIN32 AND Qt6_DIR)
    find_program(WINDEPLOYQT_EXE windeployqt HINTS "${Qt6_DIR}/../../../bin")
    if(WINDEPLOYQT_EXE)
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND "${WINDEPLOYQT_EXE}" --no-compiler-runtime "$<TARGET_FILE:${PROJECT_NAME}>"
            COMMENT "Deploying Qt runtime (windeployqt)")
        set(QT_DEPLOY_DONE TRUE CACHE INTERNAL "windeployqt 已配置")
    endif()
endif()

install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
