# HomeCtl

家庭中控的 LVGL 框架。同一份 C 代码，显式构建 x86_64 / aarch64 / armv7l 三种 Linux 架构，
无图形界面（无 X11 / Wayland / SDL）。

```
   app/          主循环、参数、自检           ← 不认识“屏幕去哪儿了”
     │
   ui/           纯 lvgl：卡片堆叠、页面、面板  ← 不认识 json/socket/文件
     │
   hal/          screen(软件帧缓冲 / Mali GPU DRM+NanoVG) / input(触摸) / fs(路径)
     │
   output/       可选：帧缓冲给谁看
     ├─ none     什么都不做（真机形态）
     ├─ fb       写 Linux framebuffer，或作为 GPU 直驱面板的占位输出
     └─ web      浏览器投屏：http + websocket（唯一带 socket/线程的地方）
```

`hal/screen` 定义一个 `screen_output_t`（damage / tick / wants_full_refresh /
shutdown）。app 只拿到这个结构体指针，UI 完全不知道有没有人在看屏幕。网页投屏是
**编译期可关、运行期可选**的一个 output。

软件构建的零第三方运行依赖：libc + pthread + lvgl。没有 SDL / VNC / Xvfb。

RK3566 的 `aarch64` 构建在主机也是 `aarch64` 时默认启用 `HOMECTL_GPU`：物理面板由
Mali GPU + LVGL Linux DRM/EGL + NanoVG 直接渲染，网页投屏由 RGA 从 DRM 当前扫描输出
帧缓冲取帧并做旋转/RGB565 转换。这个构建额外使用板端已有的 `libmali`（EGL/GLESv2）、
`libdrm.so.2`、`libgbm.so.1`；网页镜像还使用 `librga.so.2`（RGA 1.3.1 C API，运行时
`dlopen`）。这些库由 RK3566 的 Buildroot rootfs 提供，不打包进发布包。

## macOS：Apple container（原生容器，不使用 Docker Compose）

macOS 26+ / Apple silicon 上可以直接用 Apple 的 `container` 工具，不需要 Docker Desktop。
`apple-dev.sh` 对应 `dev.sh` 的开发流程。Apple container 目前没有官方 Compose 实现，
所以这个平台请用下面的原生命令，而不是 `docker compose`：

```bash
brew install container
container system start --enable-kernel-install    # 首次安装默认 Linux 内核
./apple-dev.sh up                                 # 首次会自动构建开发镜像
./apple-dev.sh x86_64
./apple-dev.sh run-bg
./apple-dev.sh package all                        # 三架构发布包在 Project/dist/
open http://localhost:10800/
```

- 首次 `up` 会构建 Ubuntu 24.04 开发镜像（cmake/ninja、交叉编译器、LVGL），之后复用
  `homectl-dev` 容器；`Project/` 以 bind mount 方式挂到 `/work`。
- 命令与 `dev.sh` 基本一致：`x86_64` / `aarch64` / `armv7l` / `package` / `selftest` /
  `run` / `run-bg` / `shell` / `up` / `down` / `rebuild` / `status` / `--`。
- 每个架构显式使用自己的交叉工具链和 `build/<arch>` 目录；`x86` 不会在 Apple silicon
  上复用 aarch64 产物。跨架构自检由 qemu 执行。
- 投屏端口发布到宿主的 IPv4 接口，`http://localhost:10800/` 和局域网地址都可访问。
- 可选 bridge：`./apple-dev.sh bridge`，`bridge-logs` 看日志，`bridge-stop` 移除。应用容器
  通过 vmnet 网关访问宿主 8787 端口上发布的 bridge；可用 `HOMECTL_BRIDGE` 覆盖。
- 端口映射在建容器时确定；换端口用 `PORT=10805 ./apple-dev.sh down`，再
  `PORT=10805 ./apple-dev.sh up`。`./apple-dev.sh status` 会打印容器状态和访问地址。

Apple container 文档：<https://github.com/apple/container>。

## 开发流程（Docker）：compose 常驻，只 exec

目录：

```
HomeCtl/
├── compose.yml     # 开发容器 + 可部署镜像
└── Project/        # 全部代码，整个目录挂到容器的 /work
```

镜像只在第一次 `up` 时构建，之后所有命令都是 exec 进同一个常驻容器；源码 bind
mount，宿主机改完直接跑。

```bash
cd HomeCtl
./dev.sh x86_64         # 编译（增量）；容器没起会自动 up
./dev.sh run            # 前台跑，Ctrl-C 只退 app
./dev.sh run-bg         # 后台跑，打印访问地址，给平板/手机看
./dev.sh logs           # 跟日志
./dev.sh stop           # 停 app
./dev.sh selftest       # x86_64 + aarch64(qemu) + armv7l(qemu) + no-web
./dev.sh package all    # 生成 dist/ 下三架构发布包
./dev.sh shell          # 进容器 bash
./dev.sh -- ls build    # 容器里执行任意命令
./dev.sh up | down | rebuild | deploy | status
```

`dev.sh` 只是 `docker compose exec` 的薄包装，不会重建镜像；等价手写：
`docker compose exec dev ./build.sh x86_64`。

容器内 10800-10810 已映射到本机，所以打开 `http://<本机IP>:10800/`（不是
localhost），局域网设备直接访问。换端口：`PORT=10805 docker compose exec dev ./build.sh run-bg`。

改了 Dockerfile 才需要重建镜像：`docker compose build dev && docker compose up -d`。

## 容器内命令（Project/build.sh）

| 命令 | 作用 |
|------|------|
| `x86_64` / `aarch64` / `armv7l` | 编译到独立的 `build/<arch>` |
| `all` | 编译三架构发布目标 |
| `package <arch\|all>` | 构建并用 CMake install / CPack 生成 `dist/homectl-*.tar.gz` |
| `run [--w N --h N ...]` | 编译宿主架构并前台运行 |
| `run-bg [args]` | 编译宿主架构并后台运行，日志 `build/run.log` |
| `logs` / `stop` | 跟日志 / 停 app |
| `selftest [arch\|all]` | 自检；默认三架构 + no-web，跨架构走 qemu |
| `clean` | 删 `build/` 和 `dist/` |

环境变量：`PORT`（默认 10800）`JOBS`，以及给 app 的 `HOMECTL_W` `HOMECTL_H`
`HOMECTL_DISPLAY` `HOMECTL_ASSETS` `HOMECTL_FONT`。

`x86` / `arm64` / `arm` 保留为 `x86_64` / `aarch64` / `armv7l` 的命令别名；别名不会改变
目标架构，也不会复用另一个架构的构建缓存。

## 架构与发布产物

每个目标使用独立 toolchain 和 build directory。配置阶段会核对 `CMakeCache.txt` 里的
目标架构和工具链，发现复用错误会直接拒绝：

| 目标 | 工具链 | 构建目录 | 插件 |
|------|--------|----------|------|
| `x86_64` | `cmake/toolchain-x86_64.cmake`（`x86_64-linux-gnu-gcc`） | `build/x86_64/` | `page-x86_64.so` |
| `aarch64` | `cmake/toolchain-aarch64.cmake`（`aarch64-linux-gnu-gcc`） | `build/aarch64/` | `page-aarch64.so` |
| `armv7l` | `cmake/toolchain-armv7l.cmake`（`arm-linux-gnueabihf-gcc`） | `build/armv7l/` | `page-armv7l.so` |

`armv7l` 是 32 位 ARMv7 hard-float（`armhf`）目标。`selftest` 会分别构建并执行三套二进制，
不是拿宿主二进制代替。

```bash
./build.sh x86_64
./build.sh aarch64
./build.sh armv7l
./build.sh selftest                 # 三架构 + no-web
./build.sh selftest armv7l          # 只测一个目标
./build.sh package all              # 生成 dist/ 下三个 tar.gz 和 SHA256
```

发布包通过 `cmake --install` 生成独立运行目录，再由 CPack 打成
`dist/homectl-<version>-linux-<arch>.tar.gz`。解压后包含：

```
homectl-0.1.0-linux-<arch>/
├── homectl
├── font.ttf
├── web/
├── assets/
├── config/config.json, ai.example.json, prompts/
├── plugins/@gagapony/*/        # 清单/图片 + 仅当前架构的 page-<arch>.so
└── README.md
```

