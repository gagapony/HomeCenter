# HomeCtl

家庭中控的 LVGL 框架。同一份 C 代码，显式构建 x86_64 / aarch64 / armv7l 三种 Linux 架构，
无图形界面（无 X11 / Wayland / SDL）。

```
   app/          主循环、参数、自检           ← 不认识“屏幕去哪儿了”
     │
   ui/           纯 lvgl：卡片堆叠、页面、面板  ← 不认识 json/socket/文件
     │
   hal/          screen(帧缓冲 + lvgl display) / input(触摸) / fs(路径)
     │
   output/       可选：帧缓冲给谁看
     ├─ none     什么都不做（真机形态）
     └─ web      浏览器投屏：http + websocket（唯一带 socket/线程的地方）
```

`hal/screen` 定义一个 `screen_output_t`（damage / tick / wants_full_refresh /
shutdown）。app 只拿到这个结构体指针，UI 完全不知道有没有人在看屏幕。网页投屏是
**编译期可关、运行期可选**的一个 output。

零第三方运行依赖：libc + pthread + lvgl。没有 SDL / VNC / Xvfb。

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
（当前二进制引用到 `GLIBC_2.34`）。如果目标板系统更老，应换用对应 SDK/toolchain 重新构建，
或另行做静态链接。`lvgl`、插件和字体已经打进发布包，不需要在目标机上安装。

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
src/hal/                    screen(帧缓冲+lvgl display)、input(触摸)、fs(路径 + 资源写入)、
                            audio(录音/VAD/唤醒词边界；audio_hw_mock.c 模拟，audio_hw_arm.c 硬件/KWS 模板)
