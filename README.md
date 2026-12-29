# YalnEngine

基于 Vulkan 的轻量级渲染引擎学习项目：核心渲染库（场景树/网格/灯光/渲染器）+ Qt 桌面查看器（村庄示例场景）。

## 项目结构

```
YalnEngine/
├── CMakeLists.txt              # 根 CMake（公共依赖、configure_vulkan 函数、着色器编译）
├── core/                       # 核心渲染库
│   ├── include/                # 头文件
│   │   ├── yalnview.h          # 视图门面（编排各子系统 + 帧循环）
│   │   ├── yalninterfaces.h    # 子系统接口（IYalnScene / YalnFrameInput 等）
│   │   ├── yalnscene.h         # 场景图（纯 CPU：节点树 + 实例收集 + 场景级灯光）
│   │   ├── yalnrenderworld.h   # 渲染世界（网格 GPU 驻留 + 每帧绘制项生成 + 视锥剔除）
│   │   ├── yalnfrustum.h       # 视锥体（viewProj 提取 6 平面 + AABB 相交测试）
│   │   ├── yalnrenderer.h      # 稳定帧驱动器（GPU 帧资源，消费 YalnFrameInput）
│   │   ├── yalnrenderresources.h # 应用级资源聚合（PSO/材质/纹理/网格注册表）
│   │   ├── yalnframe.h         # 帧策略接口（IYalnFramePipeline / IYalnFramePass）
│   │   ├── yalnforwardpipeline.h # 默认 Forward 整帧策略
│   │   ├── yalnforwardpass.h   # 默认前向 Pass（Opaque + 叠加材质 + 阴影）
│   │   ├── yalnshadow.h        # 方向光阴影贴图资源（深度图像/比较采样器/光空间矩阵）
│   │   ├── yalnpipelinelibrary.h # PSO 注册表（YalnPipelineHandle）
│   │   ├── yalnmateriallibrary.h # 材质注册表（YalnMaterialHandle）
│   │   ├── yalnmeshlibrary.h   # 网格注册表（YalnMeshHandle，网格所有权在库）
│   │   ├── yalntexture.h       # GPU 纹理 + 纹理注册表（60 槽位 + 白色兜底，余量留给阴影采样器）
│   │   ├── yalnconfigvalidator.h # 跨系统组合合理性校验（9 类问题一次性报告）
│   │   ├── yalnlog.h           # 统一日志出口（error/info，可重定向 sink）
│   │   ├── yalnrendertypes.h   # 句柄 / Pass 掩码 / 材质推常量
│   │   ├── yalnmesh.h          # 网格数据（YalnMesh/YalnCube/YalnSphere/YalnPyramid）
│   │   ├── yalnvertex.h        # 通用顶点体系（语义/布局 + P/PC/PCN 等预设）
│   │   ├── yalncamera.h        # 相机基类
│   │   ├── yalnperspectivecamera.h  # 透视相机
│   │   ├── yalnorthocamera.h   # 正交相机（Vulkan [0,1] 深度映射）
│   │   ├── yalnfirstpersoncamera.h # 第一人称四元数飞行相机
│   │   ├── yalnorbitcamera.h   # 轨道相机
│   │   ├── yalnpathcamera.h    # 路径漫游相机（路径点 + 四元数姿态/角速度）
│   │   ├── yalnnode.h          # 场景树节点（变换/开关/自旋/公告板）
│   │   ├── yalnlight.h         # 灯光系统（环境/平行/点/聚光 + GPU 打包）
│   │   ├── yalnpick.h          # 核心拾取系统（点/矩形/多边形 × 点/线/面/体/节点）
│   │   ├── yalnedit.h          # 模型编辑系统（选择集/工具/命令撤销栈）
│   │   └── yalnmath.h          # Eigen 四元数 ↔ glm 矩阵/向量桥接
│   └── src/                    # 实现文件
├── viewer/                     # Qt 桌面查看器（主应用，村庄示例场景）
│   ├── include/qtviewer.h      # QtViewer（QWidget + 渲染循环定时器）
│   ├── include/mainwin.h       # YalnMainWin（窗口/菜单/状态栏/初始化装配）
│   ├── include/yalnscenefactory.h    # YalnSceneFactory（村庄场景工厂，网格注册到库）
│   ├── include/yalnvillagetextures.h # 村庄程序化贴图（10 张 256×256 albedo）
│   ├── include/yalnmodematerial.h # 模式专用材质（白膜/线框 PSO + 材质包装）
│   ├── include/yalnrendermodecontroller.h # 渲染模式控制器（白膜/线框/叠加）
│   ├── include/yalsplithandle.h # 分屏比例拖动手柄（视觉提示，鼠标事件透传）
│   ├── include/yalnmodelloader.h # 模型加载子系统（IYalnModelLoader + YalnModelManager）
│   ├── include/yalnobjloader.h  # Wavefront OBJ 加载器（vendored rapidobj）
│   ├── include/yalnpcnmesh.h # YalnPcnMesh（PCN 自定义顶点格式验证网格）
│   ├── include/yalnpathio.h   # YalnPathIO（路径 JSON 读写 + YalnPathDocument）
│   └── src/main.cpp            # 入口：装配 QApplication + YalnMainWin
├── shader/shaders/             # 共享着色器源码（GLSL，构建时编译到 build/mingw/shaders）
│   ├── shader.vert             # 顶点着色器（GLSL）
│   ├── shader.frag             # 片段着色器（Blinn-Phong 光照，GLSL）
│   ├── white.frag              # 白膜片元着色器（忽略顶点色，GLSL）
│   ├── vertex_pcn.vert         # PCN 演示顶点着色器（位置+颜色+法线）
│   ├── vertex_pcn.frag         # PCN 演示片元着色器（法线 Blinn-Phong）
│   ├── gizmo.vert              # 视角角落坐标轴指示器顶点着色器（视图旋转投影 + push constant）
│   ├── gizmo.frag              # 角落坐标轴指示器片元着色器（纯色输出）
│   ├── shadow.vert             # 阴影贴图顶点着色器（光空间矩阵 × 模型矩阵）
│   └── shadow.frag             # 阴影贴图片元着色器（纯深度通道空入口）
├── docs/                       # 设计文档
│   ├── 渲染管线接口使用说明.md   # 帧策略/Pass/材质/管线扩展点
│   ├── 架构重构说明.md          # 场景/渲染世界/资源聚合分层与死代码清理
│   ├── 纹理材质系统设计说明.md   # albedo 贴图、60 槽位、程序化贴图方案
│   ├── Viewer渲染模式与MainWindow重构.md # 渲染模式/场景工厂/主窗口重构
│   ├── 灯光系统设计说明.md      # 灯光架构、法线方案、衰减模型、v2 方向
│   ├── 通用顶点体系设计与实现.md # 语义化顶点布局、预设、自定义格式四步走
│   ├── 模型加载系统架构设计.md   # 加载器抽象/OBJ 实现/场景接入与实测数据
│   ├── 模型加载后期扩展开发指南.md # 新增格式四步走、大文件加载优化
│   ├── 分屏对比渲染实现方案.md   # 分屏拖拽、双视图渲染模式对比设计
│   ├── 灯光使用说明.md          # 四类光源 API、调参指南、FAQ
│   └── village_tour_path.json  # 路径漫游示例路径（--load-path 可直接导入）
├── thirdparty/                 # 第三方依赖（DLL、Eigen 头文件）
├── build/                      # 构建输出目录（已由 .gitignore 忽略）
│   └── mingw/viewer/           # yalnviewer.exe 及运行时资源
├── KEYBOARD_CONTROLS.md        # 键盘控制说明
└── README.md
```