解压后进入目录运行 `./homectl` 即可（运行时目录用相对路径，`font.ttf` 由安装树提供）。
`dist/` 是构建产物，已在 `.gitignore` 中忽略；仓库不提交二进制。GitHub Actions 工作流
`.github/workflows/build.yml` 会按三架构矩阵构建、自检并上传 artifact。

发布包动态链接 `libc` / `libm`，由 Ubuntu 24.04 交叉工具链构建；目标设备需要兼容的 glibc
（当前二进制引用到 `GLIBC_2.34`；NanoVG 需要的 `fmodf` 由
`src/hal/glibc_compat.c` 绑定到板端可用的 `GLIBC_2.17` 版本）。如果目标板系统更老，应换用
对应 SDK/toolchain 重新构建，或另行做静态链接。`lvgl`、插件和字体已经打进发布包，
不需要在目标机上安装。`HOMECTL_GPU=ON` 的发布包还会 `NEEDED` `libdrm.so.2` 和
`libgbm.so.1`，运行 GPU 显示时加载板端 Mali/EGL/GLES，启用网页镜像时加载 `librga.so.2`。

## RK3566：Mali GPU 显示和 RGA 网页镜像

`HOMECTL_GPU` 是 CMake 选项。目标为 `aarch64` 且构建主机也是 `aarch64` 时默认开启；
其他情况默认关闭，所以 x86_64/armv7l 和 cross 构建仍然使用原来的软件 RGB565 路径。
在开发容器里（aarch64 主机但没有 `/dev/dri/card0`），`build.sh run` / `run-bg` 会自动
改用 `build/aarch64-soft` 的 `HOMECTL_GPU=OFF` 软件构建，拖动布局与板端一致；板端的
GPU 构建仍是 `build/aarch64`。需要显式控制时传 `-DHOMECTL_GPU=ON/OFF`。开发镜像已经包含 `libdrm-dev`、`libgbm-dev`；
在 x86 主机上交叉构建 aarch64 GPU 版本时，还需要目标架构的 libdrm/gbm 开发库。

开启后，用 `--display fb,web` 启动时会按下面的方式工作：

- **物理面板**：`hal/screen` 创建 LVGL 的 Linux DRM/EGL display，用 NanoVG 在 Mali-G52
  上完成绘制。当前面板原生模式是 720×1280，UI 逻辑尺寸 1280×720，默认自动采用 90° 顺时针
  内容旋转（`--fb-rotate` 仍可覆盖 0/90/180/270）。`fb` 输出在 GPU 模式下变成占位输出，
  不会再打开 `/dev/fb0`；`--no-gpu` 可强制回到软件 framebuffer。
- **网页投屏**：`web` 线程用 RGA 从 DRM 当前扫描输出 framebuffer 的 dma-buf 取帧，
  反向旋转回逻辑方向并转换/缩放为 RGB565，2 fps 采样且只在画面变化时发送。GPU 渲染路径
  不做 `glReadPixels`；浏览器输入仍按逻辑 UI 坐标发送，`input_push` 会把它换算到面板
  原生坐标，再由 LVGL 按显示旋转还原。镜像默认按全分辨率、2 fps 取帧；可用
  `HOMECTL_MIRROR_SCALE`（25-100）降低镜像分辨率，或用 `HOMECTL_MIRROR_MS` 调取帧间隔。
- **卡片切换实时渲染**：GPU 模式的卡片滑动、翻页动画和静止状态全程实时绘制页面
  控件（玻璃底板按 deck 缩放改 `size/pos/radius`，内容卡用 `transform_scale`），状态栏
  时钟、天气、打印机相机/封面在切卡过程中也是实时值——没有任何启动快照或缓存假图
  （曾试验过启动快照缓存，切卡时显示的是抓取时刻的静态图，时钟会停在缓存时刻，已
  移除）。滑动时卡片只在完全移出屏幕后才隐藏，左右最外侧的卡片会连续滑入/滑出；
  松手后动画归位。软件路径同样实时绘制。默认 GPU 路径同时最多显示两张实时卡片，
  加载壁纸时一次合成压暗遮罩和玻璃底色，翻页时不需要重复叠加全屏遮罩。
- **CPU 调频**：实时渲染路径受 CPU 调频影响明显。默认 `interactive` governor 把 CPU
  保持在 1.416 GHz；GPU 显示启动时 `homectl` 会把所有 cpufreq policy 设为
  `performance`（日志 `[power] CPU governor: performance`）。退出时会恢复先前的
  governor；`HOMECTL_CPU_PERF=0` 可以禁用此行为。
- **性能取舍**：GPU 模式下实时 backdrop blur 完全关闭——NanoVG 的模糊实现在默认帧缓冲
  上做 `glCopyTexSubImage2D` 回读，RK3566 的 tile-based Mali 驱动会返回未完成的 tile，
  表现为屏幕最左缘发糊、中间出现分块竖缝（软件渲染的 x86 没有这个问题）。GPU 的玻璃
  层因此只做半透明染色 + 1px 亮边（透明玻璃观感）。`HOMECTL_BLUR=on`
  可以打开实时模糊用于诊断（会复现上述驱动瑕疵）。软件 framebuffer 构建仍使用原来
  的实时模糊半径。
- **诊断**：`HOMECTL_GPU_STATS=1` 每秒打印 GPU 帧率，`HOMECTL_GPU_TRACE=1` 打印每帧间隔。
  两者默认关闭，不影响正常运行。
- **自检与 FPS HUD**：运行中可以从 adb 写控制文件触发确定性翻页自检：
  `adb shell 'echo on > /tmp/homectl.selftest'`。自检从第一页以 1 页/秒匀速滚到最后一页
  再返回，循环执行；页面右上角会叠一个 `FPS xx.x` 框，同时每秒把
  `[selftest] fps=...` 写入 `/tmp/homectl.log`。命令文件读取后会被删除；
  `echo off > /tmp/homectl.selftest` 停止，`echo toggle` 切换。自检期间会忽略鼠标/触摸
  输入，方便排除网页输入干扰；网页投屏可以继续开着对比。自检激活后会先丢弃约 1 秒的
  模式切换开销再开始统计。`next`、`prev`、`page 3` 会退出自检并手动导航。
- **GPU 帧节奏**：默认 `fast` 以 DRM 上一次换帧时间为基准，在下一次换帧前约四分之一
  周期启动下一帧的 CPU 工作（60 Hz 屏目标 60 FPS）。`adb shell 'echo smooth > /tmp/homectl.selftest'`
  改为每两周期一帧（目标 30 FPS）；`raw` 恢复 LVGL 原始定时。命令不改变自检开关。
  GPU HUD 统计 DRM page flip 完成事件，软件版仍统计 `RENDER_READY`，均不是 Web 帧率。
  `[drm]` 日志的 `gaps` 表示相邻两次换帧间隔的刷新周期数；稳定档应以 `2` 为主，
  `3` 和 `4+` 表示更长的停顿。统计连续翻页时跳过启停和换档窗口。
  DRM 观测依赖 LVGL EGL 驱动的 libdrm v2 回调，升级驱动后需复核 `[drm]` 计数。
  `adb shell 'tail -300 /tmp/homectl.log' | python3 scripts/frame_stats.py` 汇总最近同档位的换帧间隔。
- **GPU 复用**：`HOMECTL_MASKS=2`（默认）复用单色文字和小型圆角填充、边框的 A8 覆盖率，
  `1` 只复用文字，`0` 使用原生 NanoVG 路径。缓存只存形状，不存页面、位置、颜色或透明度。
  `[masks]` 按统计窗口输出复用绘制次数和新建纹理数。升级 LVGL 后应检查私有字形接口和
  NanoVG 链接包装是否兼容。打印机页的 JPEG 在媒体线程解码，UI 仅取最新帧；更新时要同时
  部署主程序和打印机插件。

