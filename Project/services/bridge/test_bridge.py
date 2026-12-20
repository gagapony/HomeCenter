#!/usr/bin/env python3
"""Offline checks for the bridge's rule layer (no HA, no network)."""
import importlib
import os
import struct

os.environ["BRIDGE_MOCK"] = "0"
b = importlib.import_module("bridge")

FAKE = [
    {"entity_id": "sensor.x1c_print_progress", "domain": "sensor", "name": "打印进度", "state": "42", "unit": "%"},
    {"entity_id": "sensor.x1c_print_remaining", "domain": "sensor", "name": "打印剩余时间", "state": "3.2", "unit": "h"},
    {"entity_id": "light.living_room", "domain": "light", "name": "客厅灯", "state": "on", "unit": ""},
    {"entity_id": "switch.printer_light", "domain": "switch", "name": "打印机灯", "state": "on", "unit": ""},
    {"entity_id": "switch.bedroom_light", "domain": "switch", "name": "卧室灯", "state": "off", "unit": ""},
]
calls = []
b.MOCK = False
b.HA_URL = "http://ha.test"
b.ha_entities = lambda force=False: FAKE
b.ha_exec = lambda eid, action, value=None: (calls.append((eid, action)) or {"ok": True})


def check(text, reply_part, action=None):
    r, act = b.fast_intent(text)
    assert r and reply_part in r, (text, r)
    assert act == action, (text, act)
    print("ok:", text, "->", r, act)


check("小禾小禾，还有多久打印完", "42", None)
check("小禾小禾，帮我关掉客厅的灯", "客厅灯", {"entity": "light.living_room", "action": "off"})
check("小禾小禾，关掉打印机的灯", "打印机灯", {"entity": "switch.printer_light", "action": "off"})
check("帮我把卧室灯打开", "卧室灯", {"entity": "switch.bedroom_light", "action": "on"})
assert calls == [
    ("light.living_room", "off"),
    ("switch.printer_light", "off"),
    ("switch.bedroom_light", "on"),
], calls

# Direct LAN printer quick rules: no HA entity lookup for the common printer asks.
class FakePrinter:
    def configured(self): return True
    def state(self):
        return {"online": True, "has_data": True, "progress": 42, "remaining": 192}
    def command(self, data):
        calls.append(("direct-printer", data))
        return {"ok": True}

saved_printer = b.PRINTER
b.PRINTER = FakePrinter()
try:
    check("小禾小禾，还有多久打印完", "42", None)
    check("小禾小禾，关掉打印机的灯", "关掉打印机的灯",
          {"printer": "light", "on": False})
    check("小禾小禾，暂停打印", "暂停打印", {"printer": "pause"})
    assert ("direct-printer", {"action": "light", "value": False}) in calls, calls
finally:
    b.PRINTER = saved_printer
print("BRIDGE RULES PASS")

# ---------------------------------------------------------------- voice / weather / prompts
b.MOCK = True
b.LOCATION = "测试小区"
b.PROMPT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "config", "prompts")
b.DEFAULT_AGENT_MD = "默认人设"

agent = b.load_prompt("Agent.md", b.DEFAULT_AGENT_MD)
user = b.load_prompt("User.md")
assert agent and agent != b.DEFAULT_AGENT_MD, agent
assert user, user
print("ok: prompts loaded (Agent.md / User.md)")

d = b.get_weather()
assert d["ok"] and "测试小区" in d["place"] and d["temp"].endswith("°C"), d
assert d["tomorrow"].startswith("明天") and d["humidity"].startswith("湿度"), d
print("ok: mock weather ->", d["desc"], d["temp"], d["place"])

t1, t2 = b.mock_transcript(), b.mock_transcript()
assert t1 in b.MOCK_UTTERANCES and t2 in b.MOCK_UTTERANCES and t1 != t2, (t1, t2)
print("ok: mock transcript rotation ->", t1)

# llm_ask injects Agent.md + User.md into the system prompt
b.MOCK = False
b.DS_KEY = "k"
b.ha_entities = lambda force=False: []
captured = {}


def fake_ds_chat(messages, tools=None):
    captured["messages"] = messages
    return {"choices": [{"message": {"content": "好的"}}]}


b.ds_chat = fake_ds_chat
reply, _ = b.llm_ask("你好")
system_msg = captured["messages"][0]["content"]
assert reply == "好的" and agent in system_msg and user in system_msg, system_msg
print("ok: llm_ask uses Agent.md + User.md")

# settings file hot-reload (config/ai.json > env)
import json as _json
import tempfile