## 环境依赖

| 依赖 | 版本 | 用途 |
|------|------|------|
| CMake | >= 3.10 | 构建系统 |
| C++ | C++17 | 语言标准 |
| Qt6 | 6.11.0 (mingw_64) | 窗口管理（YalnViewer） |
| Vulkan SDK | 1.4.341.1 | 图形 API |
| GLM | latest | 数学库（矩阵/向量运算） |
| Eigen | 5.0.1 | 四元数旋转（`thirdparty/eigen-5.0.1`，头文件库） |
| MinGW-w64 (UCRT64) | GCC 15+ | 编译器 |
| glslc | - | 着色器编译器 |

## 构建与运行

### 配置与编译

```powershell
cd f:/YalnEngine
$env:VULKAN_SDK = 'D:/VulkanSDK/1.4.341.1'
cmake -S . -B build/mingw -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=d:/QT6/6.11.0/mingw_64
cmake --build build/mingw
```

（构建时 glslc 自动把 `shader/shaders/*.vert|frag` 编译为 `build/mingw/shaders/*.spv`。）

### 运行

可执行文件：`build/mingw/viewer/yalnviewer.exe`（工作目录须为其所在目录，着色器按相对路径 `../shaders/` 加载）。构建后 exe 目录已自包含：post-build 会拷入引擎核心 DLL 与 MinGW 运行时，并在首次构建时用 `windeployqt` 部署 Qt 运行时，可直接双击运行、无需配置 PATH（已实测在仅含 System32 的 PATH 下正常渲染退出）。

校验层需 Vulkan SDK 可寻址；找不到时会打印提示并降级为无校验运行，不会让启动失败：