GPU 显示需要板端 `libmali` 及其 `libEGL.so.1` / `libGLESv2.so.2`、`libdrm.so.2`、
`libgbm.so.1`；网页镜像需要 `librga.so.2`。缺少 RGA 时物理面板仍可正常使用，网页端会
提示没有视频。`HOMECTL_GPU_STATS` / `HOMECTL_GPU_TRACE` 以及 `HOMECTL_BLUR` 都是运行时
环境变量，不需要重新编译；`HOMECTL_MIRROR_SCALE`（25-100）和 `HOMECTL_MIRROR_MS`
（100-60000，单位毫秒）同样在启动时读取；`HOMECTL_CPU_PERF=0` 可关闭 CPU 调频提升。

构建镜像在克隆 LVGL 后会应用 `docker/patches/lvgl-egl-no-msaa.patch`，让 NanoVG 选择
不带 4×MSAA 的 EGL 配置；RK3566 上整页 NanoVG 重绘是填充率瓶颈，这能显著减少 GPU 开销。

## 工程结构（分层）

```
src/main.c                  解析参数，交给 app
src/app/                    config（命令行/env）、app（主循环 + 组合根 + 页面装配）、selftest
src/config/                 host 配置：
  config.{c,h}                config/config.json（端口、白名单、壁纸、卡片顺序）、变更通知
  json.{c,h}                  极简 JSON DOM（解析 + 序列化），无第三方依赖
  fsutil.{c,h}                小工具：原子写文件、递归删目录、base64 解码等
src/plugin/                 ★ 插件体系（接口 + 宿主 + ABI）：
  plugin_api.h                ★ 插件 ABI（v1）：hc_host_api_t / hc_plugin_t / hc_plugin_entry
  plugin_host.{c,h}           扫描 plugins、解析清单/配置/样式、dlopen/dlclose、管理接口
src/hal/                    screen(软件帧缓冲 / GPU DRM+NanoVG)、input(触摸)、fs(路径 + 资源写入)、
                            power(CPU 调频提升)、audio(录音/VAD/唤醒词边界；audio_hw_mock.c 模拟，
                            audio_hw_arm.c 硬件/KWS 模板)
src/output/                 可选的屏幕输出：none / web/*
  web/web.c                   投屏 websocket + 静态文件 + 白名单校验
  web/api.c                   JSON 管理接口（/api/*）
  web/gpu_mirror.c            GPU 模式：RGA 从 DRM 扫描输出取帧、旋转、转 RGB565
src/ai/                     助手服务层：ai_state（状态机）、ai_voice（唤醒→录音→WAV→/listen）、
                            ai_client（bridge 客户端：/ask /listen /weather）、
                            ha_client（HA 实体缓存 + 开关控制队列）
src/ui/core/                与页面无关的 UI 基建：
  ui_params.h                 ★ 全部 UI 参数（尺寸比例/毛玻璃参数/圆角/间距/字体/颜色）
  theme.{c,h}                 把 ui_params.h 换算成 CFG 像素 token，安装 lvgl 主题
  glass.{c,h}                 毛玻璃表面（显示层 / 控件层）
  background.{c,h}            壁纸层（解码缓存 + 压暗）
  widgets.{c,h}               label/row/col/button_ex/icon_button/bar/dot/card/panel/slider/switch
  sheet.{c,h}                 模态弹窗（毛玻璃面板）
  page.h                      ui_page_t 页面描述（title/subtitle/image/build/ctx）
  deck.{c,h}                  ★ 页面滑动：玻璃底板缩放 + 内容卡 transform，全程实时绘制
  status_bar.{c,h}            顶部状态栏（时间 / wifi / 电量，毛玻璃）
  hud.{c,h}                   自检触发文件 + 右上角 FPS HUD
  shell.{c,h}                 ui_shell_init：theme + background + deck + status bar
  ui.h                        页面只需要 include 这一个
src/ui/pages/<name>/        内置页面的实现（编译成插件 .so，不链进主程序）：
  printer/                    3D 打印机：plugin_printer.c + printer_page.c + printer_sheets.c
  ai/                         AI 助手：plugin_ai.c + ai_page.c + ai_pet.c + ai_weather.c
  home/                       智能家居：plugin_home.c + home_page.c
config/config.json          host 主配置
config/ai.json              AI 配置：唤醒词 / bridge / 天气地址 / mock / llm / asr / tts / ha
                            （含密钥，gitignore；首次运行自动生成，模板见 ai.example.json）
config/printer.json         直连打印机的 ip / serial / access_code（gitignore；模板见
                            printer.example.json）
config/prompts/*.md         提示词：Agent.md（人设与规则）、User.md（用户信息），自动发现
docs/pet.md                 像素宠物状态/换图流程 + dsh-pet 动画制作记录
docs/power-saving-plan.md   省电方案（CPU/GPU/屏幕/主循环，尚未实施）
plugins/@owner/name/        插件目录（见下）
services/bridge/bridge.py   小禾 bridge（AI 仍标准库）
services/bridge/printer.py  Bambu LAN 直连服务（paho-mqtt + Pillow，见 bridge/requirements.txt）
third_party/librga/         librga 1.3.1 C API 头文件（Apache-2.0；运行时 dlopen）
web/index.html              投屏客户端；web/admin.html 管理后台
```

依赖方向只能往下：`app → config/plugin_host`、`app → ui/core`、`app → output → hal/screen`；
插件 .so 在运行时由 `dlopen` 加载，使用主程序导出的 lvgl / ui_core / ai_core 符号（不重复链接 lvgl）。

## UI 参数集中在 ui_params.h

`src/ui/core/ui_params.h` 是唯一的参数文件：所有尺寸比例（`*_RATIO`）、百分比
（`*_PCT`）、透明度（`*_OPA`）、模糊半径、动画时长、字体比例、配色、页面 token
都在里面，用宏 + 英文注释。`theme.c` 在启动时把它们换算成当前屏幕的像素值 `CFG.*`，
其余代码只读 `CFG.*`，不再出现裸数字。常用可调项：

| 宏 | 作用 |
|----|------|
| `UI_PAD_RATIO` / `UI_GAP_RATIO` / `UI_RADIUS_RATIO` | 基础间距/圆角节奏（占 min(w,h)） |
| `UI_DISPLAY_OPA` / `UI_DISPLAY_BLUR` | 层 2（状态栏、页面卡片）的玻璃染色透明度与背景模糊半径 |
| `UI_WIDGET_OPA` / `UI_WIDGET_BLUR` | 层 3（卡片内控件）的玻璃参数 |
| `UI_WALLPAPER_DIM_OPA` | 壁纸上的压暗遮罩 |
| `UI_DECK_*` / `UI_SWIPE_RATIO` / `UI_DRAG_PAGE_FACTOR` | 卡片堆叠、动画时长、翻页阈值 |
| `UI_FONT_*_RATIO` | 字体大小比例（占 min(w,h)） |
| `UI_COLOR_*` | 调色板（背景/文字/强调/危险/玻璃色） |
| `UI_PRINTER_*` / `UI_AI_*` | 各页面自己的布局 token |
| `UI_CARD_ACTIVE_*` / `UI_GLOW_*` | 整卡激活态与开关/滑块按下光晕 |
| `UI_PRINTER_DPAD_*` | 遥控器 D-pad 圆盘与按键尺寸 |
| `UI_HOME_ORB_RATIO` / `UI_ICON_WELL_RATIO` | 智能家居电源圆标与页面快捷图标尺寸 |
| `UI_HOME_LIGHT_SLIDER_H_RATIO` | 智能家居亮度/色温滑块的视觉高度 |

共享控件也提供状态化样式：`ui_card()` 返回的卡片加上 `LV_STATE_CHECKED`
（`ui_card_set_active()`）会出现 accent/玻璃混色和细边框。智能家居的整张卡片
就是按钮：页面把透明布局层设为不可点击，在卡片事件里用移动阈值区分轻点与横向翻页，
所以既能整卡切换，又不会抢 deck 的滑动手势。`ui_button_ex()` 统一为低对比圆角矩形，
accent 只用于主按钮和选中态，不做大面积渐变/发光；`ui_icon_button()` 使用圆形图标槽。
视觉规则仍集中由 C 代码 + token/helper 管理，
不是 DOM/CSS；Home Assistant 的 Mushroom/card-mod YAML 不能直接加载到本项目的 LVGL
界面里，但同样的“毛玻璃 + 状态光晕 + 粗滑块 + 可自定义 token”效果可以用这里的
`CFG.*` 参数和控件 helper 实现。

