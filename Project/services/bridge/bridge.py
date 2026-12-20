#!/usr/bin/env python3
"""小禾 bridge: the home-server side of the AI page.

The panel only detects the wake word and uploads audio; this service does
transcription, understands what to do (fast rules first, DeepSeek tool-calling
second) and executes smart-home actions through Home Assistant. Printer state,
camera, preview and direct controls use paho-mqtt + Pillow when configured.

  POST /ask     {"text": "..."}                -> {"reply": "...", "action": {...}}
  POST /listen  (audio/wav bytes)              -> {"text": "...", "reply": "...", "action": ...}
  POST /tts     {"text": "..."}                -> audio/wav (TTS speech for the reply)
  GET  /weather                                -> weather card fields for config location
  GET  /health                                 -> {"ok": true, "mock": ..., "entities": n}

Settings come from config/ai.json (edited in the web admin; hot-reloaded per
request) with env vars as fallback. Prompts live in config/prompts/Agent.md
(agent rules) and config/prompts/User.md (user profile).
env: BRIDGE_PORT, AI_CONFIG, BRIDGE_MOCK, HA_URL, HA_TOKEN, DEEPSEEK_API_KEY,
     DEEPSEEK_MODEL, DEEPSEEK_URL, ASR_URL, ASR_KEY, ASR_MODEL, TTS_URL, TTS_KEY,
     TTS_MODEL, TTS_VOICE, TTS_FORMAT, TTS_SAMPLE_RATE, HA_DOMAINS
"""
import io
import json
import math
import os
import re
import struct
import sys
import time
import threading
import wave
import urllib.error
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

try:
    from printer import PrinterService
except Exception:  # noqa: BLE001 - optional direct printer integration
    PrinterService = None

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
PRINTER = None


def _default_config_path():
    env = os.environ.get("AI_CONFIG")
    if env:
        return env
    cwd_cfg = os.path.join(os.getcwd(), "config", "ai.json")
    if os.path.exists(cwd_cfg):
        return cwd_cfg
    return os.path.normpath(os.path.join(BASE_DIR, "..", "..", "config", "ai.json"))


CONFIG_PATH = _default_config_path()
PROMPT_DIR = os.path.join(os.path.dirname(os.path.abspath(CONFIG_PATH)), "prompts")

# Defaults from env; reload_settings() overlays config/ai.json on top of them.
PORT = int(os.environ.get("BRIDGE_PORT", "8787"))
MOCK = os.environ.get("BRIDGE_MOCK", "1" if not os.environ.get("HA_URL") else "0") not in ("0", "", "false")
HA_URL = os.environ.get("HA_URL", "").rstrip("/")
HA_TOKEN = os.environ.get("HA_TOKEN", "")
DS_KEY = os.environ.get("DEEPSEEK_API_KEY", "")
DS_MODEL = os.environ.get("DEEPSEEK_MODEL", "deepseek-chat")
DS_URL = os.environ.get("DEEPSEEK_URL", "https://api.deepseek.com/chat/completions")
ASR_URL = os.environ.get("ASR_URL", "")
ASR_KEY = os.environ.get("ASR_KEY", "")
ASR_MODEL = os.environ.get("ASR_MODEL", "FunAudioLLM/SenseVoiceSmall")
TTS_URL = os.environ.get("TTS_URL", "")
TTS_KEY = os.environ.get("TTS_KEY", "")
TTS_MODEL = os.environ.get("TTS_MODEL", "tts-1")
TTS_VOICE = os.environ.get("TTS_VOICE", "alloy")
TTS_FORMAT = os.environ.get("TTS_FORMAT", "wav")
TTS_SAMPLE_RATE = int(os.environ.get("TTS_SAMPLE_RATE", "24000") or 24000)
HA_DOMAINS = os.environ.get(
    "HA_DOMAINS", "light,switch,fan,cover,climate,humidifier,media_player,lock,sensor,binary_sensor"
).split(",")
LOCATION = "杭州"

DEFAULT_AGENT_MD = (
    "你是家里的语音助手「小禾」，回答简短自然，控制在 30 字以内。\n"
    "需要控制设备或查询状态时必须调用工具，不要编造设备状态。"
)
_cfg_sig = object()