```powershell
$env:VK_LAYER_PATH = "D:/VulkanSDK/1.4.341.1/Bin"
```

常用命令行参数（自动化 / CI）：`--load-village`（启动即加载场景）、`--load-model=<path>`（启动即加载 OBJ 模型，配 `--no-fit-camera` 可关闭自动取景）、`--load-path=<file>`（启动即导入 JSON 路径，如 `--load-path=docs/village_tour_path.json`）、`--mode=0..4`（切换渲染模式）、`--debug-view=<0..6|名称>`（启动即进入指定渲染诊断视图）、`--quit-after=秒`（定时退出）、`--demo-vertex-pcn`（自定义 PCN 顶点格式演示）、`--demo-render-extension`（旧材质示例）。

### VS Code

- **编译**: `Ctrl+Shift+B`
- **调试**: `F5`（自动编译+安装后启动 GDB 调试）
- 工作目录需指向可执行文件所在目录，确保着色器相对路径正确

## 操作说明

### 场景菜单

| 操作 | 功能 |
|------|------|
| `场景(S)` → `加载村庄场景` | 构建并显示村庄示例场景（含局部灯光），快捷键 `Ctrl+L` |
| `场景(S)` → `加载模型文件...(&M)` | 打开对话框导入 OBJ 模型（只替换模型子根并重建，常驻太阳灯与环境光保留，按包围盒自动取景），快捷键 `Ctrl+M` |
| `场景(S)` → `应用材质/管线示例` | 需先加载场景：风车组换材质乘色（同管线、不同材质） |

程序启动时为空场景（场景主 root 上已常驻太阳平行光与环境光），需先从菜单加载；重复加载会先 `clearModelScene()`（等待设备空闲、只重置模型子根并释放模型 GPU 驻留缓冲，主 root 与常驻灯光保留）再清空 `YalnMeshLibrary`、由场景工厂/加载器重新注册网格，随后 `rebuildScene()` 一次性重建，并按场景世界包围盒自适应阴影正交范围（网格所有权在库，场景树只持句柄，无需「先清场景再销毁网格」的顺序约定）。

### 渲染模式菜单

| 操作 | 功能 |
|------|------|
| `View` → `渲染模式` → `正常渲染` | 原顶点色 + 原管线（默认） |
| `…` → `白膜渲染` | 白膜 shader 忽略顶点色，只按光照显示中性白 |
| `…` → `网格渲染` | 保留原颜色，全部物体改用线框 PSO |
| `…` → `白膜+网格` | 白膜之上叠加一层青绿线框 |
| `…` → `正常+网格` | 原色填充之上叠加一层线框 |
| `View` → `坐标轴指示器` → `左上角/右上角/左下角/右下角` | 视角角落 XYZ 坐标轴方向指示器的显示位置（互斥单选，默认右上角，下一帧生效）；外圈按当前太阳方向显示太阳图标（独立于阴影开关） |
| `…` → `隐藏` | 关闭坐标轴指示器 |
| `View` → `阴影`（H） | 方向光阴影贴图总开关（默认开启，下一帧生效） |
| `…` → `阴影分辨率` → `1024/2048/4096 x 1024/2048/4096` | 阴影贴图分辨率档位（互斥单选，默认 2048，切换即时重建贴图） |

切换只改 drawable 的主材质句柄与叠加材质列表，不重建 GPU 资源，任意时刻可切、下一帧生效；线框 PSO 带深度偏移并关闭深度写入，避免与实体共面 z-fighting（详见 `docs/Viewer渲染模式与MainWindow重构.md`）。

### 渲染诊断开关（阴影学习）

`View` → `渲染诊断(&D)` 菜单（Alt+1~7）与 `诊断按钮面板(&P)`（Alt+P 打开，右侧停靠）共用 `core/include/yalninterfaces.h` 的 `kYalnDebugViewInfos` 描述表，用于把实现阴影系统时的各项渲染测试变成常驻学习开关：

| 诊断视图 | 说明 |
|------|------|
| 正常渲染 (`Alt+1`) | Blinn-Phong + 3x3 PCF 阴影 |
| 阴影可见性灰度 (`Alt+2`) | 白=受光、黑=投影，显示 3x3 PCF 的最终阴影因子 |
| 光空间覆盖 (`Alt+3`) | 绿=落在阴影贴图范围内，红=越界不受阴影（检验 `orthoExtent` 是否覆盖模型） |
| 无偏置诊断 (`Alt+4`) | 关闭 `normalBias`、常量深度偏置与光栅化深度偏置，观察 shadow acne |
| 硬阴影对比 (`Alt+5`) | 单次采样代替 3x3 PCF，对比阴影边缘柔化 |
| 世界法线 (`Alt+6`) | `RGB = 世界空间面法线 * 0.5 + 0.5`，解释 `normalBias` 与 Vulkan Y 翻转 |
| 仅直射光 (`Alt+7`) | 去掉环境光底色，直射光与阴影对比更直观 |