## 三层渲染（壁纸 / 显示 / 控件）

```
层 1  background.c   壁纸图片（lv_layer_bottom）+ 压暗遮罩，无毛玻璃
层 2  状态栏 + 页面卡片   毛玻璃：背景模糊 + 半透明染色 + 1px 亮边 + 卡片投影
层 3  卡片内控件          毛玻璃：更浅的染色 + 更小的模糊半径
```

- 每个玻璃表面用 lvgl 的半透明 `bg_opa` + 1px 亮边（`rgba(255,255,255,…)` 描边）渲染，
  背后是实时壁纸（GPU 模式没有模糊，只是压暗 + 染色），不透明度很低也能读出通透层次。
  开关选中态和滑块按下时用同色 shadow 做小范围光晕（`UI_GLOW_RATIO` / `UI_GLOW_OPA`）。
- 每张卡片分成两个对象：**玻璃底板（plate）** 是屏幕层里不缩放的普通矩形，只随 deck
  缩放改 `size/pos/radius`；上层 **内容卡片** 背景透明、只负责 `transform_scale` 缩放
  内容。启用背景模糊的构建里 plate 直接模糊真实背景；GPU 构建因为驱动瑕疵关闭模糊，
  焦点卡在缩放时会额外放一张屏幕对齐的壁纸图（叠加压暗遮罩与玻璃染色），让卡片只透出
  壁纸、不透过后面那张页面卡。卡片内的控件是第三层玻璃，叠在卡片之上再次染色。
- **GPU 模式的默认值**：`aarch64` GPU 构建关闭实时 `blur_display` / `blur_widget`
  （见上文驱动瑕疵），玻璃层只做染色 + 1px 亮边；焦点卡的壁纸底板让拖动时与展开状态
  的玻璃观感一致。`HOMECTL_BLUR=on` 打开实时模糊诊断，软件fb 构建的默认值不变。
- 壁纸加载：启动/上传后把 jpg（tjpgd）解码成 RGB888，或 png（lvgl 自带 lodepng 解码成
  ARGB8888 并把 RGBA 换成 lvgl 的 BGRA），整张缓存；按 `LV_IMAGE_ALIGN_COVER` 居中铺满屏幕
  （等比缩放，不拉伸变形，超出裁掉）。

## 壁纸与管理后台

- 壁纸由 host 配置的 `wallpaper` 指定，后台上传会更新它并立即生效。
- 默认壁纸 `assets/wallpaper.jpg`：北宋 王希孟《千里江山图》局部（公有领域，
  Wikimedia Commons），可用后台替换。

## 配置目录（config/ + plugins/）

```
config/config.json                          host 主配置
config/ai.json                              AI / 大模型 / 天气地址配置（面板 + bridge 共用）
config/prompts/Agent.md, User.md            提示词（新增 .md 会自动出现在后台）
plugins/@owner/name/plugin.json             插件清单：id / name / version / type / impl / icon / description
plugins/@owner/name/config.json             插件配置（每张卡片自己的配置项，宿主交还给实现）
plugins/@owner/name/style.json              插件样式：accent / accent2（#rrggbb）
plugins/@owner/name/icon.png                可选，左侧栏图标（没有则用标题首字徽标）
plugins/@owner/name/page-<arch>.so          原生插件实现（x86_64 / aarch64 / armv7l；也支持 page.so）
plugins/@owner/name/card.png                图片类插件的图片
```

**目录命名**：`plugins/@owner/name/`（npm scoped package 风格，如 `@gagapony/3d-printer`）。
对比过 VSCode `publisher.name`、Go modules `github.com/owner/repo`、扁平 `owner-repo`：
`@scope/name` 归属清晰、不会和名字里的 `-` 混淆、是通用习惯。插件 id 就是 `@owner/name`，必须与目录一致。

**格式**：JSON（后台是浏览器，解析/序列化零成本；C 侧只有一个 ~300 行的 `src/config/json.c`，
无第三方依赖；TOML/YAML 在 C 里要引库或多写解析）。

host 配置（缺失时自动生成）：

```json
{
  "version": 1,
  "server": { "port": 10800, "allow": [] },
  "wallpaper": "assets/wallpaper.jpg",
  "pages": ["@gagapony/ai-assistant", "@gagapony/3d-printer",
            "@gagapony/home-dashboard", "@gagapony/router"]
}
```

- `pages`：主屏卡片顺序（滑动切换）= 启用插件 id 列表。
- `server.port`：后台/投屏端口（`--port` > `HOMECTL_PORT` > 此值 > 10800；改端口需重启）。
- `server.allow`：访问白名单（IP 或 CIDR，如 `192.168.31.0/24`；空 = 全部允许），HTTP 与 websocket 都校验。
- `wallpaper`：最底层壁纸路径（后台上传会写 `assets/wallpaper-upload.<jpg|png>` 并更新它）。

## 插件规范（样式 / 接口 / 实现）

一个插件 = **清单 + 配置 + 样式 + 实现 + 资源**：

| 文件 | 角色 | 内容 |
|------|------|------|
| `plugin.json` | 清单 | `id`、`name`、`version`、`type`（`native` / `image`）、`impl`（实现基名，默认 `page`）、`icon`、`description` |
| `config.json` | 配置 | 插件自己的键值（`title`/`subtitle` 由宿主显示；其余键插件通过 `host->config_get` 读写）。后台按 JSON 字段**自动生成表单**，只加键就自动出现，无需改后台 |
| `style.json` | 样式 | `accent` / `accent2`（`#rrggbb`）：宿主在创建页面时临时覆盖主题色，卡片内使用 `CFG.accent` 的控件自动跟着变（例：打印机插件用 `#00AE42`） |
| `page-<arch>.so` | 实现 | 原生插件：`type = "native"`，导出 `hc_plugin_entry()`，实现 ABI v1 |
| `card.png` 等 | 资源 | 图片类插件（`type = "image"`）的图片，由宿主内置的 image 实现渲染；图标放 `icon.png` |

原生插件接口（`src/plugin/plugin_api.h`，ABI 版本 `HC_PLUGIN_ABI_VERSION = 1`）：

```c
typedef struct hc_plugin {
    uint32_t abi_version;                       /* 必须 == 1 */
    const char *id;                             /* 必须与插件目录 id 一致 */
    const char *version;
    bool (*create)(const hc_host_api_t *host, lv_obj_t *parent); /* 构建页面内容 */
    void (*destroy)(void);                      /* 可选：清定时器/静态状态 */
    void (*tick)(void);                         /* 可选：主循环回调 */
} hc_plugin_t;

const hc_plugin_t *hc_plugin_entry(void);       /* 每个 .so 导出这一个符号 */
```

宿主提供的 `hc_host_api_t`：`config_get(key, def)`（读该插件 `config.json`）、`log(msg)`、
`plugin_id` / `plugin_dir`。实现里照常用 `ui/core/ui.h` 的控件和 `CFG` token；**不要链接 lvgl/ui_core**
（主程序 `ENABLE_EXPORTS` 导出了这些符号，dlopen 时解析）。仓库里 CMake 的 `add_hc_plugin(...)`
就是模板：编出 `page-${HOMECTL_TARGET_ARCH}.so` 并复制进对应插件目录（`.so` 已 gitignore）。

写一个原生插件的最小步骤：

```
1. 在 plugins/@owner/name/ 放 plugin.json（type:"native", impl:"page"）
2. 写 page.c：
   #include "plugin/plugin_api.h"
   #include "ui/core/ui.h"
   static bool create(const hc_host_api_t *host, lv_obj_t *parent) {
       const char *title = host->config_get("title", "未命名");
       ui_card(parent, CFG.pad);  ui_label(parent, title, CFG.font, CFG.text);
       return true;
   }
   static const hc_plugin_t P = { HC_PLUGIN_ABI_VERSION, "@owner/name", "1.0.0", create, NULL, NULL };
   const hc_plugin_t *hc_plugin_entry(void) { return &P; }
3. CMake: add_hc_plugin(my_plugin "@owner/name" plugins_src/page.c)
   或手动编：cc -shared -fPIC -I Project/src -I /opt/lvgl/include ... -o page-x86_64.so page.c
4. 后台「卡片顺序」添加这个 id，或直接刷新页面即热加载
```

