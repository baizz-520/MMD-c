# MMD-c（MMDC-c）· 纯 C11 MMD 模型查看器

> 不依赖游戏引擎、Python 或额外运行库——只用 C11 从零实现的 Win32 + OpenGL 3.3 MMD（PMX / VMD）实时查看器。  
> 支持竖屏 9:16 / 横屏 16:9、四档画质，内置 **Robin in C 式弹簧粒子二次物理**、后发与衣料净空、以及动漫风 NPR 渲染。

<p>
  <code>C11</code> · <code>Win32</code> · <code>OpenGL 3.3</code> · <code>Apache-2.0</code> · <code>CPU Skinning</code> · <code>MMD Physics</code>
</p>

---

## 目录

- [项目简介](#项目简介)
- [画面与功能](#画面与功能)
- [快速开始](#快速开始)
- [操作方式](#操作方式)
- [命令行选项](#命令行选项)
- [物理实现与调参](#物理实现与调参)
- [仓库内容与目录结构](#仓库内容与目录结构)
- [特别感谢与开源致谢](#特别感谢与开源致谢)
- [版权、素材授权与使用边界](#版权素材授权与使用边界)

---

## 项目简介

**MMD-c（程序名 `mmdc-c`）** 是一个用纯 C11 写成的 MMD 模型实时查看器，目标是在 Windows 上轻量地查看 `.pmx` 2.0/2.1 模型，并播放 `.vmd` 动作与表情。

- **纯 C11**：源码不依赖 C++、游戏引擎或脚本运行时；第三方只有单头文件的 `stb_image.h` / `stb_image_write.h`（用于读贴图、写截图）以及 Windows 自带的 OpenGL / GDI。
- **完整链路**：PMX 解析 → 贴图加载 → VMD 轨道与表情采样 → FK / 付与继承 / CCD IK → 二次物理 → CPU 线性蒙皮与 Morph → 动漫风 NPR 渲染。
- **面向角色展示**：白底透明 G-buffer 合成、Cel 分层、暖主光 + 冷补光、发丝光带、金属 / 皮肤柔光、彩色墨线描边、柔和阴影、Bloom、MSAA。支持横屏 16:9 与竖屏 9:16 一键切换。
- **对动态与静态都友好**：默认启动是静态模型预览（白底、不自动加载动作），也可以加载 VMD 播放舞蹈；静态预览同样会做物理松弛与后发净空。

> 本项目是一个独立、非官方的技术学习项目。仓库只包含原创 C11 源码与文档，**不包含**任何第三方模型、贴图、VMD 动作或渲染截图。

---

## 画面与功能

- **剪影与模型**：加载 PMX 2.0 / 2.1 模型，支持顶点、法线、UV、BDEF1 / 2 / 4 权重、材质、顶点 / 材质表情、刚体与关节。
- **动作与表情**：读取 VMD 动作与表情关键帧，支持多个 VMD 叠加（例如舞蹈 + 面部动作）；支持 Bezier 插值、IK 开关帧、表情手动叠加与轮播。
- **骨骼与蒙皮**：FK、付与继承、CCD IK、CPU 线性混合蒙皮；SDEF / QDEF 按其存储权重近似处理。
- **二次物理（重点）**：头发、披肩、长袖、裙摆、飘带、头饰羽翼采用 Robin in C 式弹簧粒子链求解；详见下文。
- **动漫风 NPR 渲染**：白底透明 G-buffer 合成、Cel 分层、暖主光与冷补光、发丝光带、金属与皮肤柔光、彩色墨线描边、柔和阴影贴图、克制的高光与 Bloom、抗锯齿与 HDR 输出。
- **竖屏 / 横屏**：启动时按显示器方向自动构图，也可按 `P` 一键切换并重新适配窗口与相机。
- **四档画质**：`F5` Ultra / `F6` High / `F7` Medium / `F8` Low；默认 Auto 按显卡能力自动选择，可运行时切换。
- **截图**：按 `S` 或 `F12` 把 PNG 保存到本地 `screenshots/`；命令行支持 `--screenshot` 指定尺寸、角度、表情、时间点批量输出。
- **单文件模型包**：`mmdc-pack.exe` 可把本地合法模型与其引用贴图封成带 SHA-256 校验的 `.mdcpack` 文件（仅用于本地整理，不改变原素材版权）。

---

## 快速开始

### 环境要求

- Windows 10 / 11 x64，支持 OpenGL 3.3 的显卡与驱动。
- 从源码构建需要 **Zig 0.13 或更高版本**（使用它的 `cc -std=c11`）；直接运行已构建的 `bin/mmdc-c.exe` 不需要 Zig。

> 本仓库只发布源码，不附带编译产物 `bin/`、模型、贴图、动作或截图。首次运行 `run.bat` 若发现 `bin/mmdc-c.exe` 不存在会自动调用 `build.bat`。

### 构建

在仓库根目录执行：

```bat
build.bat
:: 或指定 Zig 路径
build.bat "C:\path\to\zig.exe"
```

成功后会生成 `bin\mmdc-c.exe`（查看器）与 `bin\mmdc-pack.exe`（单文件模型包工具）。  
若 Zig 不在 `PATH`，脚本也会尝试环境变量 `MMDC_ZIG` 与 `%LOCALAPPDATA%\Tools\zig-windows-x86_64-0.13.0\zig.exe`。

### 放模型、运行

1. 将你自己合法获取的 PMX 模型文件夹放到 `models\` 下，保留相对贴图目录，例如：

   ```text
   models\MyModel\model.pmx
   models\MyModel\tex\...
   models\MyModel\spa\...
   ```

2. 双击 `run.bat`（自动横竖屏）；或双击 `run-portrait.bat`（9:16 竖屏）/ `run-landscape.bat`（16:9 横屏）。
3. 模型查找顺序：`--model` 指定路径 → `models\` / `bin\models\` 下递归寻找 `.mdcpack`（优先）或 `.pmx`（文件名带 `TOON` 优先）→ 仍找不到则弹出文件选择框。
4. 播放动作（可叠加多个）：

   ```bat
   run.bat --vmd "路径\dance.vmd" --vmd "路径\face.vmd"
   ```

   也可启动后按 `V` 选择 `.vmd`，或把 `.vmd` 拖进窗口。按 `U` 卸载全部动作回到静态预览。

> 不附带任何 VMD 动作文件；动作作者通常禁止二次分发，请从原作者处获取。

---

## 操作方式

| 操作 | 功能 |
|---|---|
| 鼠标左键拖动 | 旋转视角 |
| 鼠标右键拖动 | 平移视角 |
| 滚轮 | 缩放（手动缩放后保持） |
| `P` | 切换竖屏 9:16 / 横屏 16:9 并重新构图 |
| `R` | 复位相机与自动构图 |
| `Space` | 播放 / 暂停 VMD |
| `,` / `.` | 后退 / 前进 1 帧（暂停并重演物理） |
| `V` | 打开文件对话框叠加 `.vmd` |
| 拖入 `.vmd` | 加载并叠加动作 |
| `U` | 卸载全部 VMD，回到静态预览 |
| `L` | 循环播放开关 |
| `B` | 二次物理开关 |
| `T` | 自动旋转开关 |
| `F5`–`F8` | 切换 Ultra / High / Medium / Low 渲染档位 |
| `F` | 线框显示开关 |
| `O` | 墨线描边开关 |
| `1`–`9`、`0` | 手动叠加表情（笑い / まばたき / ウィンク / びっくり / 悲しむ / 怒り目 / 真面目 / 困る / にこり / てへぺろ） |
| `[` / `]` | 切换顶点表情 |
| `G` | 表情轮播开关 |
| `X` | 清除手动表情 |
| `S` / `F12` | 保存截图到 `screenshots/` |
| `H` | 打印操作帮助 |
| `Esc` | 退出 |

---

## 命令行选项

| 参数 | 说明 |
|---|---|
| `--model <path>` | 指定 `.pmx` 或 `.mdcpack` 模型 |
| `--vmd <path>` | 加载动作文件，可重复指定（舞蹈 + 面部叠加） |
| `--time <秒>` | 定位到指定秒数（30fps 时间轴） |
| `--paused` | 启动后暂停在起始帧或 `--time` 指定位置 |
| `--portrait` / `--vertical` | 竖屏 9:16 |
| `--landscape` / `--horizontal` | 横屏 16:9 |
| `--orientation portrait\|landscape` | 指定屏幕方向 |
| `--size WxH` | 指定窗口或输出尺寸；竖长尺寸自动识别为竖屏 |
| `--quality auto\|ultra\|high\|medium\|low` | 渲染档位 |
| `--expr <名称或编号>` | 启动时叠加指定表情 |
| `--yaw / --pitch / --dist / --target-y / --fov` | 相机角度、距离、观察中心与视场角 |
| `--no-loop` / `--no-physics` | 关闭循环 / 关闭二次物理 |
| `--wireframe` / `--no-outline` / `--spin` | 线框启动 / 关闭描边 / 自动旋转 |
| `--screenshot <png>` | 渲染并保存截图后退出（竖屏默认 1080×1920，横屏默认 1920×1080） |
| `--tier-sweep` | 依次渲染 Auto / Ultra / High / Medium / Low 档位截图 |
| `--list-morphs` | 列出模型表情编号与名称 |
| `--selftest` | 运行内置自检：静态沉降、侧向冲量、整圈 VMD 回放、IK / 蒙皮 / 物理、`[DIAG]` 质量指标 |
| `--help` | 命令行帮助 |

示例：

```bat
run.bat --landscape --size 1920x1080 --quality medium --paused --screenshot "preview.png"
run.bat --vmd "D:\motions\dance.vmd" --vmd "D:\motions\face.vmd"
run.bat --model "models\MyModel\model.pmx" --selftest
```

---

## 物理实现与调参

本项目的 C11 求解器为独立实现，求解结构、阶段顺序与关键参数依据开源项目 **Robin in C**：

- **状态是粒子**：每个带骨骼的 Mode1/2 刚体对应一个骨骼头粒子；叶节再挂一个骨骼尾端粒子作为方向目标。每帧按骨骼顺序把「动画方向 → 粒子方向」的旋转差拟合回骨骼，不存在刚体角速度反馈回路。前侧短辫纯动画跟随，`錘` 配重焊接刚体随宿主刚性跟随。
- **每类粒子沿用上游实际参数**（从 `robin.pack` 的 `springs.PARAMS` 与 `particle_*` 数组读出）：
  - `hair`：pull 0.0305、bend 0.1633、重力倍率 1.0、锥 40°；用于长发与侧发的长链；
  - `skirt`：pull 0.0408、重力倍率 1.0、锥 100°；
  - `ribbon`（F_、F2_、pj、pf）：pull 0.0202、锥 60°；
  - `sleeve`：pull 0.1056、重力倍率 0.408、锥 **6°**（面向深层多节袖链的标定值）；
  - `wing`：pull 0.1056、重力倍率 0.306、锥 20°；`bowtie` / `earring` 等同理；
  - `maxlen = 2·rest·sin(cone/2)`，即相对动画静止方向的锥形最大偏移。
- **积分**：每帧 2 子步；先 `v = x - xp`，非根头发粒子做 bend damping（相对父粒子速度的差速衰减，`bendk = 1-bend`），再 `x += v·keep + g·h²`；`keep = pow(1-PMX线性阻尼, h) × 0.90`。去掉 0.90 地板容易陷入极限环；保留后数值稳定。
- **迭代顺序**：钉根 → pull / 锥限位 → 迭代 { 碰撞投影 → 后发净空 → 钉根 → 硬 rest-length }。迭代次数默认 12（上游为 3）。
- **接触**：细粒子球（hair 0.14、skirt 0.12、ribbon 0.11、sleeve/wing 0.09、bowtie 0.07、earring 0.05 PMX 单位）对 34 个运动学 Mode0 身体胶囊做线段最近点投影；上一位置在碰撞体另一侧时滑到表面；是否碰撞由 PMX 非碰撞组掩码决定。
- **后发—衣料净空**：`hair_cloth_clearance()` 以 `box_seg_contact_p` 计算发胶囊轴到衣料 OBB 表面距离，要求 `dist ≥ 发胶囊半径 + 盒代理半径 + hairClothGap`；默认 `hairClothGap = 0.36`（≈3cm），每盒每迭代推出上限 0.12。
- **可见外移**：`apply_physics_to_bones()` 沿根骨骼「全ての親」局部 -Z（背后方向）对 Hair12 偏移 `0.65×bias`、Hair13 偏移 `1.0×bias`；默认 `hairVisualClearance = 0.36`（≈3cm）。Hair11 发根固定，静态与动态均生效。

### 可调环境变量（内部调试接口，可选）

| 变量 | 作用 |
|---|---|
| `MMDCPP_HAIRGAP` | 后发—衣料代理净空（PMX 单位；0.12≈1cm、0.24≈2cm、0.36≈3cm；负值关闭） |
| `MMDCPP_HAIRBIAS` | 显示层后发外移（0–1.5；0 关闭；0.36≈3cm、0.48≈4cm、0.60≈5cm） |
| `MMDCPP_GAPCAP` | 后发净空每盒每次迭代推出上限（默认 0.12） |
| `MMDCPP_GAPN` | 每次迭代的净空迭代次数（默认 1） |
| `MMDCPP_HAIRPAD` | 头发—身体粒子碰撞半径倍率（默认 1.0） |
| `MMDCPP_CLOTHRAD` | 布料粒子碰撞半径倍率（默认 1.0） |
| `MMDCPP_KEEPX` | 每子步数值阻尼地板（默认 0.90） |
| `MMDCPP_PHY_ITER` | 每子步约束迭代次数（默认 12） |
| `MMDCPP_SLEEVECONE` / `MMDCPP_SKIRTCONE` / `MMDCPP_RIBBONCONE` / `MMDCPP_HAIRCONE` | 按类覆盖锥角（度） |
| `MMDCPP_NOCOL` / `MMDCPP_NOCONE` / `MMDCPP_NOBEND` / `MMDCPP_TAILPULL` / `MMDCPP_SUB` 等 | 调试开关，一般无需设置 |

---

## 仓库内容与目录结构

本仓库只保留**能从零构建查看器所必需的文件**，并在 `.gitignore` 中排除运行产物与私有素材：

```text
mmdc-c/
├── src/                       纯 C11 源码
│   ├── mmdc_common.c/.h       内存、UTF-8/UTF-16 转换
│   ├── mmdc_pmx.c/.h          PMX 2.0/2.1 解析（文件 / 内存）
│   ├── mmdc_vmd.c/.h          VMD 动作、表情、IK 开关读取与 Bezier
│   ├── mmdc_motion.c/.h       VMD 轨道匹配、叠加与采样
│   ├── mmdc_rig.c/.h          FK、付与继承、CCD IK、姿态回写
│   ├── mmdc_skin.c/.h         CPU 蒙皮、顶点 / 材质 Morph
│   ├── mmdc_physics.c/.h      刚体 / 关节、配重焊接、弹簧粒子二次物理、接触与后发净空
│   ├── mmdc_animator.c/.h     动作 → FK/IK → 物理 → 静态松弛 → 蒙皮管线
│   ├── mmdc_gl.c/.h           WGL OpenGL 3.3 加载
│   ├── mmdc_gpu.h             显卡能力探测与画质档位
│   ├── mmdc_renderer.c/.h     渲染器、阴影、后处理、截图
│   ├── mmdc_shaders.h         GLSL 着色器源码
│   ├── mmdc_pack.c/.h + mmdc_pack_tool.c  MMDCPACK v1 打包、校验工具
│   ├── mmdc_selftest.c        内置自检与 [DIAG] 质量指标
│   └── mmdc_main.c            Win32 窗口、输入、命令行、运行循环
├── third_party/
│   ├── stb_image.h            贴图解码（public domain / MIT，见文件头）
│   └── stb_image_write.h      PNG 写入（public domain / MIT，见文件头）
├── models/
│   └── 放模型到这里.txt       本地模型放置说明（模型文件本身不入库）
├── build.bat                  Zig cc 构建脚本（C11）
├── run.bat / run-portrait.bat / run-landscape.bat
├── 启动说明.txt
├── README.md
├── NOTICE                     第三方致谢与版权归属
├── LICENSE                    Apache License 2.0
└── .gitignore                 忽略 bin/、models/ 素材、screenshots 输出、编译产物等
```

**有意不上传的文件**：

- `bin/` 下的 `.exe`、`.pdb` 编译产物与调试符号（运行 `build.bat` 可复现；保持源码仓库干净）；
- 任何 `*.pmx`、`*.pmd`、`*.vmd`、贴图（`tex/`、`spa/`、`*.png`、`*.bmp`）、`.mdcpack` 模型包；
- 带角色形象的渲染截图 / 预览图（版权归原权利人，且体积较大）；`screenshots/` 由程序运行时本地生成；
- 旧调试记录、临时备份与测试日志。

---

## 特别感谢与开源致谢

这个项目能修好头发与衣料的问题，最要感谢的是下面这位开源作者的无私分享——

### ⭐ 特别感谢：[maracchi-konoenmuda / 12-11-2026-Robin-in-C](https://github.com/maracchi-konoenmuda/12-11-2026-Robin-in-C)

- 项目：**Robin in C (Universal)** —— 纯 C11、零引擎的跨平台实时 3D 角色驱动与渲染器（WebGL2/WASM & OpenGL 3.3/GLES 3.0，自适应 GPU 分档）。
- 作者：**maracchi-konoenmuda** 与贡献者，源码以 **Apache License 2.0** 开源。
- 本项目的直接受益之处：
  1. `core/motion_spring.c` 的 `motion_spring` 弹簧粒子求解器架构——Verlet 粒子、bend damping、动画跟随 pull、锥形 `maxlen` 限位、硬 rest-length、上一帧感知接触、由粒子方向拟合骨骼旋转（`msp_bake`）——本项目的二次物理按其阶段顺序与数值思路独立重写为纯 C11；
  2. `web/assets/robin.pack` 中公开的 `springs.PARAMS` 与 `particle_*` 数组——给出了逐组实际烘焙的 pull / damping / bend / gravity / maxlen 与粒子半径，我们据此为 hair / skirt / ribbon / sleeve / wing / bowtie / earring 分组标定并做了必要修正；
  3. 社区对 MMD 弹簧骨、接触推挤与稳定性的公开讨论，为本项目的稳定性调试提供了方向。
- **边界说明**：我们只借鉴了其开源代码的求解结构与公开参数，**没有复制其 `web/assets/` 下的任何美术资源**（Robin / Zenless Zone Zero 等游戏角色模型、贴图不在 Apache-2.0 覆盖范围，也不在本仓库中）。上游 NOTICE 的版权归属已保留在 [`LICENSE`](LICENSE) 与 [`NOTICE`](NOTICE) 中。

### 其他开源参考与致谢

- **[three.js / three-stdlib 的 MMDPhysics](https://github.com/pmndrs/three-stdlib)**（MIT）：MMD 刚体 Mode 0/1/2、碰撞组掩码、动态与运动学刚体更新顺序的参考。
- **[Jan Bender 的 PositionBasedDynamics](https://github.com/InteractiveGraphicsLab/PositionBasedDynamics)**（MIT）：位置约束求解、广义逆质量接触投影与多轮迭代稳定化思路。
- **[babylon-mmd](https://github.com/noname0310/babylon-mmd)** 与 **[celesta](https://github.com/mika-f/celesta)**：MMD 兼容 Bullet 6DOF spring 关节、ERP 与附加阻尼的配置经验。
- **stb_image / stb_image_write**（[nothings/stb](https://github.com/nothings/stb)，public domain / MIT）：单头文件贴图解码与 PNG 写入。

---

## 版权、素材授权与使用边界

- **纯 C 源码**：本仓库原创源码以 **Apache License 2.0** 发布（见 [`LICENSE`](LICENSE)）；第三方部件遵循其各自许可证（详见 [`NOTICE`](NOTICE)）。
- **游戏与角色版权**：相关游戏及其角色、名称与美术版权归各自的版权权利人所有。本项目是独立、非官方的技术学习项目，与任何游戏公司或角色权利人无关联，也不代表其立场。
- **模型与动作**：本仓库**不包含**任何 PMX、贴图、VMD、`.mdcpack` 或渲染截图；用户自行准备的模型与动作须从原作者或合法渠道获取，并遵守原作者可能规定的禁止二次配布、禁止商用等条款。
- **参考仓库资源**：**Robin in C** 的美术资源同样不属于其 Apache-2.0 代码许可，本仓库未复制、未分发。
- **免责声明**：本项目按「现状」提供，不附带任何明示或暗示担保；因使用本软件或素材产生的版权 / 授权问题由使用者自行承担。

---

<p align="center"><em>MMD-c — 用纯 C11 认真打磨的 MMD 模型查看器。</em></p>