按钮面板还包含三个对照开关：`阴影开关(H)`（与菜单同步）、`自适应阴影范围`（关闭后回退固定 `orthoExtent=30`，可在大模型上复现影子丢失）、`暂停太阳旋转`（冻结太阳角度便于同方向 A/B 对比）。诊断视图经 `YalnRendererConfig::debugView` → `YalnFrameUniform::debugParams.x` 传入 `shader.frag`，只改片段输出，不新增 Pass 或描述符；扩展新视图只需枚举、描述表与 `debugViewOutput()` 三处。

### 相机切换与路径漫游

`View` → `相机(&V)` 菜单由 `QtViewer::cameras()` 注册表自动生成，切换时无缝继承当前位置/观察点，播放中的路径相机会自动暂停：

| 相机 | 快捷键 | 说明 |
|------|--------|------|
| 透视相机 | `Ctrl+1` | 默认相机，视距等比缩放、近裁剪面随视距动态收缩，可无限放大贴近表面 |
| 轨道相机 | `Ctrl+2` | 绕目标点轨道旋转 |
| 第一人称相机 | `Ctrl+3` | 四元数姿态自由飞行，无万向死锁 |
| 正交相机 | `Ctrl+4` | 正交投影（Vulkan `[0,1]` 深度映射），适合等轴测/CAD 视角 |
| 路径漫游相机 | `Ctrl+5` | 沿路径点按线速度推进，姿态四元数最短弧 SLERP 插值 |

`相机(&V)` → `路径相机设置(&W)` 打开右侧「路径漫游相机 · 设置」停靠面板：

- **播放控制**：`播放/暂停`（自动切到路径相机）、`回到起点`、`循环`；状态行显示路径点数、当前段与进度。
- **速度与角速度**：全局线速度、姿态 SLERP 最大角速度（°/秒）、`角速度四元数 (w,x,y,z)`（每秒自旋增量，`Identity` 为无自旋，附「绕 Z 轴 90°/秒」预设）。
- **路径点 CRUD（捕获 + 点选）**：
  - 视角捕获：先摆好视角，按 `K` 或点 `+ 捕获当前视角 (K)`，把当前相机位置与四元数姿态追加为路径点。透视/正交/轨道相机由视线与上方向换算四元数，第一人称/路径相机直接读取自身四元数姿态。
  - 点选捕获：按 `P` 或点 `点选模型添加 (P)` 开启点选模式（十字光标），左键短按模型表面即在命中点生成路径点，姿态取「当前机位 → 命中点」的接近方向，到达后视线自然沿行进方向继续；拖拽仍照常旋转视角，再按 `P` 退出。
  - `插入`、`编辑...`、`删除`、`上移/下移`、`清空`；双击列表项直接编辑。编辑对话框可点「从当前视角捕获位置与姿态」回填，并单独设置段速度覆盖（`0` = 使用全局线速度）。
  - **导入/导出路径**：`导入路径...` / `导出路径...` 读写 JSON（`YalnPathIO`，基于 Qt `QJsonDocument`），包含全局线速度、姿态角速度、四元数角速度、循环开关与全部路径点；命令行 `--load-path=<file>` 使用同一入口。完整可用示例见 `docs/village_tour_path.json`。

路径相机与第一人称相机在**非播放状态**下同样支持完整手动漫游：旋转、缩放、平移与 WASD/QE 飞行的步长由场景包围盒初始化并随滚轮等比缩放，近裁剪面也按该有效交互距离自适应，与透视相机保持一致的屏幕手感和深度精度（播放期间由路径点接管，停止播放即可继续手动调整视角）。两者与路径点统一使用 `yalnmath.h` 的 `lookAtOrientation()` / `rotateViewOrientation()` 四元数约定（`+X=前、+Y=上、+Z=右`；yaw 绕世界 Z、pitch 绕本地右轴），`setTarget()` 始终以世界 Z 为上方向参考，避免累积 roll 导致俯仰污染方位角。轨道相机右键平移与相机切换统一按「先 `setTarget` 再 `setPosition`」顺序，避免球坐标重算造成平移翻倍或切换跳变；正交相机滚轮直接缩放正交视口范围、右键平移按视口世界高度换算步长。

