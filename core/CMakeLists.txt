project(yaln_core VERSION 1.0.0 LANGUAGES CXX)

set(YALN_CORE_SRCS
    # ---- 门面 ----
    ./src/yalnview.cpp
    ./src/yalnconfigvalidator.cpp

    # ---- 基础设施 ----
    ./src/yalnvulkaninstance.cpp   # 实例 / 校验层 / 调试信使
    ./src/yalndevice.cpp           # 物理设备 / 逻辑设备 / 队列 / 显存类型

    # ---- 渲染资源 ----
    ./src/yalnswapchain.cpp        # 交换链 / 图像视图
    ./src/yalnrenderpass.cpp       # 渲染通道 / 帧缓冲
    ./src/yalngraphicspipeline.cpp # 着色器 / 描述符集布局 / 管线

    # ---- 数据与渲染循环 ----
    ./src/yalnbuffer.cpp           # 缓冲 + 显存
    ./src/yalndrawable.cpp         # 绘制项（库+句柄解析网格）
    ./src/yalnmeshlibrary.cpp      # 网格资源注册表
    ./src/yalnscene.cpp            # 场景图（纯 CPU：节点树 + 实例收集）
    ./src/yalnrenderworld.cpp      # 渲染世界（网格 GPU 驻留 + 绘制项生成 + 视锥剔除）
    ./src/yalnfrustum.cpp          # 视锥体（平面提取 + AABB 测试）
    ./src/yalnrenderer.cpp         # 命令缓冲 / 同步 / UBO / 描述符 / drawFrame
    ./src/yalnrenderresources.cpp  # 应用级资源聚合（PSO / 材质 / 纹理）
    ./src/yalnpipelinelibrary.cpp  # PSO 注册表
    ./src/yalnmateriallibrary.cpp  # 材质注册表
    ./src/yalntexture.cpp          # GPU 纹理资源 + 纹理注册表（槽位模型）
    ./src/yalnforwardpass.cpp      # 默认前向 Opaque / Overlay / Shadow Pass
    ./src/yalnforwardpipeline.cpp  # 默认 Forward 整帧策略
    ./src/yalnshadow.cpp           # 阴影贴图资源与光空间矩阵

    # ---- 其它 ----
    ./src/yalnvertex.cpp
    ./src/yalncamera.cpp
    ./src/yalnperspectivecamera.cpp
    ./src/yalnorthocamera.cpp        # 正交投影相机
    ./src/yalnorbitcamera.cpp        # 轨道环绕相机
    ./src/yalnfirstpersoncamera.cpp  # 第一人称飞行相机
    ./src/yalnpathcamera.cpp         # 路径点漫游相机（四元数姿态）
    ./src/yalnshader.cpp             # 单着色器（SPIR-V 加载）
    ./src/yalnshaderprogram.cpp      # 着色器程序（集合 + 组合规则）
    ./src/yalnnode.cpp               # 场景树节点（普通/组/叶子）
    ./src/yalnmesh.cpp
    ./src/yalnpick.cpp               # 核心拾取系统（点/矩形/多边形 × 点/线/面/体/节点）
    ./src/yalnedit.cpp               # 核心编辑系统（选择/命令/撤销/工具/门面）
)
set(YALN_CORE_HDRS
    ./include/yalnview.h
    ./include/yalnconfigvalidator.h

    ./include/yalnvulkaninstance.h
    ./include/yalnsurface.h
    ./include/yalndevice.h

    ./include/yalnswapchain.h
    ./include/yalnrenderpass.h
    ./include/yalngraphicspipeline.h

    ./include/yalnbuffer.h
    ./include/yalnscene.h
    ./include/yalnrenderworld.h
    ./include/yalnfrustum.h
    ./include/yalnrenderer.h
    ./include/yalnrenderresources.h
    ./include/yalnrendertypes.h
    ./include/yalnpipelinelibrary.h
    ./include/yalnmateriallibrary.h
    ./include/yalntexture.h          # GPU 纹理资源 + 纹理注册表（槽位模型）
    ./include/yalnframe.h
    ./include/yalnforwardpass.h
    ./include/yalnforwardpipeline.h
    ./include/yalnshadow.h

    ./include/yalnvertex.h
    ./include/yalnlog.h
    ./include/yalncamera.h
    ./include/yalnperspectivecamera.h
    ./include/yalnorthocamera.h
    ./include/yalnorbitcamera.h
    ./include/yalnfirstpersoncamera.h
    ./include/yalnpathcamera.h       # 路径点漫游相机
    ./include/yalnshader.h
    ./include/yalnshaderprogram.h
    ./include/yalninterfaces.h
    ./include/yalnmath.h             # Eigen 四元数 ↔ glm 桥接
    ./include/yalnlight.h            # 灯光系统（四类光源 + GPU 打包）
    ./include/yalndrawable.h
    ./include/yalnmeshlibrary.h
    ./include/yalnnode.h
    ./include/yalnmesh.h
    ./include/yalnpick.h             # 拾取系统接口/区域/命中/注册表
    ./include/yalnedit.h             # 编辑系统接口/选择/命令/工具/门面
)

add_library(${PROJECT_NAME} SHARED ${YALN_CORE_SRCS} ${YALN_CORE_HDRS})
configure_vulkan(${PROJECT_NAME})

# Windows: 定义 MYLIB_EXPORTS
# Linux/Mac: 定义 MYLIB_EXPORTS 并设置可见性
target_compile_definitions(${PROJECT_NAME} PRIVATE YALN_CORE_EXPORTS)

# 对于 Linux/Mac，设置默认隐藏可见性
if(UNIX)
    target_compile_options(${PROJECT_NAME} PRIVATE -fvisibility=hidden)
endif()

install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
#################################################################################