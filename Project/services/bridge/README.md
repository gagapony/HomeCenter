# 小禾 bridge

家里服务器侧的服务：收面板上传的音频/文字 → 转写 → 判断意图（热词规则优先，
DeepSeek tool-calling 兜底）→ 通过 Home Assistant 执行智能家居；另外直连 Bambu
打印机，状态、控制和图片都不经过 HA。

AI 部分仍是纯 Python 标准库。打印机直连额外依赖 `paho-mqtt`（MQTT/TLS）和
`Pillow`（相机缩略图），见 `requirements.txt`；Docker 的 `bridge` 镜像会安装。

```bash
# mock 模式（无 HA / 无 key，用来联调面板 UI）
python3 services/bridge/bridge.py      # 在 Project 目录下运行，读取 config/ai.json
curl -s localhost:8787/weather
curl -s localhost:8787/ask -H 'Content-Type: application/json' -d '{"text":"小禾小禾，还有多久打印完"}'

# 也可以在网页后台 AI 助手插件页填 llm/asr/ha 与提示词，无需环境变量
```

## 配置来源（每次请求热加载）

`config/ai.json`（后台 AI 助手插件页编辑）优先，空值回退到环境变量；默认路径可用 `AI_CONFIG` 覆盖：

```json
{
  "wake_word": "小禾小禾",
  "location": "杭州",
  "mock": true,
  "llm": { "base_url": "https://api.deepseek.com/chat/completions",
           "model": "deepseek-chat", "api_key": "" },
  "asr": { "url": "", "model": "FunAudioLLM/SenseVoiceSmall", "api_key": "" },
  "tts": { "url": "", "model": "tts-1", "voice": "alloy", "api_key": "",
           "format": "wav", "sample_rate": 24000 },
  "ha":  { "url": "", "token": "", "domains": "light,switch,..." }
}
```

提示词：`config/prompts/Agent.md`（小禾人设/规则）与 `config/prompts/User.md`（用户信息），
每次大模型请求都会拼进 system prompt；后台新增的 `.md` 文件同样自动生效。

| 变量 | 说明 |
|------|------|
| `BRIDGE_PORT` | 默认 8787 |
| `AI_CONFIG` | 配置文件路径（默认 `./config/ai.json`） |
| `BRIDGE_MOCK` | 1/0 强制 mock；不设时用 ai.json 的 `mock`，再缺省按有无 key/HA 自动判断 |
| `HA_URL` / `HA_TOKEN` | Home Assistant 地址和长期令牌 |
| `HA_DOMAINS` | 暴露给助手的域 |
| `DEEPSEEK_API_KEY` / `DEEPSEEK_MODEL` / `DEEPSEEK_URL` | 大模型 |
| `ASR_URL` / `ASR_KEY` / `ASR_MODEL` | OpenAI 兼容的 /audio/transcriptions 端点（如硅基流动 SenseVoice） |
| `TTS_URL` / `TTS_KEY` / `TTS_MODEL` / `TTS_VOICE` / `TTS_FORMAT` / `TTS_SAMPLE_RATE` | OpenAI 兼容的 /audio/speech 端点（`wav` 或 `pcm`；`pcm` 会按采样率包成 WAV） |

## 直连 Bambu 打印机

`config/printer.json`（被 `.gitignore` 忽略）保存打印机 LAN 连接：

```bash
cp config/printer.example.json config/printer.json
# 填入 ip / serial / access_code；model 目前用于 P1S/X1/H2 的检查
```