def reload_settings(force=False):
    """Read config/ai.json (edited by the web admin) and apply it over env defaults."""
    global MOCK, HA_URL, HA_TOKEN, DS_KEY, DS_MODEL, DS_URL
    global ASR_URL, ASR_KEY, ASR_MODEL, HA_DOMAINS, LOCATION, _cfg_sig
    global TTS_URL, TTS_KEY, TTS_MODEL, TTS_VOICE, TTS_FORMAT, TTS_SAMPLE_RATE
    try:
        sig = os.stat(CONFIG_PATH).st_mtime_ns
    except OSError:
        sig = None
    if not force and sig == _cfg_sig:
        return
    _cfg_sig = sig
    try:
        with open(CONFIG_PATH, encoding="utf-8") as f:
            cfg = json.load(f)
        if not isinstance(cfg, dict):
            cfg = {}
    except Exception:  # noqa: BLE001 - missing/broken file falls back to env
        cfg = {}

    def pick(path, envname, default=""):
        node = cfg
        for k in path.split("."):
            node = node.get(k) if isinstance(node, dict) else None
        if isinstance(node, str) and node:
            return node
        v = os.environ.get(envname)
        if v not in (None, ""):
            return v
        return default

    HA_URL = pick("ha.url", "HA_URL").rstrip("/")
    HA_TOKEN = pick("ha.token", "HA_TOKEN")
    DS_KEY = pick("llm.api_key", "DEEPSEEK_API_KEY")
    DS_MODEL = pick("llm.model", "DEEPSEEK_MODEL", "deepseek-chat")
    DS_URL = pick("llm.base_url", "DEEPSEEK_URL", "https://api.deepseek.com/chat/completions")
    ASR_URL = pick("asr.url", "ASR_URL")
    ASR_KEY = pick("asr.api_key", "ASR_KEY")
    ASR_MODEL = pick("asr.model", "ASR_MODEL", "FunAudioLLM/SenseVoiceSmall")
    TTS_URL = pick("tts.url", "TTS_URL")
    TTS_KEY = pick("tts.api_key", "TTS_KEY")
    TTS_MODEL = pick("tts.model", "TTS_MODEL", "tts-1")
    TTS_VOICE = pick("tts.voice", "TTS_VOICE", "alloy")
    TTS_FORMAT = pick("tts.format", "TTS_FORMAT", "wav")
    sr = cfg.get("tts", {}).get("sample_rate") if isinstance(cfg.get("tts"), dict) else None
    try:
        TTS_SAMPLE_RATE = int(sr) if sr not in (None, "") else int(os.environ.get("TTS_SAMPLE_RATE") or 24000)
    except (TypeError, ValueError):
        TTS_SAMPLE_RATE = 24000
    domains = pick(
        "ha.domains",
        "HA_DOMAINS",
        "light,switch,fan,cover,climate,humidifier,media_player,lock,sensor,binary_sensor",
    )
    HA_DOMAINS = [d.strip() for d in domains.split(",") if d.strip()]
    LOCATION = pick("location", "BRIDGE_LOCATION", "杭州")
    env_mock = os.environ.get("BRIDGE_MOCK", "").lower()
    if env_mock in ("1", "true", "yes"):
        MOCK = True
    elif env_mock in ("0", "false", "no"):
        MOCK = False
    elif isinstance(cfg.get("mock"), bool):
        MOCK = cfg["mock"]
    else:
        MOCK = not (DS_KEY or HA_URL)


def load_prompt(name, default=""):
    """Read a prompt markdown file from config/prompts/."""
    try:
        with open(os.path.join(PROMPT_DIR, name), encoding="utf-8") as f:
            text = f.read().strip()
        return text or default
    except OSError:
        return default


WAKE = re.compile(r"^(小禾小禾|小禾|你好小禾)[,，\s]*")

# ---------------------------------------------------------------- home assistant


def ha_call(path, method="GET", payload=None, timeout=6):
    if not HA_URL:
        raise RuntimeError("HA_URL not configured")
    data = json.dumps(payload).encode() if payload is not None else None
    req = urllib.request.Request(HA_URL + path, data=data, method=method)
    req.add_header("Authorization", f"Bearer {HA_TOKEN}")
    req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        body = r.read().decode("utf-8", "replace")
    return json.loads(body) if body else None


def ha_binary(path, timeout=15):
    """Fetch an image/camera frame from Home Assistant without JSON decoding."""
    if not HA_URL:
        raise RuntimeError("HA_URL not configured")
    req = urllib.request.Request(HA_URL + path)
    req.add_header("Authorization", f"Bearer {HA_TOKEN}")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read(), r.headers.get("Content-Type", "application/octet-stream")


_cache = {"at": 0.0, "items": []}


