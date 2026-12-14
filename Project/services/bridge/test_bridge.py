#!/usr/bin/env python3
"""Offline checks for the bridge's rule layer (no HA, no network)."""
import importlib
import os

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
print("BRIDGE RULES PASS")