辅助开关（`View` 菜单）：`远距跳过渲染` 在相机视距超过场景包围盒对角线约 10 倍时只清屏、跳过场景提交（状态栏显示「远距跳过渲染」）；`双击模型设视点` 通过屏幕射线 + AABB 粗筛 + 精确三角形求交定位命中表面，再按五次 smootherstep 缓入缓出**平滑运镜**到新视点（时长随移动距离自适应 0.65~2 秒，朝向驱动相机以四元数最短弧 SLERP 转向并轻微推进），期间任意按键/鼠标/滚轮操作会立即打断过渡。

### 模型编辑系统（拾取器 + 编辑工具）

按 `F2` 或 `编辑(&E)` → `启用模型编辑` 进入编辑模式，左侧「模型编辑 · 工具」停靠面板由 `YalnEditSystem` 的注册表自动生成（与相机/加载器一致的数据驱动 UI）：

- **拾取器（形状维度）**：`点拾取`（屏幕点 → 射线）、`矩形拾取`（按下拖拽框选）、`多边形拾取`（逐次左键落点，`Enter` 或双击闭合；`Esc` 取消）。三者共享 `IYalnPicker` / `YalnPickerRegistry`。
- **可拾取数据（元素维度，位掩码可任意组合）**：`点`（网格顶点）、`线`（唯一边）、`面`（三角面片，精确 Möller–Trumbore 求交，不剔背面）、`体`（绘制实例世界包围体）、`节点`（场景树节点子树包围体，含组节点，按体积优先取最内层）。点拾取优先级为 点 > 线 > 面 > 体 > 节点，顶点/线支持像素容差与深度遮挡测试；区域拾取使用 2D 多边形相交算法。命中 `YalnPickHit` 同时携带节点、绘制项、网格、世界矩阵、面/边/点下标与局部/世界坐标。
- **内置工具（10 个，切换即生效）**：选择、移动、旋转、缩放、顶点编辑、创建立方体/球体/四棱锥、删除、显隐。移动/顶点编辑拖拽时按住 `X`/`Y`/`Z` 约束轴向，工具栏可设吸附步长；编辑模式与路径点捕获 `P` 互斥。
- **事件仲裁（单一消费原则）**：`QtViewer::isToolConsumingInput()` 是相机输入的总闸门——编辑模式下的左键、工具拖拽期间的所有按键/滚轮/键盘漫游、以及多边形未闭合期间的落点输入均由工具独占，相机不会同时消费同一事件（例如移动模型时不会同时触发相机旋转/平移/缩放/WASD 漫游）；工具空闲时右键/中键/滚轮仍可自由操作相机。
- **撤销/重做**：`Ctrl+Z` / `Ctrl+Y`（或 `Ctrl+Shift+Z`），组合命令将一次拖拽的多个节点合并为单步；`Delete` / `Backspace` 删除所选；模型重新加载时自动清空历史与选择集。

| 编辑快捷键 | 功能 |
|-----------|------|
| `F2` | 开关模型编辑模式 |
| `1` ~ `9` | 切换 tools() 注册表中的第 N 个工具 |
| `Ctrl+Z` / `Ctrl+Y` | 撤销 / 重做 |
| `Delete` / `Backspace` | 删除当前选择集 |
| `X` / `Y` / `Z`（按住） | 移动/缩放/顶点编辑约束世界轴 |
| `Enter` / 双击 | 闭合多边形拾取 |
| `Esc` | 取消当前编辑拖拽/多边形（未编辑时退出程序） |

核心层（`core/include/yalnpick.h`、`core/include/yalnedit.h`）不依赖 Qt 与 Vulkan：扩展新拾取器只需派生 `IYalnPicker` 并 `pickers().registerPicker()`；扩展新工具只需派生 `IYalnTool`（可继承 `YalnToolBase` 只覆写所需阶段）并 `tools().registerTool()`；新增可撤销操作派生 `IYalnEditCommand` 并交 `commands().execute()`。场景/顶点变更通过 `YalnEditContext::requestSceneRebuild(bool)` 通知上层（仅变换与显隐每帧自动生效，无需重建 GPU 缓冲）。为支持拾取与顶点编辑，`YalnDrawableInstance` 增加了指向所属节点的弱回指，`YalnMesh` 增加了 `setVertexPosition()` 编辑扩展点。

### 村庄示例场景（viewer）

40×40 大地图上的低多边形村庄，约 307 节点 / 259 绘制项，同类物体共享网格、GPU 缓冲去重：