热加载：插件文件（`plugin.json`/`config.json`/`style.json`/`.so`）或卡片顺序变化时，宿主在
lvgl 线程依次执行：关闭弹窗 → 拆除页面控件 → 调用旧插件的 `destroy()` → `dlclose` → 重新扫描/加载
→ 重建舞台。输出线程只写文件 + 置标志，不直接碰 lvgl。

## 语音链路（唤醒 / 录音 / 转写 / 回答）

```
（硬件 KWS 或点宠物=模拟唤醒）→ ai_wake → audio 录音（16k 单声道）
  → 能量 VAD 说完自动停 → 打包 WAV → POST bridge /listen
  → bridge 调 ASR 转文字 → fast_intent / DeepSeek(+Agent.md/User.md) 回答
  → UI 说话状态 → 回到待机
```

- **硬件边界**：`src/hal/audio.h` 只暴露 PCM + 唤醒回调；编译宏 `HOMECTL_AUDIO_HW`
  选后端：
  - `OFF`（默认）：`audio_hw_mock.c`，点宠物触发唤醒，合成 1.2s 正弦音 + 静音让 VAD 结束，
    整条链路（WAV 上传、bridge 转写、回复）都能在 x86/ARM 仿真上跑通；
  - `ON`（`-DHOMECTL_AUDIO_HW=ON`，宏值 1）：编进 `audio_hw_arm.c`，把 5 个函数换成真机
    麦克风采集 + 本地 KWS（如 sherpa-onnx，唤醒词来自 `config/ai.json` 的 `wake_word`）。
    VAD、WAV、HTTP、状态机都不用改。
- **bridge**：`services/bridge/bridge.py`（`config/ai.json` 每个请求自动热加载，环境变量兜底）；
  `services/bridge/printer.py` 负责打印机 LAN 直连（状态/控制/相机/3D 预览）：
  - 大模型：`llm.base_url` / `llm.model` / `llm.api_key`；系统提示词 = `config/prompts/Agent.md`
    + `User.md` + 工具/实体说明；工具调用仍走 Home Assistant；
  - ASR：`asr.url` / `asr.model` / `asr.api_key`（`POST /listen` 上传 WAV 转文字）；
  - TTS：`tts.url`（OpenAI 兼容 `/audio/speech`）/ `tts.model` / `tts.voice` /
    `tts.api_key` / `tts.format`（`wav` 或 `pcm`）/ `tts.sample_rate`；`POST /tts` 返回
    mono s16le WAV（`pcm` 会自动包成 WAV）。`mock` 或没配 `tts.url` 时返回按文本长度
    生成的提示音 WAV；面板 `audio_play_*` 回放，硬件后端未接好时退回原来的定时说话状态；
  - 天气：`location`（如「杭州」「杭州市西湖区」），`GET /weather` 用 Open-Meteo 地理编码 +
    预报（无需 key），bridge 缓存 10 分钟；`mock: true` 时返回示例数据；
  - `mock`：勾选时 /listen 返回轮换的示例语音文本、/weather 返回示例天气，不调真实服务。
- **AI 卡片天气**：`ai_weather.c` 定时 `GET /weather`（30 秒问一次，bridge 侧有缓存），
  地址改完后台保存后最迟 30 秒反映到面板。

## 管理后台的自动 JSON 表单

AI 与大模型、提示词、宠物形象都归属 **AI 助手卡片**（`#/plugin/@gagapony/ai-assistant` 页内），
不设全站 AI 顶级入口；其他卡片不接触 AI，需要 HA 状态时经由 AI 助手/bridge 查询。
后台不再写死字段：`/api/plugins` 返回每个插件完整的 `config` / `style` JSON，
`/api/ai` 返回整个 `config/ai.json` 和 `config/prompts/*.md`。前端把 JSON 递归渲染成表单：

- 字符串 → 输入框（长文本/多行自动变 textarea），数字 → number，布尔 → 复选框，
  数组/对象 → 递归分组或 JSON 文本域；
- 之后插件 `config.json` / `style.json` 或 `config/ai.json` 里**加新字段会自动出现在后台**；
  `config/prompts/` 里新增 `.md` 文件也会自动出现编辑框；
- 插件页另有「宠物形象」上传（仅 AI 助手）：按状态分别写入插件目录
  `pet*.png` 并更新 `config.json` 的 `pet` / `pet_blink` / `pet_greet` /
  `pet_listening` / `pet_thinking` / `pet_speaking` 字段；缺状态图回退待机，待机也没有
  时回退矢量小机器人（制作流程见 `docs/pet.md`）。

## 管理后台（左侧 options 栏）

`http://<本机IP>:10800/admin` —— Tokyo Night 深色主题；左侧是一列管理页选项，右侧只显示当前选中的那一页。
文件选择均为主题化按钮（隐藏原生 input）；JSON 表单里的 `#rrggbb` 颜色字段显示色块，点击弹出画板
（HSV 取色 + 色相条 + 16 进制输入 + Tokyo Night 预设色），插件样式区带 accent/accent2 实时预览。

```
┌ HomeCtl 后台 ────────┬──────────────────────────────┐
│ 主机                   │  3D 打印机                     │
│   · 主机设置            │  ┌─────────────────────────┐  │
│   · 最底层壁纸          │  │ 标题 / 副标题            │  │
│   · 卡片顺序            │  │ 主色 accent / 辅色       │  │
│ 插件                   │  │ [保存]      [卸载插件]    │  │
│   · AI 助手            │  └─────────────────────────┘  │
│   · 3D 打印机          │                               │
│   · 智能家居           │                               │
│   · 软路由             │                               │
│ 扩展                   │                               │
│   · 安装插件           │                               │
└───────────────────────┴──────────────────────────────┘
```

- **主机设置**：端口、访问白名单。
- **最底层壁纸**：预览 + 上传 JPG/PNG。
- **卡片顺序**：上移/下移/移除/添加已安装插件 → 写 `pages`，主屏立即重建 deck。
- **插件 → 每个插件一个配置页**：标题/副标题（`config.json`）、主色/辅色（`style.json`）、卸载；
  左侧插件名后的圆点表示是否显示在主屏（绿=显示）。
- **安装插件**：选择或拖入插件文件夹（清单/配置/样式/图片/`page-<arch>.so`）→ 写入
  `plugins/@owner/name/` → 热加载；再在「卡片顺序」里添加即可显示。
- 路由用 URL hash（`#/host`、`#/plugin/%40gagapony%2F3d-printer` …），刷新后停在原页面。

管理接口（`src/output/web/api.c`）：

| 方法 | 路径 | 作用 |
|------|------|------|
| GET | `/api/config` | 读 host 配置 |
| POST | `/api/config` | `{"pages":[...],"server":{"port":N,"allow":[...]}}` |
| GET | `/api/plugins` | 插件列表（type/impl/title/subtitle/accent/error/enabled） |
| POST | `/api/plugins/save/<id>` | `{"config":{...},"style":{...}}` → 写插件 `config.json` / `style.json` |
| POST | `/api/plugins/install` | `{"id":"@owner/name","files":[{name,text} \| {name,base64}]}` |
| POST | `/api/plugins/remove/<id>` | 删除插件目录（`pages` 里保留 id 时会被跳过） |
| GET / POST | `/api/wallpaper` | 读 / 上传壁纸（≤8MB 的 jpg/png 原始字节） |

## 网页投屏是可选项
## 配置与插件（config/ + plugins/）

```
config/config.json                         host 主配置
plugins/@gagapony/3d-printer/plugin.json   插件清单（id / name / version / type / description）
plugins/@gagapony/3d-printer/config.json   插件配置（标题 / 副标题 / IP / SN / 机型）
plugins/@gagapony/router/card.png           图片插件的资源示例
```