def ha_entities(force=False):
    """Flattened state list with the light attributes the panel needs."""
    if not HA_URL:
        return []
    if not force and time.time() - _cache["at"] < 10 and _cache["items"]:
        return _cache["items"]
    out = []
    try:
        states = ha_call("/api/states") or []
    except Exception as e:  # noqa: BLE001 - reported to the panel as "unavailable"
        log(f"ha states failed: {e}")
        return _cache["items"]
    for st in states:
        eid = st.get("entity_id", "")
        domain = eid.split(".")[0]
        if domain not in HA_DOMAINS:
            continue
        attrs = st.get("attributes", {})
        item = {
            "entity_id": eid,
            "domain": domain,
            "name": attrs.get("friendly_name") or eid,
            "state": st.get("state", ""),
            "unit": attrs.get("unit_of_measurement", ""),
        }
        if domain == "light":
            modes = attrs.get("supported_color_modes") or []
            if isinstance(modes, str):
                modes = [modes]
            brightness = attrs.get("brightness")
            brightness = int(round(brightness)) if isinstance(brightness, (int, float)) else -1
            kelvin = attrs.get("color_temp_kelvin")
            if kelvin is None and isinstance(attrs.get("color_temp"), (int, float)):
                kelvin = 1000000.0 / attrs["color_temp"]
            kelvin = int(round(kelvin)) if isinstance(kelvin, (int, float)) and kelvin > 0 else -1
            min_k = attrs.get("min_color_temp_kelvin")
            max_k = attrs.get("max_color_temp_kelvin")
            if not isinstance(min_k, (int, float)) and isinstance(attrs.get("max_mireds"), (int, float)):
                min_k = 1000000.0 / attrs["max_mireds"]
            if not isinstance(max_k, (int, float)) and isinstance(attrs.get("min_mireds"), (int, float)):
                max_k = 1000000.0 / attrs["min_mireds"]
            min_k = int(round(min_k)) if isinstance(min_k, (int, float)) else 2700
            max_k = int(round(max_k)) if isinstance(max_k, (int, float)) else 6500
            if max_k <= min_k:
                min_k, max_k = 2700, 6500
            supports_ct = "color_temp" in modes or kelvin > 0
            supports_brightness = any(m != "onoff" for m in modes) or brightness >= 0
            item.update(
                {
                    "supports_brightness": bool(supports_brightness),
                    "supports_color_temp": bool(supports_ct),
                    "brightness": brightness,
                    "color_temp_kelvin": kelvin,
                    "min_color_temp_kelvin": min_k,
                    "max_color_temp_kelvin": max_k,
                }
            )
        out.append(item)
    _cache.update(at=time.time(), items=out)
    return out


def ha_exec(entity_id, action, value=None):
    """on/off/toggle/set_value/set_temperature -> HA service call."""
    domain = entity_id.split(".")[0]
    data = {"entity_id": entity_id}
    if action == "on":
        service = {"cover": "open_cover", "lock": "unlock"}.get(domain, "turn_on")
    elif action == "off":
        service = {"cover": "close_cover", "lock": "lock"}.get(domain, "turn_off")
    elif action == "toggle":
        service = "toggle"
    elif action == "set_temperature":
        service = "set_temperature"
        data["temperature"] = value
    elif action == "set_brightness":
        service = "turn_on"
        try:
            pct = float(value)
        except (TypeError, ValueError):
            return {"ok": False, "error": "brightness value required"}
        data["brightness_pct"] = max(0.0, min(100.0, pct))
    elif action == "set_color_temp":
        service = "turn_on"
        try:
            kelvin = float(value)
        except (TypeError, ValueError):
            return {"ok": False, "error": "color temperature value required"}
        data["color_temp_kelvin"] = kelvin
    else:
        return {"ok": False, "error": f"unknown action {action}"}
    try:
        ha_call(f"/api/services/{domain}/{service}", "POST", data)
        return {"ok": True, "entity_id": entity_id, "service": f"{domain}.{service}"}
    except Exception as e:  # noqa: BLE001
        return {"ok": False, "error": str(e)}


# ---------------------------------------------------------------- fast rules


def _tokens(text):
    text = re.sub(r"[的个一下]", "", text)
    return [c for c in text if c.strip()]


def _match_entity(target):
    """Best entity for a Chinese target phrase like '客厅的灯' / '打印机的灯'."""
    toks = _tokens(target)
    if not toks:
        return None
    best, best_score = None, 0.0
    for e in ha_entities():
        if e["domain"] in ("sensor", "binary_sensor"):
            continue
        hay = e["name"] + " " + e["entity_id"]
        hit = sum(1 for t in set(toks) if t in hay)
        score = hit / len(set(toks))
        if score > best_score:
            best, best_score = e, score
    return best if best_score >= 0.6 else None