| 元素 | 说明 |
|------|------|
| 15 栋房子 | 多面墙 + 门 + 四扇窗 + 屋顶（陶土红尖顶，house2 可切换平顶），沿路网/山脚/湖畔疏散分布，均不压水面 |
| 水系 | 近似圆形的湖（湖心盘 + 6 条旋转弧段叠出弧形湖岸）+ 自西向东蜿蜒入湖的河流 + 过路木桥（含桥墩） |
| 道路 | 十字路（南北 32m / 东西 38m），木桥跨河南北连通 |
| 山脉 | 6 座灰岩山体 + 雪帽，沿地图北缘形成山脉带 |
| 电力 | 5 根电线杆 + 横担 + 电线（其中 2 杆挂路灯，对应两盏点光源） |
| 植被/散石 | 12 树、10 灌木、岩石群 |
| 风车 | 叶轮持续自旋，杆顶挂聚光探照灯；顶部有公告板薄片始终朝向相机 |
| 灯光 | 环境光 1 + 太阳平行光 1（主 root 常驻）+ 路灯点光 2 + 风车聚光 1（详见 `docs/灯光使用说明.md`） |

### 鼠标控制

| 操作 | 功能 |
|------|------|
| 左键拖动 | 旋转相机（绕目标点轨道旋转，Z 轴向上） |
| 右键拖动 | 平移相机（视平面内） |
| 中键拖动 | 缩放（沿 Z 轴） |
| 滚轮 | 沿视距等比缩放（可无限放大；缩小超过阈值时配合「远距跳过渲染」停止绘制） |
| 双击模型表面 | 平滑运镜把相机视点（旋转中心）移到命中点 |
| 编辑模式左键 | 执行当前拾取器与编辑工具（右键/中键/滚轮仍控制相机） |

### 键盘控制

| 按键 | 功能 |
|------|------|
| `←` / `→` | 左右旋转 |
| `↑` / `↓` | 上下旋转 |
| `W` / `S` | 沿 Y 轴水平前/后移动（-Y/+Y） |
| `A` / `D` | 沿 X 轴左/右移动 |
| `Q` / `E` | 沿 Z 轴下/上移动 |
| `+` / `=` | 放大 |
| `-` | 缩小 |
| `K` | 把当前视角（位置 + 四元数姿态）捕获为路径点 |
| `P` | 切换「点选模型表面捕获路径点」模式 |
| `R` | 重置所有变换 |
| `F2` | 开关模型编辑模式（详见「模型编辑系统」） |
| `ESC` | 退出程序（编辑中先取消当前操作） |

## 技术特性

