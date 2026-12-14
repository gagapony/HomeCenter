# 小禾 bridge

家里服务器侧的服务：收面板上传的音频/文字 → 转写 → 判断意图（热词规则优先，
DeepSeek tool-calling 兜底）→ 通过 Home Assistant 执行（米家、打印机都在 HA 里）。
纯 Python 标准库，无第三方依赖。

```bash
# mock 模式（无 HA / 无 key，用来联调面板 UI）
python3 bridge.py
curl -s localhost:8787/ask -H 'Content-Type: application/json' -d '{"text":"小禾小禾，还有多久打印完"}'

# 真环境
HA_URL=http://homeassistant.local:8123 HA_TOKEN=... \
DEEPSEEK_API_KEY=sk-... python3 bridge.py
```

| 变量 | 说明 |
|------|------|
| `BRIDGE_PORT` | 默认 8787 |
| `BRIDGE_MOCK` | 1 = 不调 HA/DeepSeek，返回固定答案（默认：没配 `HA_URL` 就是 mock） |
| `HA_URL` / `HA_TOKEN` | Home Assistant 地址和长期令牌 |
| `HA_DOMAINS` | 暴露给助手的域，默认 light,switch,fan,cover,climate,humidifier,media_player,lock,sensor,binary_sensor |
| `DEEPSEEK_API_KEY` / `DEEPSEEK_MODEL` | 默认 deepseek-chat |
| `ASR_URL` / `ASR_KEY` / `ASR_MODEL` | OpenAI 兼容的 /audio/transcriptions 端点（如硅基流动 SenseVoice） |

接口：

- `POST /ask` `{"text": "..."}` → `{"reply": "...", "action": {...}|null}`
- `POST /listen` 原始 wav/pcm 音频 → 转写 + 同样的回答
- `GET /health` → 状态

链路：`fast_intent()`（打印剩余时间、开/关某设备的灯等，不花 token）→ 匹配不到才走
DeepSeek tool-calling（`ha_control` / `ha_read_state`），执行 `POST /api/services/...`。
**HA 暴露实体**：现在是按 `HA_DOMAINS` 过滤 `/api/states`；要严格对齐 HA Assist 的
“已暴露实体”清单，下一步可以改用 HA 的 WebSocket API `homeassistant/expose_entity/list`。