with tempfile.TemporaryDirectory() as td:
    cfgp = os.path.join(td, "ai.json")
    os.makedirs(os.path.join(td, "prompts"))
    with open(os.path.join(td, "prompts", "Memory.md"), "w", encoding="utf-8") as f:
        f.write("记住我是测试用户")
    with open(cfgp, "w", encoding="utf-8") as f:
        _json.dump({
            "wake_word": "小禾小禾",
            "location": "苏州",
            "mock": True,
            "llm": {"base_url": "http://llm.test/v1", "model": "m1", "api_key": "sk-test"},
            "asr": {"url": "http://asr.test", "model": "asr1", "api_key": "k2"},
            "tts": {"url": "http://tts.test/speech", "model": "tts1", "voice": "nova",
                     "api_key": "k3", "format": "pcm", "sample_rate": 16000},
            "ha": {"url": "http://ha.test/", "token": "t", "domains": "light,sensor"},
        }, f)
    old_env_mock = os.environ.pop("BRIDGE_MOCK", None)
    old_cfg, old_prompts = b.CONFIG_PATH, b.PROMPT_DIR
    try:
        b.CONFIG_PATH = cfgp
        b.PROMPT_DIR = os.path.join(td, "prompts")
        b.reload_settings(force=True)
        assert b.LOCATION == "苏州" and b.MOCK is True, (b.LOCATION, b.MOCK)
        assert b.DS_KEY == "sk-test" and b.DS_MODEL == "m1" and b.DS_URL == "http://llm.test/v1"
        assert b.ASR_URL == "http://asr.test" and b.HA_URL == "http://ha.test"
        assert b.TTS_URL == "http://tts.test/speech" and b.TTS_KEY == "k3"
        assert b.TTS_MODEL == "tts1" and b.TTS_VOICE == "nova"
        assert b.TTS_FORMAT == "pcm" and b.TTS_SAMPLE_RATE == 16000
        assert b.HA_DOMAINS == ["light", "sensor"]
        assert b.load_prompt("Memory.md") == "记住我是测试用户"
        # explicit file mock=false wins over auto
        _json.dump({"location": "苏州", "mock": False}, open(cfgp, "w", encoding="utf-8"))
        b.reload_settings(force=True)
        assert b.MOCK is False and b.LOCATION == "苏州"
    finally:
        b.CONFIG_PATH, b.PROMPT_DIR = old_cfg, old_prompts
        if old_env_mock is not None:
            os.environ["BRIDGE_MOCK"] = old_env_mock
        b.reload_settings(force=True)
print("ok: settings hot-reload from ai.json")

print("BRIDGE ALL PASS")

# ---------------------------------------------------------------- tts
b.MOCK = True
wav = b.synthesize("还有 3 小时 12 分钟")
import io as _io
import wave as _wave
assert wav[:4] == b"RIFF", wav[:16]
with _wave.open(_io.BytesIO(wav), "rb") as w:
    assert w.getnchannels() == 1 and w.getsampwidth() == 2, (w.getnchannels(), w.getsampwidth())
    assert 0.4 <= w.getnframes() / w.getframerate() <= 8.0
print("ok: mock tts wav", len(wav), "bytes")

# raw PCM from an OpenAI-style TTS response gets wrapped as mono s16le WAV
class _FakeResp:
    def __init__(self, data): self.data = data
    def read(self): return self.data
    def __enter__(self): return self
    def __exit__(self, *a): return False

old_urlopen = b.urllib.request.urlopen
old_mock, old_url = b.MOCK, b.TTS_URL
b.MOCK = False
b.TTS_URL = "http://tts.test/speech"
b.TTS_FORMAT = "pcm"
b.TTS_SAMPLE_RATE = 16000
b.urllib.request.urlopen = lambda req, timeout=30: _FakeResp(b"\x00\x01" * 1600)
try:
    wrapped = b.synthesize("你好")
    with _wave.open(_io.BytesIO(wrapped), "rb") as w:
        assert w.getframerate() == 16000 and w.getnframes() == 1600
    print("ok: raw pcm wrapped into wav")
finally:
    b.urllib.request.urlopen = old_urlopen
    b.MOCK, b.TTS_URL = old_mock, old_url