**目录命名**：`plugins/@owner/name/`（npm scoped package 风格，如 `@gagapony/3d-printer`）。
对比过：VSCode 的 `publisher.name`、Go modules 的 `github.com/owner/repo`、扁平 `owner-repo`；
`@scope/name` 一眼看出归属、不会和名字里的 `-` 混淆、是大家熟悉的形式，所以用它。
插件 id 就是 `@owner/name`，和目录一一对应（`plugin.json` 里的 `id` 必须一致，否则报错）。

**配置格式**：JSON。原因：后台是浏览器页面，`JSON.parse/stringify` 零成本；C 侧只需要一个
很小的解析器（`src/config/json.c`，无第三方依赖）；TOML/YAML 在 C 里要么引库要么写更多解析代码。
host 配置示例（首次运行不存在时会自动生成）：

```json
{
  "version": 1,
  "server": { "port": 10800, "allow": [] },
  "wallpaper": "assets/wallpaper.jpg",
  "pages": ["@gagapony/ai-assistant", "@gagapony/3d-printer",
            "@gagapony/home-dashboard", "@gagapony/router"]
}
```

- `server.port`：后台/投屏端口（`--port` > `HOMECTL_PORT` > 此值 > 10800；改端口重启生效）。
- `server.allow`：访问白名单，支持单 IP 或 CIDR（`192.168.31.0/24`）；空数组 = 允许全部。对所有
  HTTP 与 websocket 连接都生效，不在名单内返回 403。
- `wallpaper`：最底层壁纸路径（后台上传会写 `assets/wallpaper-upload.<jpg|png>` 并更新这里）。
- `pages`：卡片顺序 = 启用的插件 id 列表。改顺序/增删卡片都改这里。

**插件类型**：

| type | 说明 |
|------|------|
| `native` | 原生插件：`impl` 指定模块基名，宿主加载 `page-<arch>.so`（打印机、AI 助手、智能家居） |
| `image` | 纯配置卡片：`config.json` 里 `image` 指 `card.png`，任意 JPG/PNG |

插件目录可以没有 `config.json`（默认 title=name），但 `image` 类型必须有图片。

## 管理后台

`http://<本机IP>:10800/admin`（一个页面，四块，全部即时生效，不需要重启）：

1. **主机设置**：端口、访问白名单。
2. **最底层壁纸**：预览 + 上传 JPG/PNG。

4. **插件配置**：每个插件的标题/副标题（以及卸载），保存即重绘；**安装插件**：选择或拖入
   插件文件夹（`plugin.json` / `config.json` / `card.png`）→ 写入 `plugins/@owner/name/` →
   热加载，然后在「卡片顺序」里添加即可显示。

管理接口（JSON，`src/output/web/api.c`）：

| 方法 | 路径 | 作用 |
|------|------|------|
| GET | `/api/config` | 读 host 配置 |
| POST | `/api/config` | `{"pages":[...],"server":{"port":N,"allow":[...]}}` |
| GET | `/api/plugins` | 插件列表（含 title/subtitle/error/enabled） |
| POST | `/api/plugins/config/<id>` | 覆盖插件 `config.json`（id 需 URL 编码） |
| POST | `/api/plugins/install` | `{"id":"@owner/name","files":[{name,text} \| {name,base64}]}` |
| POST | `/api/plugins/remove/<id>` | 删除插件目录并从 `pages` 移除 |
| GET / POST | `/api/wallpaper` | 读 / 上传壁纸（≤8MB 的 jpg/png 原始字节） |

热加载流程：任何写操作在 `config` 层置变更标志；lvgl 线程在主循环 `app_pump()` 里
或 `plugin_take_changes()` 变化 → 关弹窗、卸载旧插件（`destroy` + `dlclose`）、重新扫描/加载插件、
重建 deck（`ui_deck_init` 可重复调用）、重载壁纸。输出线程从不直接碰 lvgl。

## 网页投屏是可选项

编译期关掉 —— 没有 socket、没有 http、不创建任何线程（pthread 只用于触摸队列的锁）：

```bash
docker compose exec dev ./build.sh noweb    # 宿主架构 + -DHOMECTL_WITH_WEB=OFF
docker compose exec dev ./build/noweb/homectl --selftest
```

运行期选择：`--display fb,web`（`HOMECTL_DISPLAY`，输出名可逗号组合），`--port 0` 等同关闭。

`noweb` 是宿主架构的解耦检查，不是发布目标；`./build.sh selftest` 默认也会把 no-web
版本编译并跑一遍，防止耦合偷偷长回来。

投屏协议（`output/web/web.c` 顶部注释）：服务端先发 `{"w":800,"h":480}`，之后
`type=1 | u16 x | u16 y | u16 w | u16 h | RGB565 小端像素` 的脏矩形；浏览器回传
`type=1 | u16 x | u16 y | u8 pressed`。最多同时 4 个观众（多个标签页/平板），
  同一帧广播给所有人；跟不上的观众会被断开，自己在 0.8 秒后重连。

GPU 模式下服务端改为用 RGA 从扫描输出取帧，按画面变化发送整帧（2 fps 采样），
浏览器看到的仍是逻辑分辨率（当前面板 720×1280 时为 1280×720）的 RGB565 画面，触摸坐标也按逻辑 UI 发送。

## 真机显示（rk3566）

GPU 构建（`HOMECTL_GPU=ON`，aarch64 主机上默认开启）里，`--display fb` 由 Mali GPU
和 LVGL Linux DRM/EGL/NanoVG 直接驱动面板；`fb` 输出本身只作占位。面板物理
720x1280，UI 用 1280x720 逻辑分辨率横屏渲染，自动采用 90° 顺时针旋转（逻辑顶边
落到面板右侧）。`--fb-rotate` 仍可显式指定 0/90/180/270。`--no-gpu` 或非 GPU 构建
才走原来的软件路径：LVGL 用 RGB565 帧缓冲渲染，按脏区域转换成 XRGB8888 后写入
Linux framebuffer（`/dev/fb0`，`lseek + write`，不用 mmap——旧的 4.19 内核的 fbdev
mmap 在 `drm_gem_mmap_obj` 会触发空指针 oops）：

```bash
./build.sh aarch64
./build/aarch64/homectl --display fb --w 1280 --h 720 --port 0
```

`--port 0` 关掉网页输出；`--fb-device PATH` 只在软件路径下生效（默认 `/dev/fb0`）；
`--fb-rotate 0|90|180|270` 显式指定顺时针旋转角度（省略时按尺寸自动判断，屏幕
顶边在另一侧时用 `--fb-rotate 270`）。屏幕和网页可以同时开：
`--display fb,web --port 10800`，网页里的触摸会驱动同一个 LVGL 实例，所以物理屏
也会跟着动。GPU 模式下的网页镜像实现见上面的「RK3566：Mali GPU 显示和 RGA 网页镜像」。

## 屏幕尺寸全部参数化

没有写死像素，全部由 `w/h` 按比例算，集中在 `src/ui/core/theme.c: tokens_init()`
（比例常量在 `src/ui/core/ui_params.h`）：

| 参数 | 取值 | 说明 |
|------|------|------|
| `UI_DECK_SCALE_*` | 横 `0.62` / 竖 `0.80` | 拖动时页面缩成多大（静止 1.0 满屏） |
| `UI_DECK_STEP_FACTOR` | `0.78` | 相邻卡片中心距 / deck 宽 |
| `UI_DECK_SIDE_SCALE_SCR` / `UI_DECK_SIDE_OPA` | `220` / `190` | 更远卡片的缩放 / 透明度 |
| `UI_DECK_ZOOM_IN_MS` / `UI_DECK_SNAP_MS` | `140` / `300` | 缩小进卡片视图 / 松手吸附+放大回满屏 |
| `UI_STRIP_*` | 宽 `0.55*w`，厚 `0.012*h`，触摸带 `0.15*h` | 底部整条 |
| `UI_SWIPE_RATIO` / `UI_DRAG_PAGE_FACTOR` | `0.055` / `0.90` | 翻页阈值 / 一页的拖动距离 |
| `radius` `pad` `gap` | `0.035/0.035/0.02 × min(w,h)` | 圆角/内边距/间距 |
| 字体 | 标题 `0.05`，正文 `0.034`，小字 `0.029` × `min(w,h)` | 运行时 TTF |