ON = ("打开", "开启", "开一下", "开")
OFF = ("关掉", "关闭", "关一下", "关")
VERBS = sorted(ON + OFF, key=len, reverse=True)
VERB_RE = "|".join(VERBS)


def _printer_direct_state():
    if PRINTER is None or not PRINTER.configured():
        return None
    try:
        return PRINTER.state()
    except Exception:  # noqa: BLE001
        return None


def _printer_direct_command(action, **values):
    res = PRINTER.command({"action": action, **values})
    return res.get("ok"), str(res.get("error", ""))


def fast_intent(text):
    """Common commands handled without an LLM round trip. Returns (reply, action)."""
    t = WAKE.sub("", text).strip()
    direct = _printer_direct_state()
    if direct is not None and "打印" in t:
        if "暂停" in t and "打印" in t:
            ok, err = _printer_direct_command("pause")
            return ("已暂停打印。" if ok else f"打印机没有暂停：{err}"), {
                "printer": "pause"} if ok else None
        if any(k in t for k in ("继续打印", "恢复打印")):
            ok, err = _printer_direct_command("resume")
            return ("已继续打印。" if ok else f"打印机没有继续：{err}"), {
                "printer": "resume"} if ok else None
        if any(k in t for k in ("停止打印", "取消打印")):
            ok, err = _printer_direct_command("stop")
            return ("已停止打印。" if ok else f"打印机没有停止：{err}"), {
                "printer": "stop"} if ok else None
    if direct is not None and "打印机" in t and "灯" in t and any(v in t for v in ON + OFF):
        on = any(v in t for v in ON)
        ok, err = _printer_direct_command("light", value=on)
        if ok:
            return ("已打开打印机的灯。" if on else "已关掉打印机的灯。"), {
                "printer": "light", "on": on}
        return f"打印机没有执行灯光指令：{err}", None
    if direct is not None and "打印" in t and any(k in t for k in ("多久", "还剩", "还要", "进度", "几%")):
        if not direct.get("online") or not direct.get("has_data"):
            return "打印机目前不在线。", None
        parts = []
        if direct.get("progress") is not None:
            parts.append(f"已完成 {direct.get('progress', 0)}%")
        remaining = direct.get("remaining", -1)
        if remaining is not None and remaining >= 0:
            if remaining >= 60:
                parts.append(f"还剩 {remaining // 60} 小时 {remaining % 60} 分钟")
            else:
                parts.append(f"还剩 {remaining} 分钟")
        return "，".join(parts) + "。" if parts else "打印机状态还没同步。", None
    if MOCK and not HA_URL:
        if ("打印" in t) and any(k in t for k in ("多久", "还剩", "还要", "进度")):
            return "还有 3 小时 12 分钟，已完成 42%。", None
        if "打印机" in t and "灯" in t and any(v in t for v in OFF):
            return "已关掉打印机的灯。", {"entity": "switch.printer_light", "action": "off"}
        if "客厅" in t and any(v in t for v in OFF):
            return "已关闭客厅灯。", {"entity": "light.living_room", "action": "off"}
        if any(v in t for v in OFF) and "灯" in t:
            return "已关闭灯。", {"entity": "light.demo", "action": "off"}
        return None

    # "还有多久打印完" / "打印还要多久" -> read a printer sensor
    if "打印" in t and any(k in t for k in ("多久", "还剩", "还要", "进度", "几%")):
        cands = [
            e
            for e in ha_entities()
            if e["domain"] == "sensor" and ("打印" in e["name"] or "print" in e["entity_id"])
        ]
        rem = [e for e in cands if any(k in e["name"] + e["entity_id"] for k in ("剩余", "remain", "end"))]
        prog = [e for e in cands if any(k in e["name"].lower() + e["entity_id"] for k in ("进度", "progress", "percent", "%"))]
        if rem or prog:
            parts = []
            if prog:
                parts.append(f"已完成 {prog[0]['state']}{prog[0]['unit']}")
            if rem:
                parts.append(f"还剩 {rem[0]['state']}{rem[0]['unit']}")
            return "，".join(parts) + "。", None

    # on / off: verb first ("帮我关掉客厅的灯") or target first ("把客厅灯关掉")
    m = re.search(rf"(?:帮我|请)?({VERB_RE})(.+)$", t) or re.search(
        rf"(?:帮我把|把)?(.+?)({VERB_RE})$", t
    )
    if m:
        if m.group(1) in OFF:
            verb, target = "off", m.group(2)
        elif m.group(2) in OFF:
            verb, target = "off", m.group(1)
        elif m.group(2) in ON:
            verb, target = "on", m.group(1)
        else:
            verb, target = "on", m.group(2)
        ent = _match_entity(target)
        if ent:
            res = ha_exec(ent["entity_id"], verb)
            if res.get("ok"):
                name = ent["name"]
                return (f"已{'关闭' if verb == 'off' else '打开'}{name}。",
                        {"entity": ent["entity_id"], "action": verb})
    return None