协议：MQTT/TLS `8883`（`bblp` + 访问码 + 状态/控制）、相机 TLS `6000`
（JPEG 帧）、隐式 FTPS `990`（当前 `.3mf` 封面）。命令行模板和协议细节来自
[KSDIY-F101](https://github.com/Kevincoooool/KSDIY-F101)。

**打印机必须开启 LAN Only + Developer Mode。** 当前固件会对第三方 LAN 的
`print.*` 命令校验签名；未开启开发者模式时暂停/移动/温度等命令会被打印机拒绝
（`err_code 84033543`），而状态、相机、封面和 `system` 灯光仍可用。开启步骤见
[Bambu Lab 官方说明](https://wiki.bambulab.com/en/knowledge-sharing/enable-developer-mode)。
开启开发者模式会断开 Bambu Cloud/远程访问，这是该固件的限制。

接口：

- `GET /printer/state` → 状态快照（在线、进度、层数、温度、风扇、速度、灯、
  AMS 温度/耗材、暂停/移动等能力、最近一条命令结果、是否需要开发者模式）
- `GET /printer/camera?width=320&height=180` → 相机 JPEG 帧；后台从 6000 持续读取，
  有面板请求时才转发，按请求尺寸缩放（Pillow）
- `GET /printer/cover` → 当前任务 3MF 里的 `Metadata/plate_N.png` 3D 预览；
  后台通过 FTPS 查找/下载并缓存
- `POST /printer/command`：`pause` / `resume` / `stop` / `speed` / `light` /
  `temp`（`target`: `nozzle`|`bed`）/ `fan`（`id`: 1..3）/ `move`（X/Y/Z、0.01..10mm）/
  `home` / `extrude` / `calibrate`

`GET /health` 的 `printer` 字段显示配置/连接/相机/封面状态。`config/printer.json`
和访问码不会进日志或面板配置。

## 依赖

```bash
python3 -m pip install -r services/bridge/requirements.txt
```

`paho-mqtt` 缺失时直连打印机会在 `/health.printer.error` 里报错，其余 bridge
功能（AI/HA）仍可运行。

## 单元测试

```bash
python3 services/bridge/test_bridge.py
```

接口：

- `POST /ask` `{"text": "..."}` → `{"reply": "...", "action": {...}|null}`
- `POST /listen` 原始 wav 音频 → `{"text": "...", "reply": "...", "action": ...}`；
  mock 模式返回轮换的示例转写文本
- `POST /tts` `{"text": "..."}` → `audio/wav`（16-bit mono；`mock` 或无 `tts.url` 时返回
  按文本长度生成的提示音 WAV）。兼容 OpenAI 风格（`input`）与 DeepSeek 风格（`text`）字段，
  自动修正流式 WAV 的 `0xffffffff` 长度头
- `GET /weather` → `{"ok":true,"desc":"晴","temp":"24°C","place":"杭州 / 东南风 2 级",
  "tomorrow":"明天 26° / 17°","humidity":"湿度 48%"}`（真实模式用 Open-Meteo 地理编码 +
  预报，按 location 缓存 10 分钟，网络失败回退示例数据）
- `GET /health` → 状态（mock / ha / llm / asr / location / entities / printer）
- `GET /ha/states` → 当前白名单域的实体快照；灯光额外带
  `supports_brightness` / `supports_color_temp` / `brightness` /
  `color_temp_kelvin` / `min_color_temp_kelvin` / `max_color_temp_kelvin`；
  `?force=1` 跳过 10 秒缓存
- `POST /ha/execute` `{"entity_id":"light.xxx","action":"on|off|toggle|set_brightness|set_color_temp|set_temperature","value":...}`
  → 通过 Home Assistant 服务控制设备（面板卡片使用同一接口）。`set_brightness`
  写 `brightness_pct`，`set_color_temp` 写 `color_temp_kelvin`
- `GET /ha/image?entity_id=camera.xxx&width=320&height=180` → HA 摄像头静帧；
  把 `camera.` 换成 `image.` 则读取封面/图片实体（面板的相机和 3D 预览用这个代理）

链路：`fast_intent()`（打印剩余时间、开/关某设备的灯等，不花 token）→ 匹配不到才走
DeepSeek tool-calling（`ha_control` / `ha_read_state`），执行 `POST /api/services/...`。
**HA 暴露实体**：现在是按 `HA_DOMAINS` 过滤 `/api/states`；要严格对齐 HA Assist 的
“已暴露实体”清单，下一步可以改用 HA 的 WebSocket API `homeassistant/expose_entity/list`。