```bash
docker compose exec dev ./build.sh run --w 1280 --h 800
docker compose exec dev ./build.sh run --w 480  --h 800
```

## AI 助手页（第 4 页）

```
├ AI 助手                                          小禾小禾  ⚙ ┤
│ ┌ 晴 24°C            杭州 / 东南风 2 级 ┐ ┌──────────────┐ │
│ │ 明天 26° / 17°             湿度 48%  │ │  像素小禾      │ │
│ └──────────────────────────────────────┘ │  (待机/聆听/  │ │
│ ┌ 17:56                    12月14日 周一 ┐ │   思考/说话)  │ │
│ │ 下午好                                │ │  💬 回答气泡  │ │
│ └──────────────────────────────────────┘ └──────────────┘ │
│ ┌ ● 正在回答... ─────────────────────────────────────────┐ │
└────────────────────────────────────────────────────────────┘
```

- 左列：天气卡 + 大时钟卡（问候语随时段变化）；右列：像素小宠物（`ai_pet.c` 默认用
  `pet*.png` 切换待机/眨眼/点我/聆听/思考/回答，没有图片时回退到矢量小机器人：眨眼/
  聆听竖眼/思考眯眼/说话张嘴）+ 回答气泡；底部：唤醒语音条，颜色跟随状态。
- 状态机在 `src/ai/ai_state`，页面只订阅；`ai/ai_client` 负责问 bridge。
- **仿真里点宠物 = 说了一句「小禾小禾…」**（顺序轮流用 3 个示例问题：打印剩余时间、
  关客厅灯、关打印机灯）。时序：唤醒 → 聆听 1.2s（模拟 VAD 说完）→ 思考 + 问 bridge →
  气泡显示回答并播报 ~2-4s → 回到待机。
- 卡片没有设置按钮；唤醒词/城市/bridge 地址以后由后台主机设置管理。天气和时钟是演示数据。

## 小禾 bridge（家里服务器）

```bash
./dev.sh bridge          # docker compose --profile ai up -d bridge（mock 模式，8787）
# 或直接：python3 Project/services/bridge/bridge.py

curl -s localhost:8787/health
curl -s localhost:8787/ask -H 'Content-Type: application/json' \
     -d '{"text":"小禾小禾，还有多久打印完"}'
```

- 真环境：`HA_URL` + `HA_TOKEN`（智能家居走 HA）、`config/printer.json`（打印机直连）、
  `DEEPSEEK_API_KEY`（tool-calling 兜底）、`ASR_URL`/`ASR_KEY`（`/listen` 转写）。
- 意图路由：**热词规则优先**（打印剩余时间读 `sensor.*剩余/进度*`；开关设备按实体名
  模糊匹配 → `POST /api/services/<domain>/<turn_on|turn_off>`），匹配不到才把实体表
  + 问题交给 DeepSeek 调 `ha_control` / `ha_read_state`，执行后再组织回答。
- 面板侧通过 `HOMECTL_BRIDGE`（compose 里默认 `http://host.docker.internal:8787`）连接；
  bridge 没起时气泡给出离线示例回答，不会卡住。
- 离线单测：`python3 Project/services/bridge/test_bridge.py`（伪造实体表验证规则层）。

## 交互（滑动卡片 deck）

```
┌ 状态栏 17:24                                   wifi  🔋78% ┐
├───────────────────────────────────────────────────────────┤
│                    ┌─── 当前页（满屏）────┐                 │
│                    │  拖动时缩成卡片，左右  │                 │
│                    │  相邻页缩小并垫在下面  │                 │
│                    └──────────────────────┘                 │
└───────────────────────────────────────────────────────────┘
```

- 顶部状态栏常驻：时间（跟随系统时区）、wifi、电量（演示值，后端调用 `status_bar_set_*` 更新）。
- **静止**：当前页满屏（玻璃卡片），没有邻居、没有底部条。
- **一拖动**：页面缩成卡片，左右相邻页滑入、缩小、被中间卡片盖住（玻璃底板做真实背景模糊），
  底部细条淡入；松手立即吸附并同步放大回满屏。
- 底部 15% 带状区域拖动：在所有页面间连续切换（最左→最右 = 第一页→最后一页）。
- 卡片顺序 / 启停 / 标题 / 样式全部在网页后台配置，主屏不再有齿轮设置按钮。
- 参数来自 `ui_params.h`（`UI_DECK_*`、`UI_DECK_SIDE_*`、`UI_STRIP_*`、`UI_SWIPE_RATIO` 等）。

## 页面内容

每个页面是一个 `ui_page_t`（见 `src/ui/core/page.h`）：有 `build` 就用 lvgl 控件画，
否则显示 `image` 指定的图片（按 `LV_IMAGE_ALIGN_CONTAIN` 缩放进卡片，png/jpg 都支持，
换图不用编译：直接覆盖 `assets/pageN.png`）。