# ---------------------------------------------------------------- deepseek


def ds_chat(messages, tools=None):
    payload = {"model": DS_MODEL, "messages": messages, "temperature": 0.2}
    if tools:
        payload["tools"] = tools
        payload["tool_choice"] = "auto"
    req = urllib.request.Request(DS_URL, data=json.dumps(payload).encode(), method="POST")
    req.add_header("Authorization", f"Bearer {DS_KEY}")
    req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=25) as r:
        return json.loads(r.read().decode())


def llm_tools():
    return [
        {
            "type": "function",
            "function": {
                "name": "ha_control",
                "description": "控制 Home Assistant 里的设备（灯/开关/风扇/空调/窗帘等）",
                "parameters": {
                    "type": "object",
                    "properties": {
                        "entity_id": {"type": "string", "description": "来自实体列表的 entity_id"},
                        "action": {
                            "type": "string",
                            "enum": ["on", "off", "toggle", "set_brightness", "set_temperature",
                                     "set_color_temp"],
                        },
                        "value": {"type": "number", "description": "亮度百分比、目标温度或色温开尔文"},
                    },
                    "required": ["entity_id", "action"],
                },
            },
        },
        {
            "type": "function",
            "function": {
                "name": "ha_read_state",
                "description": "读取一个实体的当前状态（如打印剩余时间）",
                "parameters": {
                    "type": "object",
                    "properties": {"entity_id": {"type": "string"}},
                    "required": ["entity_id"],
                },
            },
        },
    ]


def llm_ask(text):
    ents = ha_entities()
    lines = [f"{e['entity_id']} | {e['name']} | {e['state']}{e['unit']}" for e in ents[:120]]
    system = load_prompt("Agent.md", DEFAULT_AGENT_MD)
    user_profile = load_prompt("User.md")
    if user_profile:
        system += "\n\n# 用户信息\n" + user_profile
    system += (
        "\n\n# 工具与实体\n"
        "回答简短自然，控制在 30 字以内。需要控制设备或查询状态时必须调用工具，"
        "不要编造设备状态；entity_id 只能从下面的列表里选。\n"
        "实体列表（entity_id | 名称 | 当前值）:\n" + "\n".join(lines)
    )
    messages = [{"role": "system", "content": system}, {"role": "user", "content": text}]
    action = None
    for _ in range(4):
        resp = ds_chat(messages, llm_tools())
        msg = resp["choices"][0]["message"]
        calls = msg.get("tool_calls") or []
        if not calls:
            return msg.get("content", "").strip() or "好的。", action
        messages.append(msg)
        for c in calls:
            fn = c["function"]["name"]
            args = json.loads(c["function"].get("arguments") or "{}")
            if fn == "ha_control":
                res = ha_exec(args.get("entity_id", ""), args.get("action", ""), args.get("value"))
                action = res
            else:
                eid = args.get("entity_id", "")
                res = {"state": next((e["state"] for e in ents if e["entity_id"] == eid), "unknown")}
            messages.append(
                {"role": "tool", "tool_call_id": c["id"], "content": json.dumps(res, ensure_ascii=False)}
            )
    return "好的。", action


def answer(text):
    text = (text or "").strip()
    if not text:
        return "我没听清，再说一遍？", None
    fast = fast_intent(text)
    if fast:
        return fast
    if MOCK or not DS_KEY:
        return f"（mock）收到：{WAKE.sub('', text)}", None
    try:
        return llm_ask(WAKE.sub("", text))
    except Exception as e:  # noqa: BLE001
        log(f"llm failed: {e}")
        return "大脑开小差了，稍后再试。", None


# ---------------------------------------------------------------- weather