src/output/                 可选的屏幕输出：none / web/*
  web/web.c                   投屏 websocket + 静态文件 + 白名单校验
  web/api.c                   JSON 管理接口（/api/*）
src/ai/                     助手服务层：ai_state（状态机）、ai_voice（唤醒→录音→WAV→/listen）、
                            ai_client（bridge 客户端：/ask /listen /weather）
src/ui/core/                与页面无关的 UI 基建：
  ui_params.h                 ★ 全部 UI 参数（尺寸比例/毛玻璃参数/圆角/间距/字体/颜色）
  theme.{c,h}                 把 ui_params.h 换算成 CFG 像素 token，安装 lvgl 主题
  glass.{c,h}                 毛玻璃表面（显示层 / 控件层）
  background.{c,h}            壁纸层（解码缓存 + 压暗）
  widgets.{c,h}               label/row/col/button_ex/icon_button/bar/dot/card/panel/slider/switch
  sheet.{c,h}                 模态弹窗（毛玻璃面板）
  page.h                      ui_page_t 页面描述（title/subtitle/image/build/ctx）
  deck.{c,h}                  ★ 卡片堆叠：满屏当前页，拖动时才出现卡片视图/相邻卡片/底部条
  status_bar.{c,h}            顶部状态栏（时间 / wifi / 电量，毛玻璃）
  shell.{c,h}                 ui_shell_init：theme + background + deck + status bar
  ui.h                        页面只需要 include 这一个
src/ui/pages/<name>/        内置页面的实现（编译成插件 .so，不链进主程序）：
  printer/                    3D 打印机：plugin_printer.c + printer_page.c + printer_sheets.c
  ai/                         AI 助手：plugin_ai.c + ai_page.c + ai_pet.c + ai_weather.c
config/config.json          host 主配置
config/ai.json              AI 配置：唤醒词 / bridge / 天气地址 / mock / llm / asr / tts / ha
                            （含密钥，gitignore；首次运行自动生成，模板见 ai.example.json）
config/prompts/*.md         提示词：Agent.md（人设与规则）、User.md（用户信息），自动发现
docs/pet.md                 AI 宠物形象制作流程记录（dsh-pet）
plugins/@owner/name/        插件目录（见下）
services/bridge/bridge.py   小禾 bridge（家里服务器，Python 标准库）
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

## 三层渲染（壁纸 / 显示 / 控件）

```
层 1  background.c   壁纸图片（lv_layer_bottom）+ 压暗遮罩，无毛玻璃
层 2  状态栏 + 页面卡片   毛玻璃：背景模糊 + 半透明染色 + 1px 亮边 + 卡片投影
层 3  卡片内控件          毛玻璃：更浅的染色 + 更小的模糊半径
```

- 每个玻璃表面用 lvgl 的 `blur_backdrop`（真实背景模糊）+ 半透明 `bg_opa` +
  细节描边独立渲染：**两个玻璃卡片重叠时，上层再模糊/染色一次，效果自然叠加**，
  拖动卡片时能看到透明度和模糊的层次。
- 每张卡片分成两个对象：**玻璃底板（plate）** 是屏幕层里不缩放的普通矩形，只随 deck
  缩放改 `size/pos/radius`，所以任何缩放比例下 lvgl 都能对它做真实的背景模糊；上层
  **内容卡片** 背景透明、只负责 `transform_scale` 缩放内容。拖动时卡片也是毛玻璃。
  卡片内的控件是第三层玻璃，叠在卡片之上再次模糊/染色。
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
- **bridge**：`services/bridge/bridge.py`（`config/ai.json` 每个请求自动热加载，环境变量兜底）：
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
- 插件页另有「宠物形象」上传（仅 AI 助手）：写入插件目录 `pet.png` 并更新 `config.json` 的
  `pet` 字段，面板用图片替代矢量宠物（制作流程记录见 `docs/pet.md`）。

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
plugins/@gagapony/3d-printer/config.json   插件配置（title / subtitle，image 类型加 image）
plugins/@gagapony/home-dashboard/card.png  插件资源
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
| `builtin:printer` | 内置 3D 打印机页面（`src/ui/pages/printer/`） |
| `builtin:ai` | 内置 AI 助手页面（`src/ui/pages/ai/`） |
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

运行期选择：`--display web|none`（`HOMECTL_DISPLAY`），`--port 0` 等同关闭。

`noweb` 是宿主架构的解耦检查，不是发布目标；`./build.sh selftest` 默认也会把 no-web
版本编译并跑一遍，防止耦合偷偷长回来。

投屏协议（`output/web/web.c` 顶部注释）：服务端先发 `{"w":800,"h":480}`，之后
`type=1 | u16 x | u16 y | u16 w | u16 h | RGB565 小端像素` 的脏矩形；浏览器回传
`type=1 | u16 x | u16 y | u8 pressed`。最多同时 4 个观众（多个标签页/平板），
  同一帧广播给所有人；跟不上的观众会被断开，自己在 0.8 秒后重连。

## 屏幕尺寸全部参数化

没有写死像素，全部由 `w/h` 按比例算，集中在 `src/ui/ui.c: ui_cfg_init()`：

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
│ │ 明天 26° / 17°             湿度 48%  │ │   小宠物      │ │
│ └──────────────────────────────────────┘ │  (待机/聆听/  │ │
│ ┌ 17:56                    12月14日 周一 ┐ │   思考/说话)  │ │
│ │ 下午好                                │ │  💬 回答气泡  │ │
│ └──────────────────────────────────────┘ └──────────────┘ │
│ ┌ ● 正在回答... ─────────────────────────────────────────┐ │
└────────────────────────────────────────────────────────────┘
```

- 左列：天气卡 + 大时钟卡（问候语随时段变化）；右列：矢量小宠物（`ai_pet.c`，眨眼/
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

- 真环境：`HA_URL` + `HA_TOKEN`（米家、打印机都在 HA 里，只接一个 HA 适配器）、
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
抬头有注明）：

```
┌ X1 Carbon      ┐ ┌ 当前打印 ................. [实时监控] ┐
│ ● 在线  打印中  │ │ [缩略图] benchy_v2.3mf              │
│   打印机图      │ │          42%            剩余 3h 12m │
│ 01P00A1234...  │ │          [============------]       │
│ [局域网 / mqtts]│ │          第 84 / 210 层 / PLA 灰    │
└────────────────┘ ├ 喷头 210°C ┬ 热床 60°C ┬ 腔体 35°C ┤
                   └ 相机 存储 控制 耗材 设置 ───────────┘
```

- 数据目前是静态演示值，还没接打印机；点击已经通了：**控制** → 暂停/继续/取消 +
  速度档（静音/标准/运动/狂暴）会改页面状态；**实时监控**/缩略图 → 打印参数；
  **局域网 / mqtts** → 连接信息（地址/SN/机型/固件）；标题/副标题在后台「插件配置」里改。
- 机型插画位目前是占位图标（KSDIY 的机型 PNG 头文件不在它的公开快照里），
  有图后丢进 `assets/` 用 `lv_image` 替换 `page_printer.c` 里的 `pic` 即可。
- 颜色用的是本项目的主题色（蓝）；要换成 KSDIY 的绿，在 `ui_cfg_init()` 里把
  `accent` 改成 `0x00AE42`、`card_bg` 改成 `0x232323` 就行。

## 字体

默认 lvgl 自带 `SourceHanSansSC` 子集（字形不全）。有 TTF 时（`HOMECTL_FONT`，
或 `/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf`）按屏幕比例渲染任意
中文，拉丁/数字用 montserrat 兜底。量产建议用 `lv_font_conv` 只嵌用到的字。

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
- 真机：把 `hal/screen.c` 换成 DRM/fbdev/SPI 屏驱动，`hal/input.c` 换成触摸驱动，
  `--display none` 就行，UI 不用动。
- 页面图片运行时解码（方便迭代）；真机上建议预转 RGB565 二进制省 CPU 和内存。
- 页面内容、HA/米家/打印机数据接入都还没做（AI 页已接 bridge 演示链路）。
- 毛玻璃是软件渲染：静态界面很省，但拖动大动画时 800x480 会吃满一个核（x86_64 仿真
  数据；真机 ARM 会更慢，必要时把 `UI_DISPLAY_BLUR` / `UI_WIDGET_BLUR` 调小或关掉）。
