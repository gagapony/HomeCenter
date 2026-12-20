"""Direct Bambu Lab LAN integration for the bridge.

This module owns the printer connection: MQTT/TLS 8883 for status and control,
the LAN camera on TLS 6000, and implicit FTPS 990 for the 3D job preview.
The panel never sees the access code; it is stored in the ignored
config/printer.json file (see config/printer.example.json).

Protocol references: KSDIY-F101 (Apache-2.0), firmware/bambu-panel
bambu_service.c, bambu_camera.c, bambu_ftp.c and Common/bambu_job_cover.c.
"""
import ftplib
import io
import json
import os
import re
import socket
import ssl
import struct
import threading
import time
import zipfile

try:
    import paho.mqtt.client as mqtt
except Exception:  # noqa: BLE001 - reported by health, service still starts
    mqtt = None
try:
    from PIL import Image, ImageOps
except Exception:  # noqa: BLE001 - camera can still serve the full-size frame
    Image = None
    ImageOps = None

MQTT_PORT = 8883
CAMERA_PORT = 6000
FTP_PORT = 990
CAMERA_DEMAND_S = 20.0
COVER_RETRY_S = 15.0
PUSHALL_INTERVAL_S = 120.0


def _default_config_path():
    env = os.environ.get("PRINTER_CONFIG")
    if env:
        return env
    cwd = os.path.join(os.getcwd(), "config", "printer.json")
    if os.path.exists(cwd):
        return cwd
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.normpath(os.path.join(here, "..", "..", "config", "printer.json"))


class ImplicitFTP_TLS(ftplib.FTP_TLS):
    """Bambu FTP is implicit TLS on 990: wrap the socket before the greeting."""

    def connect(self, host="", port=0, timeout=-999, source_address=None):
        if host:
            self.host = host
        if port > 0:
            self.port = port
        if timeout != -999:
            self.timeout = timeout
        self.sock = socket.create_connection(
            (self.host, self.port), self.timeout, source_address=source_address
        )
        self.af = self.sock.family
        self.sock = self.context.wrap_socket(self.sock, server_hostname=self.host)
        self.file = self.sock.makefile("r", encoding=self.encoding)
        self.welcome = self.getresp()
        return self.welcome


def _deep_merge(dst, src):
    for k, v in src.items():
        if isinstance(v, dict) and isinstance(dst.get(k), dict):
            _deep_merge(dst[k], v)
        else:
            dst[k] = v


def _as_int(v, default=0):
    try:
        if isinstance(v, str):
            m = re.match(r"^\s*(-?\d+)", v)
            return int(m.group(1)) if m else default
        return int(v)
    except (TypeError, ValueError):
        return default


def _clamp(v, lo, hi):
    return max(lo, min(hi, v))


def _base_name(path):
    return (path or "").replace("\\", "/").rsplit("/", 1)[-1]


def _fun_bit(fun, start):
    """Bit count from the right of Bambu's hex capability string."""
    if not fun:
        return False
    try:
        n = len(fun)
        nib = start // 4
        if nib >= n:
            return False
        c = fun[n - 1 - nib]
        v = int(c, 16)
        return bool(v & (1 << (start % 4)))
    except (ValueError, TypeError):
        return False