WEATHER_CODES = {
    0: "晴", 1: "晴", 2: "多云", 3: "阴", 45: "雾", 48: "雾",
    51: "小雨", 53: "小雨", 55: "小雨", 56: "冻雨", 57: "冻雨",
    61: "小雨", 63: "中雨", 65: "大雨", 66: "冻雨", 67: "冻雨",
    71: "小雪", 73: "中雪", 75: "大雪", 77: "雪", 80: "阵雨", 81: "阵雨", 82: "暴雨",
    85: "阵雪", 86: "阵雪", 95: "雷阵雨", 96: "雷阵雨", 99: "雷阵雨",
}
_WIND_DIRS = ["北", "东北", "东", "东南", "南", "西南", "西", "西北"]
_weather_cache = {"key": None, "at": 0.0, "data": None}


def _wind_level(kmh):
    for limit, level in ((1, 0), (5, 1), (11, 2), (19, 3), (28, 4), (38, 5), (49, 6), (61, 7)):
        if kmh < limit:
            return level
    return 8


def _mock_weather(location):
    return {
        "ok": True,
        "desc": "晴",
        "temp": "24°C",
        "place": f"{location} / 东南风 2 级",
        "tomorrow": "明天 26° / 17°",
        "humidity": "湿度 48%",
    }