# streaming WAV headers (0xffffffff sizes) are normalized for the panel parser
stream_wav = bytearray(wav)
struct.pack_into("<I", stream_wav, 4, 0xFFFFFFFF)
data_pos = stream_wav.find(b"data")
struct.pack_into("<I", stream_wav, data_pos + 4, 0xFFFFFFFF)
fixed = b.normalize_wav(bytes(stream_wav))
import struct as _struct
assert _struct.unpack_from("<I", fixed, 4)[0] == len(fixed) - 8
assert _struct.unpack_from("<I", fixed, data_pos + 4)[0] == len(fixed) - (data_pos + 8)
print("ok: streaming wav sizes normalized")

# gateway that demands `text` instead of `input` (DeepSeek /v1/tools/tts)
import urllib.error as _urlerr
calls_tts = []
def fake_tts_urlopen(req, timeout=30):
    payload = _json.loads(req.data.decode())
    calls_tts.append(payload)
    if "text" not in payload:
        raise _urlerr.HTTPError(req.full_url, 400, "Bad Request", {},
                                _io.BytesIO(b'{"error":{"message":"missing field `text`"}}'))
    return _FakeResp(bytes(stream_wav))

old_urlopen2 = b.urllib.request.urlopen
old_mock2 = b.MOCK
b.MOCK, b.TTS_URL = False, "http://tts.test/speech"
b.urllib.request.urlopen = fake_tts_urlopen
try:
    fixed2 = b.synthesize("你好")
    assert len(calls_tts) == 2 and "input" in calls_tts[0] and calls_tts[1].get("text") == "你好", calls_tts
    assert _struct.unpack_from("<I", fixed2, 4)[0] == len(fixed2) - 8
    print("ok: tts retries with `text` field + normalizes streaming wav")
finally:
    b.urllib.request.urlopen = old_urlopen2
    b.MOCK = old_mock2

# ---------------------------------------------------------------- http endpoints
import threading
import urllib.request
from http.server import ThreadingHTTPServer

# The HTTP test exercises the offline mock path. Do not inherit a real HA URL
# from the developer's config/ai.json (reload_settings above restores it).
b.MOCK = True
b.HA_URL = ""
b.LOCATION = "测试小区"
b.reload_settings = lambda force=False: None
srv = ThreadingHTTPServer(("127.0.0.1", 0), b.Handler)
port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
try:
    base = f"http://127.0.0.1:{port}"
    h = _json.loads(urllib.request.urlopen(base + "/health").read())
    assert h["ok"] and h["mock"] and h["location"] == "测试小区", h
    w = _json.loads(urllib.request.urlopen(base + "/weather").read())
    assert w["ok"] and "测试小区" in w["place"], w
    r = urllib.request.Request(base + "/listen", data=b"RIFFfakewav", method="POST",
                               headers={"Content-Type": "audio/wav"})
    res = _json.loads(urllib.request.urlopen(r).read())
    assert res.get("text") and res.get("reply"), res
    r2 = urllib.request.Request(base + "/ask", data=_json.dumps({"text": "小禾小禾，还有多久打印完"}).encode(),
                                method="POST", headers={"Content-Type": "application/json"})
    res2 = _json.loads(urllib.request.urlopen(r2).read())
    assert "42" in res2["reply"], res2
    rt = urllib.request.Request(base + "/tts", data=_json.dumps({"text": "已关闭客厅灯。"}).encode(),
                                method="POST", headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(rt) as resp:
        assert resp.headers.get("Content-Type") == "audio/wav", resp.headers
        audio = resp.read()
    assert audio[:4] == b"RIFF" and len(audio) > 44, audio[:16]
    with _wave.open(_io.BytesIO(audio), "rb") as w:
        assert w.getnframes() > 0
    states = _json.loads(urllib.request.urlopen(base + "/ha/states?force=1").read())
    assert states.get("ok") and isinstance(states.get("entities"), list), states
    rex = urllib.request.Request(
        base + "/ha/execute",
        data=_json.dumps({"entity_id": "light.living_room", "action": "on"}).encode(),
        method="POST",
        headers={"Content-Type": "application/json"},
    )
    assert _json.loads(urllib.request.urlopen(rex).read()).get("ok")
    old_binary = b.ha_binary
    b.ha_binary = lambda path: (b"\x89PNG\r\n\x1a\npreview", "image/png")
    try:
        with urllib.request.urlopen(base + "/ha/image?entity_id=image.test_cover") as resp:
            assert resp.headers.get_content_type() == "image/png"
            assert resp.read() == b"\x89PNG\r\n\x1a\npreview"
    finally:
        b.ha_binary = old_binary
finally:
    srv.shutdown()
print("ok: HTTP endpoints /health /weather /listen /ask /tts /ha /ha/image")
print("BRIDGE HTTP PASS")