- **模块化架构**: 核心库 (core) 与平台层 (viewer) 分离；子系统实现经接口持有，帧策略经 `IYalnFramePipeline` 注入（唯一的实现替换入口），组合前由 `YalnConfigValidator` 做跨系统合理性校验
- **分层职责**: `YalnScene`（纯 CPU 场景图，不依赖 Vulkan）→ `YalnRenderWorld`（网格 GPU 驻留 + 每帧生成绘制项）→ `YalnRenderer`（命令录制/同步/UBO，只消费 `YalnFrameInput`）；应用级资源（PSO/材质/纹理/网格）集中在 `YalnRenderResources`，与交换链重建无关
- **统一日志**: core 内不直接写 `std::cout/cerr`，统一走 `YalnLog::error()/info()`，应用可在初始化时重定向到 Qt 状态栏、文件或 UI 控件
- **可替换帧管线**: `IYalnFramePipeline` / `IYalnFramePass` 组织整帧与逻辑 Pass，默认 Forward；PSO 与材质分别经 `YalnPipelineLibrary` / `YalnMaterialLibrary` 注册，绘制项可按材质或按对象切换管线（详见 `docs/渲染管线接口使用说明.md`）
- **场景树渲染**: 组/叶/变换（位移、旋转、缩放、自旋）/开关/公告板节点，`update()` 每帧重算世界矩阵并收集绘制实例，`YalnRenderWorld::buildFrame()` 据此生成绘制项；场景为两级根，主 root 承载常驻节点，模型树挂在可整体替换的模型子根 `modelRoot()` 下（`setModelRoot()` / `clearModel()`）
- **网格所有权与去重**: 网格由 `YalnMeshLibrary` 持有，绘制项只保存「库引用 + `YalnMeshHandle`」，无悬空裸指针；同一网格被多处实例引用时只占一份显存（约 259 个绘制项仅 30 余份缓冲）
- **纹理系统**: 默认前向管线支持 albedo 贴图（60 槽位，槽 0 为白色兜底，为阴影采样器预留 4 槽余量），核心库 Qt-free、贴图为 RGBA8 内存描述，viewer 侧生成 10 张 256×256 程序化贴图（详见 `docs/纹理材质系统设计说明.md`）
- **Vulkan 渲染管线**: 完整的图形管线初始化（实例、设备、交换链、渲染通道、深度测试等）
- **GLM 矩阵运算**: 模型、视图、投影矩阵变换
- **四元数旋转**: 节点、绘制项与相机朝向统一使用 Eigen 四元数，增量旋转无万向死锁
- **场景灯光系统**: 环境光/平行光/点光/聚光四类光源，场景持有并逐帧打包 UBO（动态光源上限 8 盏），片段着色器做 Blinn-Phong 光照，用屏幕空间导数求面法线（平面着色，无需顶点法线属性；详见 `docs/灯光系统设计说明.md`）；Viewer 将环境光与太阳平行光常驻于主 root，切换模型只替换模型子根（`clearModelScene()`），灯光不随场景切换丢失
- **统一缓冲区 (UBO)**: 每帧动态更新变换矩阵、相机位置与灯光数据
- **索引缓冲区**: 高效渲染，重用顶点数据构建三角形面
- **网格系统**: 支持 YalnMesh 基类及 YalnCube（立方体）、YalnSphere（球体）、YalnPyramid（四棱锥），可选纯色填充
- **通用顶点体系**: 语义化 `YalnVertexLayout`（stream + element）描述顶点输入，内置 P / PC / PN / PCN / PNUv / PCNUv / PCNUvT 预设；管线按 `vertexLayout` > 兼容字段 > `defaultForwardVertexLayout()`（当前为 `YalnVertexPCUv`）回退，布局合法性由 `YalnConfigValidator` 先校验。自定义格式四步走：struct + layout + shader + PSO（详见 `docs/通用顶点体系设计与实现.md`）
- **场景延迟加载**: 程序启动为空场景仅清屏，菜单加载后才构建场景树与 GPU 缓冲；修改场景树后经 `rebuildScene()` 重建
- **验证层**: Debug 模式下启用 Vulkan 验证层；校验层不可寻址（部署机无 SDK）时打印提示并降级为无校验运行，不阻断启动
- **运行时自包含部署**: 构建后 exe 目录拷入核心 DLL、MinGW 运行时与 Qt 运行时（windeployqt），无需配置 PATH 即可运行
- **着色器自动编译**: 构建时使用 glslc 自动编译 GLSL 着色器
- **交互控制**: 键盘 + 鼠标实时控制相机，菜单控制场景与模型加载
- **相机系统**: 注册表驱动的多相机切换 + `YalnPathCamera` 路径漫游（位置线性推进、姿态四元数最短弧 SLERP、可叠加四元数角速度自旋）；动态近/远裁剪面支持无限放大，远距阈值可跳过场景渲染；双击三角形精确拾取设置旋转中心
- **模型编辑系统**: Qt-free 的拾取框架（`IYalnPicker` + 注册表，点/矩形/多边形 × 顶点/边/面/体/节点，含 2D 区域相交与深度遮挡测试）与工具框架（`IYalnTool` + `YalnToolManager` + 命令栈撤销/重做），内置 10 个编辑工具；选择集与命中结果统一携带场景图归属，GPU 缓冲按需重建，UI 菜单与停靠面板由注册表自动生成（详见 `core/include/yalnpick.h`、`core/include/yalnedit.h`）
- **渲染模式切换**: 正常 / 白膜 / 网格 / 白膜+网格 / 正常+网格 五种模式，切换只改 drawable 的主材质与叠加材质列表、不重建 GPU 资源；白膜走独立 shader，线框由常驻的叠加 Pass 绘制（详见 `docs/Viewer渲染模式与MainWindow重构.md`）
- **模型加载**: 可扩展加载器架构（`IYalnModelLoader` 抽象基类 + `YalnModelManager` 注册表，新增格式只需实现虚函数并注册一次），内置 Wavefront OBJ（vendored rapidobj）；多材质拆分子网格、同张贴图只上传一次、按包围盒自动取景并同步 near/far（详见 `docs/模型加载系统架构设计.md`）
- **视锥剔除**: `YalnRenderWorld::buildFrame()` 按相机视锥对实例包围盒做 AABB 测试并跳过不可见项（可运行时开关，`view.drawStats()` 输出可见/剔除/实例数，无包围盒的实例保守保留；详见 `core/include/yalnfrustum.h`）
- **分屏对比渲染**: 同一场景左右两半分别用不同渲染模式绘制，视口内竖线可拖动调比例，右侧属性面板设置每侧模式（详见 `docs/分屏对比渲染实现方案.md`）
- **角落坐标轴指示器**: 视图角落常驻 XYZ 方向指示器（X 红 / Y 绿 / Z 蓝，负半轴变暗），随相机视图矩阵实时旋转；独立管线在主渲染 Pass 末尾绘制、无深度测试不受场景遮挡、恢复全屏 scissor 不受分屏裁切，懒初始化且可热更新角落位置（`view.setAxisGizmo()`，`YalnRendererConfig::axisGizmo` 设 `None` 可关闭）；外圈按当前太阳（平行光）方向在屏幕平面的投影显示太阳图标（地平线以上暖黄、以下暗蓝，独立于阴影开关，`showSun` 可关）
- **方向光阴影贴图**: 第一盏平行光经正交光空间渲染独立纯深度 Pass（默认 2048²，`1024/2048/4096` 可热切换），主管线以 `sampler2DShadow` 硬件比较采样 + 3×3 PCF、法线偏移与光栅化深度偏移协同抗 acne；光空间矩阵由渲染器每帧统一计算并同时写入 UBO 与阴影 Pass，杜绝采样两侧不一致；投射者按 `YalnPassKind::Shadow` 位筛选（默认材质全位通过），视图菜单 `阴影(H)` 可开关，核心库默认关闭（`view.setShadowConfig()`，`YalnRendererConfig::shadow`）；正交范围由 `YalnShadowConfig::fitToBounds()` 按场景世界包围盒的包围球半径自适应（`focusCenter`/`orthoExtent` 与 `normalBias` 同步缩放），大尺度模型不丢影子
- **共享所有权场景图**: 节点 / 绘制项 / 光源由 `shared_ptr` 持有、父节点弱回指（`weak_ptr`）避免引用环，绘制实例与渲染模式控制器不再保存悬空裸指针；`view.scene()` 返回 `shared_ptr<IYalnScene>`