**第 2 页（3D 打印机）** 是控件绘制，布局移植自
[KSDIY-F101](https://github.com/Kevincoooool/KSDIY-F101) 的 Bambu 面板
（`Pages/Home/HomeView.c` 横屏布局 + `Pages/Print` + `Pages/Control`，Apache-2.0，
抬头有注明）。打印机走**局域网直连**，不经过 Home Assistant；HA 只负责第 3 页的
智能家居：

```text
┌ P1S  ● 在线 已完成 ┐ ┌ 当前任务 ................. [任务详情] ┐
│ ┌ 相机 320x180 ┐  │ │ [3D 预览图] MSkadis_200(2)_Full_Hole_R │
│ │  P1S 打印仓  │  │ │              100%        剩余 0 分钟 │
│ └──────────────┘  │ │              [====================]  │
│ 01P00A451100502    │ │              第 25 / 25 层 - PETG    │
│ LAN 192.168.7.183  │ ├ 喷头 24°C / 0°C ┬ 热床 22°C / 0°C    │
│ [局域网直连]        │ └ AMS 23°C ───────────────────────────┘
└────────────────────┘ └ 任务  控制  设置 ───────────────────┘
```

- 直连配置在 `config/printer.json`（`.gitignore` 忽略）：`ip`、`serial`、
  `access_code`、`model`。访问码只存这里，不进入面板、Git 或日志；模板是
  `config/printer.example.json`。插件自己的 `config.json` 里的 `ip`/`model`/`serial`
  仅作显示兜底，直连状态返回后会覆盖；旧的 `entity_prefix` 已移除，智能家居页面
  的 `home-dashboard/config.json` 仍保留自己的 `exclude_prefix`。
- bridge 使用 MQTT/TLS `8883`（`bblp` + 访问码）读状态和发命令，相机 TLS `6000`
  取 JPEG 帧，隐式 FTPS `990` 取当前任务的 `.3mf`。状态每 1 秒轮询；相机约 1 秒
  一帧（后台持续接收、面板请求时才缩放转发）；3D 预览约 4 秒检查一次，只在封面
  变化时重绘。图片按 320×180 或 480×270 请求，bridge 用 Pillow 缩放。
- 左上相机是打印机自己的仓内相机，不是 HA 的 `camera` 实体；任务卡缩略图是当前
  任务 `.3mf` 里的 `Metadata/plate_N.png`，由 bridge 通过 FTPS 查找/下载并提取。
  当前用的是 P1S 的 `cache/MSkadis_200(2)_Full_Hole_R.3mf` 的 plate 8 预览。
- 主卡片显示在线、打印状态、任务名、进度、剩余时间、当前/总层数、耗材、喷嘴/热床/
  AMS 温度。**任务详情**显示文件、进度、剩余、层数、打印盘、耗材、速度档和温度；
  **设置**显示连接方式、IP、SN、机型、控制前提、访问码位置、MQTT/FTPS/相机端口。
- AI 助手的打印机快问快答（还剩多久、打印机灯、暂停/继续/停止）也优先走直接 LAN
  服务；智能家居灯光/空调/音箱仍走 HA。完整 LLM 工具链仍以 HA 实体为主。
- **控制**页（纵向滚动）包含参考项目的核心控制：暂停/继续、停止、自动调平，
  速度档（静音/标准/运动/狂暴），0.1/1/10 mm 步长 X/Y/Z 点动，退料/进料 10 mm，
  喷头刻度与 180/200/220/240 预设，热床 40/60/80/100 预设和 ±5°C，以及模型/辅助/机箱
  风扇百分比（P1S 只显示模型风扇）。按钮按当前状态自动禁用，例如打印中不能点动，
  喷嘴低于 170°C 不能挤出。移动区做成遥控器式 D-pad：上/下对应 Y±，左/右对应 X±，
  中间 `OK` 回零，步长、Z± 和挤出在右侧；卡片分组承载其余操作。
- **控制命令需要打印机开启 LAN Only + 开发者模式**。当前固件会对第三方 LAN 的
  `print.*` 命令校验签名；未开启时暂停/移动/温度/速度/风扇会被打印机拒绝
  （`err_code 84033543`），控制页顶部会显示这条提示。相机、3D 预览、状态和灯光
  `system.ledctrl` 不受此限制。开启步骤见
  [Bambu Lab 官方说明](https://wiki.bambulab.com/en/knowledge-sharing/enable-developer-mode)；
  开发者模式会断开 Bambu Cloud/远程访问，这是固件行为。
- 停止/暂停/继续在无活动任务时会被桥拒绝；所有指令都在 bridge 校验状态后发送，
  面板只把 `printer_client` 的 JSON 命令排队，不直接说 MQTT。bridge 会把打印机的
  ack/err_code 合并到 `/printer/state` 的 `last_result`/`last_error`。
- 还需要说明的限制：参考项目的**文件浏览器/开始打印/删除/上传**、AMS 烘干/换料、
  固件管理、延时摄影/录像等还没有移植到这张卡片；相机是约 1 秒一帧的刷新画面，
  不是硬件解码的连续视频流。
- 面板的打印机状态和图片都不再调用 `/ha/states`、`/ha/execute`、`/ha/image`；这些
  HA 接口仍保留给智能家居卡片和 AI 助手。实现见 `src/ai/printer_client.c`、
  `src/ui/pages/printer/printer_page.c`、`printer_sheets.c` 和
  `services/bridge/printer.py`。

**第 3 页（智能家居）** 是原生插件（不再是静态图片），按配置的域动态列出设备：

```text
┌ 智能家居                                  灯光 / 空调 / 开关 ┐
│ Home Assistant                                  40 个设备实体 │
│ 灯光                                                     6 │
│ [小夜灯 灯 亮度 ── 色温 ──]  [情景Mesh色温灯 52% / 3688K]    │
│ [PonyRoute 指示灯 ●] [rn01_minet 指示灯 ●] [Xiaomi_EFC3 不可用] │
│ 空调                                                       │
│ [卧室小米空调 不可用] [空调插座 空调 ○]                         │
│ 音箱 / 播放器                                               │
│ [小爱音箱Play 待机 ○]                                       │
│ 开关（向下滚动）                                             │
└────────────────────────────────────────────────────────────┘
```

- 默认配置 `domains: light,climate,media_player,cover,fan,lock,switch`，
  `exclude_prefix: p1s_01p00a451100502` 把打印机自己的灯/开关留在打印机卡片；
  当前得到 40 个设备实体。`plugins/@gagapony/home-dashboard/config.json` 可以改这两个
  字段来调整列表。
- 每个实体是毛玻璃 tile，整张卡片就是按钮（不再有系统 toggle 或卡片内的横条按钮）：
  左侧是大号圆形电源图标，右侧是名称和状态；`light` / `switch` / `climate` /
  `media_player` 等都能走 HA 的 `turn_on` / `turn_off`。可用实体开启时，整张卡片、
  圆形图标切到 accent 态，不可用实体显示为灰色且禁用。轻点卡片切换状态；`ui_deck`
  横向翻页仍然有效（卡片内记录按下点到释放点的位移，超过阈值就按滑动处理，不触发点击）。
  列表纵向滚动；状态每 3 秒刷新，点击后连续强制刷新几次，避免 HA 状态延迟造成的回跳。
- 支持亮度/色温的灯会显示成一张大卡片：头部是电源圆标、名称和状态，下面是轨道内缩的
  加粗亮度滑块和色温滑块，保证 0%/100% 的旋钮也不会被卡片圆角裁掉。数据
  来自 bridge `/ha/states` 里的 `supported_color_modes` / `brightness` /
  `color_temp_kelvin` / `min_color_temp_kelvin` / `max_color_temp_kelvin`；滑块松手后
  调用 HA 的 `set_brightness` / `set_color_temp`（bridge 把色温写成
  `light.turn_on` 的 `color_temp_kelvin`）。名称里带“指示灯”的灯即使 HA 报了亮度也
  保持紧凑 tile，避免把灯带指示灯都做成大卡片。
- 分类标题会显示数量（灯光 / 空调 / 开关…）；可调光灯的大卡片排在同分类前面，其余
  仍是三列紧凑 tile。首页只显示设备域，不把 238 个 sensor/binary_sensor 全堆到卡片里；
  需要看传感器时在 AI 助手或后台按实体 ID 查询。当前空调只做了开关，温度/模式/风量
  调节尚未做。

## 字体

默认 lvgl 自带 `SourceHanSansSC` 子集（字形不全）。有 TTF 时（`HOMECTL_FONT`，
或 `/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf`）按屏幕比例渲染任意
中文，拉丁/数字用 montserrat 兜底。AI 助手的大时钟使用 Monaspace Neon，字体文件为
`assets/MonaspaceNeonFrozen-Regular.ttf`（SIL OFL，许可文本在
`assets/Monaspace-OFL.txt`）；`HOMECTL_FONT_MONO` 可覆盖这个字体或回退到普通字体。
量产建议用 `lv_font_conv` 只嵌用到的字。

## 验证

```bash
docker compose exec dev ./build.sh selftest   # 断言满屏/卡片视图/翻页/底部整条
python3 scripts/ws_probe.py --url ws://127.0.0.1:10800/ws --png /tmp/shot.png
python3 scripts/ws_probe.py --png /tmp/mid.png --hold --drag 0.8,0.5,0.45,0.5
# --hold 保持手指按下不放，用来截“拖动中”的卡片视图
```

## 部署镜像

```bash
docker compose --profile deploy up -d --build app   # 自包含二进制/Web/插件/配置/字体
# 或直接跑发布包（目标架构匹配即可）
tar xzf homectl-0.1.0-linux-aarch64.tar.gz
cd homectl-0.1.0-linux-aarch64 && ./homectl
```

## 已知限制

- 语音链路目前只实现到“状态机 + bridge（文字）+ 模拟唤醒”：真机的本地唤醒词
  （sherpa-onnx KWS）、ALSA 录音/播放、VAD、500ms 预录缓冲、ASR/TTS 都还没接
  （`hal/wake`、`hal/audio` 预留；仿真用点宠物代替唤醒）。
- HA 实体清单现在按 `HA_DOMAINS` 过滤 `/api/states`，还没改成 HA Assist 的
  “已暴露实体”清单（`homeassistant/expose_entity/list`）。
- 中文别名匹配是简单的字符重合度；"客厅的灯" 这类依赖实体 friendly_name 里有
  “客厅”“灯”，后续要加别名表/区域（area）信息。

- 帧率不封顶：动画期间 800x480 约 20MB/s，局域网够，2.4G Wi-Fi 会卡；要上公网再加
  fps 上限或 JPEG。
- 单点触控；最多 4 个观众（超出时回收最早的连接）。
- 真机显示已可通过 `--display fb --w 1280 --h 720` 输出到 `/dev/fb0`（见上）；
  触摸驱动还没接，`hal/input.c` 目前只接受网页投屏/模拟输入。
- 页面图片运行时解码（方便迭代）；真机上建议预转 RGB565 二进制省 CPU 和内存。
- 毛玻璃是软件渲染：静态界面很省，但拖动大动画时 800x480 会吃满一个核（x86_64 仿真
  数据；真机 ARM 会更慢，必要时把 `UI_DISPLAY_BLUR` / `UI_WIDGET_BLUR` 调小或关掉）。
