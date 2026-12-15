# 小禾 bridge

家里服务器侧的服务：收面板上传的音频/文字 → 转写 → 判断意图（热词规则优先，
DeepSeek tool-calling 兜底）→ 通过 Home Assistant 执行（米家、打印机都在 HA 里）。
纯 Python 标准库，无第三方依赖。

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
- `GET /health` → 状态（mock / ha / llm / asr / location / entities）

链路：`fast_intent()`（打印剩余时间、开/关某设备的灯等，不花 token）→ 匹配不到才走
DeepSeek tool-calling（`ha_control` / `ha_read_state`），执行 `POST /api/services/...`。
**HA 暴露实体**：现在是按 `HA_DOMAINS` 过滤 `/api/states`；要严格对齐 HA Assist 的
“已暴露实体”清单，下一步可以改用 HA 的 WebSocket API `homeassistant/expose_entity/list`。