## 核心 API

### 构建场景（YalnView 门面）

```cpp
// 网格注册到应用级网格库（所有权归库，返回句柄；网格是纯 CPU 资源）
YalnMeshLibrary* meshes = view.meshLibrary();
const YalnMeshHandle cube   = view.createMesh(std::make_unique<YalnCube>(1.0f, 1.0f, 1.0f, glm::vec3(0.91f, 0.87f, 0.78f)));
const YalnMeshHandle sphere = view.createMesh(std::make_unique<YalnSphere>(0.5f, 32));

// 场景树：根节点下挂绘制项或变换子树（绘制项只保存「库引用 + 句柄」）
auto scene = view.scene();                 // std::shared_ptr<IYalnScene>
auto leaf = std::make_shared<YalnLeafNode>("cube");
auto drawable = std::make_shared<YalnMeshDrawable>(*meshes, cube);
drawable->setPosition(Eigen::Vector3f(0.0f, 0.0f, 0.5f));
leaf->attachDrawable(std::move(drawable));
scene->root()->addChild(std::move(leaf));

// 修改场景树后重建 GPU 驻留（内部先 waitIdle 并重算世界矩阵；
// 同一网格多处引用只建一份缓冲）；返回 true 表示已有可绘制内容
if (view.rebuildScene()) {
    // 绘制项已绑定 GPU 缓冲，下一帧生效
}

// 清空：先清场景（断开绘制项），再清网格库；顺序反了会使句柄失效
view.clearScene();
meshes->clear();
```

### 添加灯光（yalnlight.h）

```cpp
#include "yalnlight.h"

auto ambient = std::make_shared<YalnAmbientLight>();
ambient->setColor(glm::vec3(0.58f, 0.65f, 0.78f));   // 偏冷天光
ambient->setIntensity(0.55f);
scene->addLight(std::move(ambient));

auto lamp = std::make_shared<YalnPointLight>();
lamp->setPosition(glm::vec3(0.0f, 2.4f, 1.62f));
lamp->setRange(8.0f);
lamp->setIntensity(1.3f);
scene->addLight(std::move(lamp));   // 修改属性下一帧生效；动态光源上限 8 盏
```

更多用法见 `docs/灯光使用说明.md`。

### 材质与自定义管线

```cpp
// 初始化并加载场景后：派生一条线框 PSO，再创建材质挂到节点
YalnPipelineConfig config = view.pipeline().config();   // 复制默认配置再改状态，保证布局兼容
config.polygonMode = vk::PolygonMode::eLine;
config.cullMode    = vk::CullModeFlagBits::eNone;
YalnPipelineHandle wirePipeline = view.createPipeline(config, "Wireframe");

YalnMaterialDesc desc;
desc.defaultPipeline = wirePipeline;
desc.baseColor       = glm::vec4(0.40f, 1.0f, 0.70f, 1.0f);
YalnMaterialHandle wireMaterial = view.createMaterial(desc);

if (auto node = scene->root()->find("mountain1")) {
    node->setMaterialRecursive(wireMaterial);
}
```

viewer 的「场景 → 应用材质/管线示例」菜单演示了材质挂接；白膜与线框叠加效果改由 `View → 渲染模式` 提供。自定义配置需与当前渲染通道、描述符布局保持一致，更多扩展方式见 `docs/渲染管线接口使用说明.md`。

## License

MIT License