class PrinterService:
    def __init__(self, log=None, config_path=None):
        self.log = log or (lambda *a: print("[printer]", *a, flush=True))
        self.config_path = config_path or _default_config_path()
        self._lock = threading.RLock()
        self._stop = threading.Event()
        self._started = False
        self._configured = False
        self.ip = ""
        self.serial = ""
        self.model = ""
        self.access_code = ""
        self._load_config()

        self._raw = {}
        self._connected = False
        self._mqtt_error = ""
        self._last_report = 0.0
        self._client = None
        self._mqtt_thread = None
        self._seq = 1000
        self._pending = {}
        self._last_command = ""
        self._last_result = ""
        self._last_error = ""
        self._needs_developer_mode = False
        self._last_command_at = 0.0
        self._last_pushall = 0.0
        self._refresh_at = 0.0

        self._cam_frame = None
        self._cam_at = 0.0
        self._cam_last_request = 0.0
        self._cam_scaled = None
        self._cam_scaled_key = None
        self._cam_thread = None
        self._cam_fail_logged = 0.0

        self._cover_bytes = None
        self._cover_job = ""
        self._cover_task = ""
        self._cover_gcode = ""
        self._cover_plate = 0
        self._cover_source = ""
        self._cover_fetched_at = 0.0
        self._cover_next_try = 0.0
        self._cover_thread = None
        self._ftp_lock = threading.Lock()

    # ------------------------------------------------------------ config ---

    def _defaults(self):
        self.ip = self.serial = self.model = self.access_code = ""
        self._configured = False

    def _load_config(self):
        self._defaults()
        try:
            with open(self.config_path, encoding="utf-8") as f:
                cfg = json.load(f)
        except Exception as e:  # noqa: BLE001
            self.log("direct printer disabled:", e)
            return
        if not isinstance(cfg, dict):
            self.log("direct printer config is not an object")
            return
        ip = str(cfg.get("ip", "")).strip()
        serial = str(cfg.get("serial", "")).strip().upper()
        code = str(cfg.get("access_code", "")).strip()
        model = str(cfg.get("model", "")).strip().upper()
        if not (ip and serial and code):
            self.log("direct printer needs ip, serial and access_code")
            return
        self.ip, self.serial, self.model, self.access_code = ip, serial, model, code
        self._configured = True

    def configured(self):
        return self._configured

    def start(self):
        if self._started or not self._configured:
            return
        self._started = True
        if mqtt is None:
            self._mqtt_error = "paho-mqtt missing"
            self.log("paho-mqtt is not installed; direct printer MQTT disabled")
        else:
            self._start_mqtt()
        self._cam_thread = threading.Thread(target=self._camera_loop, name="bambu-camera", daemon=True)
        self._cam_thread.start()
        self._cover_thread = threading.Thread(target=self._cover_loop, name="bambu-cover", daemon=True)
        self._cover_thread.start()
        self.log(f"direct printer {self.model or 'Bambu'} {self.ip} configured")

    # --------------------------------------------------------------- MQTT ---

    def _start_mqtt(self):
        client = mqtt.Client(
            mqtt.CallbackAPIVersion.VERSION2,
            client_id=f"homecenter-{self.serial[-6:]}-{int(time.time()) % 10000}",
            protocol=mqtt.MQTTv311,
        )
        client.username_pw_set("bblp", self.access_code)
        client.tls_set_context(ssl._create_unverified_context())
        client.reconnect_delay_set(min_delay=1, max_delay=10)
        client.on_connect = self._on_connect
        client.on_disconnect = self._on_disconnect
        client.on_message = self._on_message
        self._client = client
        self._mqtt_thread = threading.Thread(target=self._mqtt_loop, name="bambu-mqtt", daemon=True)
        self._mqtt_thread.start()

    def _mqtt_loop(self):
        while not self._stop.is_set():
            try:
                self._client.connect_async(self.ip, MQTT_PORT, keepalive=60)
                self._client.loop_forever(retry_first_connection=True)
            except Exception as e:  # noqa: BLE001
                self.log("mqtt loop:", e)
            if self._stop.wait(2):
                break

    def _request_topic(self):
        return f"device/{self.serial}/request"

    def _report_topic(self):
        return f"device/{self.serial}/report"

    def _on_connect(self, client, userdata, flags, reason_code, properties=None):
        failed = getattr(reason_code, "is_failure", reason_code != 0)
        if failed:
            self._mqtt_error = str(reason_code)
            self.log("mqtt connect failed:", reason_code)
            return
        self._mqtt_error = ""
        with self._lock:
            self._connected = True
        client.subscribe(self._report_topic(), qos=0)
        self._publish_section(
            "pushing",
            {"command": "pushall", "version": 1, "push_target": 1},
            "pushall",
            track=False,
        )
        self.log("printer MQTT/TLS connected")

    def _on_disconnect(self, client, userdata, *args):
        with self._lock:
            self._connected = False
        self.log("printer MQTT disconnected")

    def _on_message(self, client, userdata, msg):
        if msg.topic != self._report_topic():
            return
        try:
            data = json.loads(msg.payload.decode("utf-8", "replace"))
        except Exception:  # noqa: BLE001
            return
        if not isinstance(data, dict):
            return
        now = time.time()
        with self._lock:
            self._last_report = now
            self._scan_ack(data, now)
            pr = data.get("print")
            if isinstance(pr, dict):
                _deep_merge(self._raw, pr)
            info = data.get("info")
            if isinstance(info, dict):
                # Only a few informational fields are useful for display.
                if isinstance(info.get("version"), str):
                    self._raw.setdefault("_fw", {})["version"] = info["version"]

    def _scan_ack(self, data, now):
        for section in ("print", "info", "system", "camera", "pushing"):
            body = data.get(section)
            if not isinstance(body, dict) or (
                "result" not in body and "err_code" not in body
            ):
                continue
            seq = _as_int(body.get("sequence_id"), 0)
            cmd = str(body.get("command", ""))
            res = str(body.get("result", ""))
            err_code = _as_int(body.get("err_code"), 0)
            slot = self._pending.get(seq)
            if slot is None:
                continue
            slot["done"] = True
            slot["at"] = now
            if err_code:
                slot["result"] = "failed"
                self._last_result = "failed"
                if 84033543 <= err_code <= 84033548:
                    self._needs_developer_mode = True
                    self._last_error = (
                        "打印机拒绝了控制命令：需要在打印机上开启 LAN Only + 开发者模式 "
                        f"(err_code {err_code})"
                    )
                else:
                    self._last_error = f"打印机拒绝命令 (err_code {err_code})"
            else:
                slot["result"] = res
                self._last_result = res
                self._last_error = ""
                if res.lower() == "success" and section == "print":
                    self._needs_developer_mode = False
            self._last_command = cmd or slot.get("label", "")
            self._last_command_at = now
            if len(self._pending) > 32:
                for key in [k for k, v in self._pending.items() if now - v.get("at", 0) > 120]:
                    self._pending.pop(key, None)

    def _publish_section(self, section, body, label="", track=True):
        if mqtt is None or self._client is None:
            return {"ok": False, "error": "paho-mqtt not installed"}
        with self._lock:
            if not self._connected:
                return {"ok": False, "error": "printer MQTT is not connected"}
            seq = self._seq
            self._seq = (self._seq + 1) % 2000000000
            if self._seq < 1000:
                self._seq = 1000
            payload = dict(body)
            payload["sequence_id"] = str(seq)
        if track:
            with self._lock:
                self._pending[seq] = {
                    "label": label or str(payload.get("command", "")),
                    "at": time.time(),
                    "done": False,
                    "result": "",
                }
                self._last_command = label or str(payload.get("command", ""))
                self._last_result = "pending"
                self._last_error = ""
                self._last_command_at = time.time()
        try:
            msg = self._client.publish(
                self._request_topic(), json.dumps({section: payload}, ensure_ascii=False), qos=0
            )
            if getattr(msg, "rc", 1) != 0:
                return {"ok": False, "error": f"publish rc={getattr(msg, 'rc', '?')}"}
        except Exception as e:  # noqa: BLE001
            return {"ok": False, "error": str(e)}
        if section == "pushing":
            self._last_pushall = time.time()
        elif track:
            self._refresh_at = time.time() + 0.8
        return {"ok": True, "sequence_id": seq}

    def _pushall(self):
        return self._publish_section(
            "pushing",
            {"command": "pushall", "version": 1, "push_target": 1},
            "pushall",
            track=False,
        )

    # ---------------------------------------------------------- normalized ---

    def _online_locked(self):
        return self._connected

    def _idle_locked(self):
        st = str(self._raw.get("gcode_state", "IDLE")).upper()
        return st in ("IDLE", "FINISH", "FAILED")

    def _state_name_locked(self):
        return str(self._raw.get("gcode_state", "UNKNOWN")).upper()

    def _ams_info_locked(self):
        ams = self._raw.get("ams")
        temp = 0
        filament = ""
        active = 255
        if not isinstance(ams, dict):
            return temp, filament
        active = _as_int(ams.get("tray_now"), 255)
        units = ams.get("ams")
        if not isinstance(units, list):
            return temp, filament
        first_type = ""
        for unit in units:
            if not isinstance(unit, dict):
                continue
            if not temp:
                temp = _as_int(unit.get("temp"), 0)
            for tray in unit.get("tray") or []:
                if not isinstance(tray, dict) or not tray.get("tray_type"):
                    continue
                tray_type = str(tray.get("tray_type", ""))
                if not first_type:
                    first_type = tray_type
                try:
                    tid = int(tray.get("id", -1))
                except (TypeError, ValueError):
                    tid = -1
                try:
                    uid = int(unit.get("id", -1))
                except (TypeError, ValueError):
                    uid = -1
                if active < 255 and uid >= 0 and tid >= 0 and (uid * 4 + tid) == active:
                    filament = tray_type
        return temp, filament or first_type

    def _capabilities_locked(self):
        fun = self._raw.get("fun", "")
        return {
            "mqtt_homing": _fun_bit(fun, 32),
            "mqtt_axis": _fun_bit(fun, 38),
            "mqtt_bed_temp": _fun_bit(fun, 39),
        }

    def _plate_locked(self):
        raw = _as_int(self._raw.get("plate_idx"), 0)
        if raw > 0:
            return raw
        gcode = str(self._raw.get("gcode_file", ""))
        m = re.search(r"_plate_(\d+)", gcode)
        if m:
            return int(m.group(1))
        if self._cover_job:
            job = str(self._raw.get("subtask_name", "") or "")
            task = str(self._raw.get("task_id", "") or "")
            if job == self._cover_job and (not task or task == self._cover_task or self._cover_task == ""):
                return self._cover_plate
        return 0

    def _cover_ready_locked(self):
        job = str(self._raw.get("subtask_name", "") or "")
        if not self._cover_job or not job or job != self._cover_job:
            return False
        task = str(self._raw.get("task_id", "") or "")
        if self._cover_task and task and task != self._cover_task:
            return False
        raw_plate = _as_int(self._raw.get("plate_idx"), 0)
        if raw_plate > 0 and self._cover_plate and raw_plate != self._cover_plate:
            return False
        return bool(self._cover_bytes)

    def _last_result_locked(self):
        if self._last_result == "pending":
            # Do not let a pending command mask the state forever.
            for slot in self._pending.values():
                if slot.get("label") == self._last_command and not slot.get("done"):
                    if time.time() - slot.get("at", 0) < 30:
                        return "pending"
            return "timeout"
        return self._last_result

    def state(self):
        with self._lock:
            if not self._configured:
                return {
                    "ok": False,
                    "configured": False,
                    "online": False,
                    "has_data": False,
                    "error": "printer not configured",
                }
            raw = self._raw
            state = self._state_name_locked()
            online = self._online_locked()
            has_data = bool(raw)
            st = {
                "ok": True,
                "configured": True,
                "online": online,
                "has_data": has_data,
                "connected": online,
                "state": "PAUSE" if state == "PAUSING" else state,
                "progress": _clamp(_as_int(raw.get("mc_percent"), 0), 0, 100),
                "remaining": _as_int(raw.get("mc_remaining_time"), -1),
                "layer": _as_int(raw.get("layer_num"), 0),
                "layers": _as_int(raw.get("total_layer_num"), 0),
                "job": str(raw.get("subtask_name", "") or ""),
                "gcode_file": str(raw.get("gcode_file", "") or ""),
                "plate": self._plate_locked(),
                "nozzle": _as_int(raw.get("nozzle_temper"), 0),
                "nozzle_target": _as_int(raw.get("nozzle_target_temper"), 0),
                "bed": _as_int(raw.get("bed_temper"), 0),
                "bed_target": _as_int(raw.get("bed_target_temper"), 0),
                "chamber": _as_int(raw.get("chamber_temper"), 0),
                "fan_part": _clamp((_as_int(raw.get("cooling_fan_speed"), 0) * 100 + 7) // 15, 0, 100),
                "fan_aux": _clamp((_as_int(raw.get("big_fan1_speed"), 0) * 100 + 7) // 15, 0, 100),
                "fan_chamber": _clamp((_as_int(raw.get("big_fan2_speed"), 0) * 100 + 7) // 15, 0, 100),
                "speed": _as_int(raw.get("spd_lvl"), 0),
                "light": False,
                "print_error": _as_int(raw.get("print_error"), 0),
                "wifi": _as_int(raw.get("wifi_signal"), 0),
                "last_command": self._last_command,
                "last_result": self._last_result_locked(),
                "last_error": self._last_error,
                "needs_developer_mode": self._needs_developer_mode,
                "model": self.model,
                "ip": self.ip,
                "serial": self.serial,
                "cover_ready": self._cover_ready_locked(),
                "task_id": str(raw.get("task_id", "") or ""),
                "last_report": int(self._last_report),
                "error": self._mqtt_error,
            }
            lights = raw.get("lights_report")
            if isinstance(lights, list):
                for item in lights:
                    if isinstance(item, dict) and item.get("node") == "chamber_light":
                        st["light"] = item.get("mode") == "on"
                        break
            st["chamber"] = _as_int(st["chamber"], 0)
            ams_temp, filament = self._ams_info_locked()
            st["ams_temp"] = ams_temp
            st["filament"] = filament
            cached = self._capabilities_locked()
            idle = self._idle_locked()
            st["can_pause"] = online and state in ("RUNNING", "PREPARE")
            st["can_resume"] = online and state == "PAUSE"
            st["can_stop"] = online and state in ("RUNNING", "PAUSE", "PREPARE")
            st["can_move"] = online and has_data and idle
            st["can_extrude"] = bool(st["can_move"] and st["nozzle"] >= 170)
            st["can_temp"] = online and has_data
            st["can_fan"] = online and has_data
            st["can_speed"] = online and has_data
            st["can_light"] = online
            st["can_calibrate"] = st["can_move"]
            st["cap"] = cached
            return st

    def health(self):
        with self._lock:
            return {
                "configured": self._configured,
                "online": self._connected,
                "ip": self.ip,
                "model": self.model,
                "has_data": bool(self._raw),
                "camera": bool(self._cam_frame),
                "cover": bool(self._cover_bytes),
                "error": self._mqtt_error,
            }

    # ------------------------------------------------------------ camera ---

    def _camera_loop(self):
        while not self._stop.is_set():
            with self._lock:
                wanted = (time.time() - self._cam_last_request) < CAMERA_DEMAND_S
            if not wanted:
                if self._stop.wait(1):
                    break
                continue
            sock = None
            try:
                ctx = ssl._create_unverified_context()
                sock = socket.create_connection((self.ip, CAMERA_PORT), timeout=8)
                sock = ctx.wrap_socket(sock, server_hostname=self.ip)
                sock.settimeout(5)
                auth = bytearray(80)
                struct.pack_into("<II", auth, 0, 0x40, 0x3000)
                auth[16:20] = b"bblp"
                code = self.access_code.encode()
                auth[48 : 48 + min(len(code), 31)] = code[:31]
                sock.sendall(auth)
                while not self._stop.is_set():
                    with self._lock:
                        wanted = (time.time() - self._cam_last_request) < CAMERA_DEMAND_S
                    if not wanted:
                        break
                    hdr = self._recvn(sock, 16)
                    payload = struct.unpack_from("<I", hdr, 0)[0]
                    if payload == 0 or payload > 8 * 1024 * 1024:
                        raise RuntimeError(f"bad camera frame size {payload}")
                    frame = self._recvn(sock, payload)
                    if frame[:2] != b"\xff\xd8":
                        raise RuntimeError("camera frame is not JPEG")
                    with self._lock:
                        self._cam_frame = frame
                        self._cam_at = time.time()
            except Exception as e:  # noqa: BLE001
                if time.time() - self._cam_fail_logged > 15:
                    self._cam_fail_logged = time.time()
                    self.log("camera:", e)
            finally:
                if sock is not None:
                    try:
                        sock.close()
                    except OSError:
                        pass
            if self._stop.wait(1):
                break

    @staticmethod
    def _recvn(sock, n):
        out = bytearray()
        while len(out) < n:
            chunk = sock.recv(n - len(out))
            if not chunk:
                raise EOFError("camera stream closed")
            out.extend(chunk)
        return bytes(out)

    def camera(self, width=0, height=0):
        with self._lock:
            self._cam_last_request = time.time()
            frame = self._cam_frame
            at = self._cam_at
            if not frame or time.time() - at > 10:
                return None
            width = _clamp(int(width or 0), 0, 1280)
            height = _clamp(int(height or 0), 0, 720)
            if not width or not height or Image is None:
                return frame
            key = (at, width, height)
            if self._cam_scaled_key == key and self._cam_scaled:
                return self._cam_scaled
        try:
            im = Image.open(io.BytesIO(frame)).convert("RGB")
            im = ImageOps.fit(im, (width, height), method=Image.Resampling.LANCZOS)
            out = io.BytesIO()
            im.save(out, "JPEG", quality=82)
            body = out.getvalue()
        except Exception as e:  # noqa: BLE001
            self.log("camera resize:", e)
            return frame
        with self._lock:
            self._cam_scaled = body
            self._cam_scaled_key = key
        return body

    # ------------------------------------------------------------- cover ---

    def _current_job_locked(self):
        job = str(self._raw.get("subtask_name", "") or "")
        gcode = str(self._raw.get("gcode_file", "") or "")
        if not job and gcode:
            job = _base_name(gcode)
        task = str(self._raw.get("task_id", "") or "")
        plate = self._plate_locked()
        return job.strip(), gcode, task, plate

    def _cover_loop(self):
        while not self._stop.is_set():
            try:
                self._cover_step()
            except Exception as e:  # noqa: BLE001
                self.log("cover:", e)
                with self._lock:
                    self._cover_next_try = time.time() + COVER_RETRY_S
            with self._lock:
                now = time.time()
                refresh = self._connected and self._refresh_at and now >= self._refresh_at
                if refresh:
                    self._refresh_at = 0.0
                heartbeat = self._connected and (now - self._last_pushall > PUSHALL_INTERVAL_S)
            if refresh or heartbeat:
                self._pushall()
            self._stop.wait(1)

    def _cover_step(self):
        with self._lock:
            if not self._configured:
                return
            job, gcode, task, plate = self._current_job_locked()
            if not job or job == "—":
                return
            if self._cover_job == job and (not task or task == self._cover_task) and (
                plate == 0 or plate == self._cover_plate
            ) and self._cover_bytes:
                return
            if time.time() < self._cover_next_try:
                return
            self._cover_next_try = time.time() + 5
        self._fetch_cover(job, gcode, task, plate)

    def _ftp_connect(self):
        f = ImplicitFTP_TLS(context=ssl._create_unverified_context(), timeout=15)
        f.connect(self.ip, FTP_PORT)
        f.login("bblp", self.access_code)
        f.voidcmd("PBSZ 0")
        f.prot_p()
        f.voidcmd("TYPE I")
        return f

    @staticmethod
    def _parse_list_line(line):
        parts = line.rstrip("\r\n").split(maxsplit=8)
        if len(parts) < 9:
            return None
        perms, _links, _owner, _group, size, mon, day, when, name = parts
        if not perms.startswith("-") or not name:
            return None
        try:
            size_i = int(size)
        except ValueError:
            size_i = 0
        t = 0.0
        try:
            if ":" in when:
                ts = time.strptime(f"{mon} {day} {time.localtime().tm_year} {when}", "%b %d %Y %H:%M")
                t = time.mktime(ts)
            else:
                ts = time.strptime(f"{mon} {day} {when}", "%b %d %Y")
                t = time.mktime(ts)
        except (ValueError, OverflowError):
            pass
        return {"name": name, "size": size_i, "mtime": t}

    def _list_dir(self, ftp, path):
        try:
            clean = (path or "").strip("/")
            ftp.cwd("/" + clean if clean else "/")
            lines = []
            ftp.retrlines("LIST", lines.append)
        except Exception:  # noqa: BLE001
            return []
        out = []
        for line in lines:
            ent = self._parse_list_line(line)
            if ent:
                ent["dir"] = path
                out.append(ent)
        return out

    def _cover_candidates(self, job, gcode):
        out = []
        for raw in (job, gcode):
            if not raw:
                continue
            s = raw.strip().lstrip("/").replace("\\", "/")
            if s.startswith("data/"):
                continue
            if s.startswith("sdcard/"):
                s = s[7:]
            if not s or s.endswith("/"):
                continue
            base = _base_name(s)
            variants = [base] if base.lower().endswith(".3mf") else [base + ".3mf", base + ".gcode.3mf"]
            for v in variants:
                if v not in out:
                    out.append(v)
        return out

    @staticmethod
    def _is_3mf(name):
        return name.lower().endswith(".3mf")

    @staticmethod
    def _strip_3mf(name):
        lower = name.lower()
        if lower.endswith(".gcode.3mf"):
            return name[:-10]
        if lower.endswith(".3mf"):
            return name[:-4]
        return name

    def _fetch_cover(self, job, gcode, task, raw_plate):
        with self._ftp_lock:
            ftp = None
            try:
                ftp = self._ftp_connect()
                dirs = ["cache", "", "models", "model"]
                by_dir = {}
                all_files = []
                for d in dirs:
                    ents = self._list_dir(ftp, d)
                    by_dir[d] = {e["name"]: e for e in ents}
                    for e in ents:
                        e = dict(e)
                        e["path"] = f"{d}/{e['name']}" if d else e["name"]
                        all_files.append(e)
                candidates = self._cover_candidates(job, gcode)
                selected = None
                for d in dirs:
                    for cand in candidates:
                        ent = by_dir[d].get(cand)
                        if ent:
                            selected = dict(ent)
                            selected["path"] = f"{d}/{ent['name']}" if d else ent["name"]
                            break
                    if selected:
                        break
                if not selected:
                    jl = job.lower()
                    for e in all_files:
                        if self._is_3mf(e["name"]) and self._strip_3mf(e["name"]).lower() == jl:
                            selected = e
                            break
                if not selected:
                    self.log("cover: no matching .3mf for", job)
                    with self._lock:
                        self._cover_next_try = time.time() + COVER_RETRY_S
                    return

                plate = raw_plate
                if not plate:
                    m = re.search(r"_plate_(\d+)", gcode)
                    if m:
                        plate = int(m.group(1))
                if not plate:
                    plates = []
                    jl = re.escape(job)
                    for e in all_files:
                        n = e["name"]
                        for pat, grp in (
                            (rf"^{jl}_plate_(\d+)\.gcode$", 1),
                            (rf"^(\d+)_{jl}\.bbl$", 1),
                        ):
                            m = re.match(pat, n, re.IGNORECASE)
                            if m:
                                plates.append((e.get("mtime", 0), int(m.group(grp))))
                    if plates:
                        plates.sort()
                        plate = plates[-1][1]
                if not plate:
                    plate = 1

                buf = io.BytesIO()
                clean = (selected.get("dir") or "").strip("/")
                ftp.cwd("/" + clean if clean else "/")
                ftp.retrbinary("RETR " + selected["name"], buf.write)
                data = buf.getvalue()
                if not data.startswith(b"PK"):
                    raise RuntimeError("cover source is not a 3MF zip")
                with zipfile.ZipFile(io.BytesIO(data)) as z:
                    names = z.namelist()
                    want = [f"Metadata/plate_{plate}.png", f"Metadata/plate_{plate}_small.png"]
                    if not raw_plate:
                        want += [n for n in names if re.match(r"Metadata/plate_\d+\.png$", n)]
                    png = None
                    for n in want:
                        if n in names:
                            png = z.read(n)
                            break
                    if not png:
                        raise RuntimeError(f"plate {plate} preview not found")
                if not png.startswith(b"\x89PNG"):
                    raise RuntimeError("extracted cover is not PNG")
                with self._lock:
                    self._cover_bytes = png
                    self._cover_job = job
                    self._cover_task = task
                    self._cover_gcode = gcode
                    self._cover_plate = plate
                    self._cover_source = selected["path"]
                    self._cover_fetched_at = time.time()
                    self._cover_next_try = 0
                    self.log(f"cover ready: {selected['path']} plate {plate} ({len(png)} bytes)")
            except Exception as e:  # noqa: BLE001
                with self._lock:
                    self._cover_next_try = time.time() + COVER_RETRY_S
                self.log("cover fetch:", e)
            finally:
                if ftp is not None:
                    try:
                        ftp.quit()
                    except Exception:  # noqa: BLE001
                        pass

    def cover(self):
        with self._lock:
            if not self._cover_ready_locked():
                return None
            return self._cover_bytes

    # ----------------------------------------------------------- commands ---

    def _send_gcode(self, gcode):
        return self._publish_section(
            "print", {"command": "gcode_line", "param": gcode}, "gcode"
        )

    def command(self, data):
        if not isinstance(data, dict):
            return {"ok": False, "error": "JSON object required"}
        action = str(data.get("action", "")).strip().lower()
        with self._lock:
            if not self._configured:
                return {"ok": False, "error": "printer not configured"}
            if not self._connected:
                return {"ok": False, "error": "printer MQTT is not connected"}
            state = self._state_name_locked()
            idle = self._idle_locked()
            raw = self._raw
            caps = self._capabilities_locked()
            nozzle = _as_int(raw.get("nozzle_temper"), 0)
            has_data = bool(raw)

        def need(cond, msg):
            return None if cond else {"ok": False, "error": msg}

        if action in ("pause", "resume", "stop"):
            if action == "pause" and state not in ("RUNNING", "PREPARE"):
                return {"ok": False, "error": "print is not running"}
            if action == "resume" and state != "PAUSE":
                return {"ok": False, "error": "print is not paused"}
            if action == "stop" and state not in ("RUNNING", "PAUSE", "PREPARE"):
                return {"ok": False, "error": "no active print"}
            return self._publish_section("print", {"command": action, "param": ""}, action)

        if action == "speed":
            level = _as_int(data.get("value"), 0)
            if level not in (1, 2, 3, 4):
                return {"ok": False, "error": "speed must be 1..4"}
            return self._publish_section(
                "print", {"command": "print_speed", "param": str(level)}, "speed"
            )

        if action == "light":
            on = bool(data.get("value", False))
            return self._publish_section(
                "system",
                {
                    "command": "ledctrl",
                    "led_node": "chamber_light",
                    "led_mode": "on" if on else "off",
                    "led_on_time": 0,
                    "led_off_time": 0,
                    "loop_times": 0,
                    "interval_time": 0,
                },
                "light",
            )

        if action in ("temp", "temperature"):
            if not has_data:
                return {"ok": False, "error": "printer state not ready"}
            kind = str(data.get("target", "nozzle")).lower()
            val = _as_int(data.get("value"), -1)
            if kind == "nozzle":
                if val < 0 or val > (300 if self.model in ("P1P", "P1S", "A1", "A1 MINI") else 320):
                    return {"ok": False, "error": "nozzle temperature out of range"}
                return self._send_gcode(f"M104 S{val}\n")
            if kind == "bed":
                if val < 0 or val > (100 if self.model in ("P1P", "P1S", "A1", "A1 MINI") else 120):
                    return {"ok": False, "error": "bed temperature out of range"}
                return self._send_gcode(f"M140 S{val}\n")
            return {"ok": False, "error": "target must be nozzle or bed"}

        if action == "fan":
            if not has_data:
                return {"ok": False, "error": "printer state not ready"}
            fan = _as_int(data.get("id"), 0)
            pct = _as_int(data.get("value"), -1)
            if fan not in (1, 2, 3) or pct < 0 or pct > 100:
                return {"ok": False, "error": "fan id must be 1..3 and percent 0..100"}
            raw_pct = 0 if pct == 0 else _clamp((pct * 255 + 50) // 100, 1, 255)
            return self._send_gcode(f"M106 P{fan} S{raw_pct}")

        if action == "move":
            axis = str(data.get("axis", "")).upper()
            try:
                delta = float(data.get("value", 0))
            except (TypeError, ValueError):
                return {"ok": False, "error": "move value must be numeric"}
            if axis not in ("X", "Y", "Z") or not (0.01 <= abs(delta) <= 10.0):
                return {"ok": False, "error": "axis X/Y/Z and step 0.01..10 required"}
            if not (has_data and idle):
                return {"ok": False, "error": "manual movement needs an idle printer"}
            try:
                feed = int(data.get("feed", 3000))
            except (TypeError, ValueError):
                feed = 3000
            feed = _clamp(feed, 100, 6000)
            core = self.model in ("P1P", "P1S", "X1", "X1C", "X1E", "H2S", "H2C", "H2D")
            if caps.get("mqtt_axis") and (
                abs(abs(delta) - 1.0) < 0.001 or abs(abs(delta) - 10.0) < 0.001
            ):
                direction = 1 if delta > 0 else -1
                if not core and axis in ("Y", "Z"):
                    direction = -direction
                return self._publish_section(
                    "print",
                    {
                        "command": "xyz_ctrl",
                        "axis": axis,
                        "dir": direction,
                        "mode": 1 if abs(delta) >= 10 else 0,
                    },
                    "move",
                )
            value = delta
            if not core and axis in ("Y", "Z"):
                value = -value
            gcode = (
                "M211 S \nM211 X1 Y1 Z1\nM1002 push_ref_mode\n"
                f"G91 \nG1 {axis}{value:.1f} F{feed}\n"
                "M1002 pop_ref_mode\nM211 R\n"
            )
            return self._send_gcode(gcode)

        if action == "home":
            if not (has_data and idle):
                return {"ok": False, "error": "homing needs an idle printer"}
            if caps.get("mqtt_homing"):
                return self._publish_section("print", {"command": "back_to_center"}, "home")
            return self._send_gcode("G28 \n")

        if action == "extrude":
            try:
                length = float(data.get("value", 0))
            except (TypeError, ValueError):
                return {"ok": False, "error": "extrude value must be numeric"}
            if not (has_data and idle) or nozzle < 170:
                return {"ok": False, "error": "extrusion needs idle and nozzle >= 170°C"}
            if not (0.1 <= abs(length) <= 50.0):
                return {"ok": False, "error": "extrusion length 0.1..50 mm"}
            return self._send_gcode(f"M83\nG0 E{length:.1f} F300\n")

        if action == "calibrate":
            if not (has_data and idle):
                return {"ok": False, "error": "calibration needs an idle printer"}
            return self._publish_section(
                "print", {"command": "calibration", "option": 2}, "calibrate"
            )

        return {"ok": False, "error": f"unknown action {action}"}