def _fetch_weather(location):
    q = urllib.parse.urlencode({"name": location, "count": 1, "language": "zh", "format": "json"})
    with urllib.request.urlopen(
        "https://geocoding-api.open-meteo.com/v1/search?" + q, timeout=6
    ) as r:
        geo = json.loads(r.read().decode())
    results = geo.get("results") or []
    if not results:
        raise RuntimeError(f"unknown location: {location}")
    g = results[0]
    u = urllib.parse.urlencode(
        {
            "latitude": g["latitude"],
            "longitude": g["longitude"],
            "current": "temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m",
            "daily": "temperature_2m_max,temperature_2m_min",
            "timezone": "auto",
            "forecast_days": 2,
        }
    )
    with urllib.request.urlopen("https://api.open-meteo.com/v1/forecast?" + u, timeout=6) as r:
        data = json.loads(r.read().decode())
    cur = data.get("current") or {}
    daily = data.get("daily") or {}
    code = int(cur.get("weather_code", 0) or 0)
    desc = WEATHER_CODES.get(code) or WEATHER_CODES.get(code - code % 10, "多云")
    temp = round(float(cur.get("temperature_2m", 0) or 0))
    humi = round(float(cur.get("relative_humidity_2m", 0) or 0))
    ws = float(cur.get("wind_speed_10m", 0) or 0)
    wd = float(cur.get("wind_direction_10m", 0) or 0) % 360
    direction = _WIND_DIRS[int((wd + 22.5) // 45) % 8]
    hi = daily.get("temperature_2m_max") or []
    lo = daily.get("temperature_2m_min") or []
    tomorrow = "明天 --° / --°"
    if len(hi) > 1 and len(lo) > 1:
        tomorrow = f"明天 {round(float(hi[1]))}° / {round(float(lo[1]))}°"
    return {
        "ok": True,
        "desc": desc,
        "temp": f"{temp}°C",
        "place": f"{location} / {direction}风 {_wind_level(ws)} 级",
        "tomorrow": tomorrow,
        "humidity": f"湿度 {humi}%",
    }


def get_weather():
    """Weather for the configured address; mock (or fallback) when offline."""
    loc = (LOCATION or "").strip()
    if not loc:
        return {"ok": False, "error": "location not configured"}
    if MOCK:
        return _mock_weather(loc)
    cached = _weather_cache
    if cached["key"] == loc and time.time() - cached["at"] < 600:
        return cached["data"]
    try:
        data = _fetch_weather(loc)
    except Exception as e:  # noqa: BLE001 - keep the card alive on network errors
        log(f"weather failed: {e}")
        data = _mock_weather(loc)
    _weather_cache.update(key=loc, at=time.time(), data=data)
    return data


# ---------------------------------------------------------------- tts


def mock_tts_wav(text):
    """Short blip WAV whose length scales with the reply (for mock/offline UI)."""
    rate = 16000
    dur = min(max(0.4, len(text or "") * 0.075), 8.0)
    n = int(rate * dur)
    frames = bytearray()
    for i in range(n):
        if (i // 800) % 2 == 0:
            frames += struct.pack("<h", int(6000 * math.sin(2 * math.pi * 440 * i / rate)))
        else:
            frames += struct.pack("<h", 0)
    bio = io.BytesIO()
    with wave.open(bio, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(frames))
    return bio.getvalue()


def normalize_wav(data):
    """Fix streaming WAV headers (DeepSeek/TTS gateways use 0xffffffff sizes)."""
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        return data
    buf = bytearray(data)
    struct.pack_into("<I", buf, 4, len(buf) - 8)
    pos = 12
    while pos + 8 <= len(buf):
        cid = bytes(buf[pos:pos + 4])
        size = struct.unpack_from("<I", buf, pos + 4)[0]
        if cid == b"data":
            struct.pack_into("<I", buf, pos + 4, len(buf) - (pos + 8))
            break
        if size == 0xFFFFFFFF or size > len(buf) - pos - 8:
            size = len(buf) - pos - 8
            struct.pack_into("<I", buf, pos + 4, size)
        pos += 8 + size + (size & 1)
    return bytes(buf)


def _tts_post(payload):
    req = urllib.request.Request(TTS_URL, data=json.dumps(payload).encode(), method="POST")
    if TTS_KEY:
        req.add_header("Authorization", f"Bearer {TTS_KEY}")
    req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=30) as r:
        return r.read()


def synthesize(text):
    """Text -> mono s16le WAV bytes. Empty tts.url (or mock) returns a blip WAV."""
    text = (text or "").strip()
    if not text:
        raise ValueError("empty text")
    if MOCK or not TTS_URL:
        return mock_tts_wav(text)
    payload = {
        "model": TTS_MODEL,
        "voice": TTS_VOICE,
        "input": text,
        "response_format": TTS_FORMAT,
    }
    try:
        audio = _tts_post(payload)
    except urllib.error.HTTPError as e:
        msg = e.read().decode("utf-8", "replace")
        # Some OpenAI-style gateways (e.g. DeepSeek /v1/tools/tts) want "text"
        if e.code == 400 and "`text`" in msg:
            payload.pop("input", None)
            payload["text"] = text
            audio = _tts_post(payload)
        else:
            raise RuntimeError(f"TTS HTTP {e.code}: {msg[:200]}") from None
    if not audio:
        raise RuntimeError("TTS returned empty audio")
    if audio[:4] == b"RIFF":
        return normalize_wav(audio)
    # raw PCM from OpenAI-style response_format=pcm -> wrap as mono s16le WAV
    bio = io.BytesIO()
    with wave.open(bio, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(TTS_SAMPLE_RATE)
        w.writeframes(audio)
    return bio.getvalue()


# ---------------------------------------------------------------- asr


MOCK_UTTERANCES = [
    "小禾小禾，还有多久打印完",
    "小禾小禾，帮我关掉客厅的灯",
    "小禾小禾，关掉打印机的灯",
]
_utt_lock = threading.Lock()
_utt_i = 0


def mock_transcript():
    """Rotating canned transcripts so the voice flow works without ASR."""
    global _utt_i
    with _utt_lock:
        text = MOCK_UTTERANCES[_utt_i % len(MOCK_UTTERANCES)]
        _utt_i += 1
    return text


def transcribe(audio, content_type="audio/wav"):
    if not ASR_URL:
        raise RuntimeError("ASR_URL not configured")
    boundary = "----homectlbridge"
    body = (
        f"--{boundary}\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n{ASR_MODEL}\r\n"
        f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"a.wav\"\r\n"
        f"Content-Type: {content_type}\r\n\r\n"
    ).encode() + audio + f"\r\n--{boundary}--\r\n".encode()
    req = urllib.request.Request(ASR_URL, data=body, method="POST")
    if ASR_KEY:
        req.add_header("Authorization", f"Bearer {ASR_KEY}")
    req.add_header("Content-Type", f"multipart/form-data; boundary={boundary}")
    with urllib.request.urlopen(req, timeout=30) as r:
        out = json.loads(r.read().decode())
    return out.get("text", "")


# ---------------------------------------------------------------- http


def log(*a):
    print("[bridge]", *a, flush=True)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):  # quieter than the default
        log(self.address_string(), fmt % args)

    def _json(self, code, obj):
        self._raw(code, json.dumps(obj, ensure_ascii=False).encode(), "application/json; charset=utf-8")

    def _raw(self, code, body, ctype):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        reload_settings()
        request = urllib.parse.urlsplit(self.path)
        if request.path == "/health":
            self._json(200, {"ok": True, "mock": MOCK, "ha": bool(HA_URL), "llm": bool(DS_KEY),
                             "asr": bool(ASR_URL), "tts": bool(TTS_URL), "location": LOCATION,
                             "entities": len(ha_entities()) if HA_URL else 0,
                             "printer": PRINTER.health() if PRINTER else {"configured": False,
                                                                          "online": False}})
        elif request.path == "/weather":
            self._json(200, get_weather())
        elif request.path == "/ha/states":
            query = urllib.parse.parse_qs(request.query)
            force = query.get("force", ["0"])[0].lower() in ("1", "true", "yes")
            self._json(200, {"ok": True, "entities": ha_entities(force=force)})
        elif request.path == "/printer/state":
            self._json(200, PRINTER.state() if PRINTER else
                       {"ok": False, "configured": False, "online": False,
                        "error": "printer service not available"})
        elif request.path == "/printer/camera":
            query = urllib.parse.parse_qs(request.query)
            try:
                width = int(query.get("width", ["0"])[0])
                height = int(query.get("height", ["0"])[0])
            except ValueError:
                width = height = 0
            body = PRINTER.camera(width, height) if PRINTER else None
            if body:
                self._raw(200, body, "image/jpeg")
            else:
                self._json(503, {"error": "printer camera unavailable"})
        elif request.path == "/printer/cover":
            body = PRINTER.cover() if PRINTER else None
            if body:
                self._raw(200, body, "image/png")
            else:
                self._json(503, {"error": "printer cover unavailable"})
        elif request.path == "/ha/image":
            query = urllib.parse.parse_qs(request.query)
            entity_id = query.get("entity_id", [""])[0]
            domain = entity_id.split(".", 1)[0]
            if domain not in ("camera", "image"):
                self._json(400, {"error": "camera. or image. entity_id required"})
                return
            proxy = "camera_proxy" if domain == "camera" else "image_proxy"
            path = "/api/" + proxy + "/" + urllib.parse.quote(entity_id)
            if domain == "camera":
                try:
                    width = int(query.get("width", ["0"])[0])
                    height = int(query.get("height", ["0"])[0])
                except ValueError:
                    width = height = 0
                if width > 0 and height > 0:
                    path += "?" + urllib.parse.urlencode({"width": width, "height": height})
            try:
                body, ctype = ha_binary(path)
            except Exception as e:  # noqa: BLE001
                log(f"ha image failed: {e}")
                self._json(502, {"error": str(e)})
                return
            self._raw(200, body, ctype)
        else:
            self._json(404, {"error": "not found"})

    def do_POST(self):
        reload_settings()
        request = urllib.parse.urlsplit(self.path)
        n = int(self.headers.get("Content-Length", "0") or 0)
        raw = self.rfile.read(n) if n else b""
        try:
            if request.path == "/ask":
                text = json.loads(raw.decode("utf-8") or "{}").get("text", "")
                reply, action = answer(text)
                self._json(200, {"reply": reply, "action": action})
            elif request.path == "/listen":
                if MOCK:
                    text = mock_transcript()
                elif ASR_URL:
                    text = transcribe(raw, self.headers.get("Content-Type", "audio/wav"))
                else:
                    raise RuntimeError("ASR not configured (set asr.url in the admin or enable mock)")
                reply, action = answer(text)
                self._json(200, {"text": text, "reply": reply, "action": action})
            elif request.path == "/tts":
                text = json.loads(raw.decode("utf-8") or "{}").get("text", "")
                self._raw(200, synthesize(text), "audio/wav")
            elif request.path == "/ha/execute":
                data = json.loads(raw.decode("utf-8") or "{}")
                entity_id = str(data.get("entity_id", ""))
                action = str(data.get("action", ""))
                if "." not in entity_id:
                    self._json(400, {"ok": False, "error": "entity_id required"})
                else:
                    result = ha_exec(entity_id, action, data.get("value"))
                    self._json(200 if result.get("ok") else 400, result)
            elif request.path == "/printer/command":
                data = json.loads(raw.decode("utf-8") or "{}")
                result = PRINTER.command(data) if PRINTER else {
                    "ok": False, "error": "printer service not available"}
                self._json(200 if result.get("ok") else 400, result)
            else:
                self._json(404, {"error": "not found"})
        except Exception as e:  # noqa: BLE001
            log("error:", e)
            self._json(500, {"error": str(e)})


def main():
    global PRINTER
    reload_settings(force=True)
    if PrinterService is not None:
        try:
            PRINTER = PrinterService(log=log)
            PRINTER.start()
        except Exception as e:  # noqa: BLE001
            log("printer service failed:", e)
            PRINTER = None
    log(f"listening on 0.0.0.0:{PORT}  config={CONFIG_PATH}  mock={MOCK}  ha={HA_URL or '-'}"
        f"  llm={'on' if DS_KEY else 'off'}  asr={'on' if ASR_URL else 'off'}"
        f"  tts={'on' if TTS_URL else 'off'}  location={LOCATION}"
        f"  printer={'on' if PRINTER and PRINTER.configured() else 'off'}")
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()


if __name__ == "__main__":
    sys.exit(main())
