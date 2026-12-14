#!/usr/bin/env python3
"""Headless check of the HomeCtl screencast without a browser.

Connects to the websocket, paints the received rectangles, optionally taps
or swipes, then writes the screen to a PNG. Stdlib only.

  python3 scripts/ws_probe.py --url ws://127.0.0.1:10800/ws --png /tmp/out.png
  python3 scripts/ws_probe.py --swipe-left
"""
import argparse
import base64
import json
import os
import select
import socket
import struct
import time
import zlib

GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class WS:
    def __init__(self, url):
        assert url.startswith("ws://"), "only ws:// supported"
        hostport, path = url[5:].split("/", 1)
        host, _, port = hostport.partition(":")
        self.sock = socket.create_connection((host, int(port or 80)), timeout=5)
        key = base64.b64encode(os.urandom(16))
        req = (
            f"GET /{path} HTTP/1.1\r\nHost: {hostport}\r\nUpgrade: websocket\r\n"
            f"Connection: Upgrade\r\nSec-WebSocket-Key: {key.decode()}\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n"
        )
        self.sock.sendall(req.encode())
        resp = b""
        while b"\r\n\r\n" not in resp:
            resp += self.sock.recv(4096)
        assert b"101" in resp.split(b"\r\n")[0], resp
        head, _, rest = resp.partition(b"\r\n\r\n")
        self.buf = rest  # a frame may share the segment with the handshake

    def fill(self, timeout):
        r, _, _ = select.select([self.sock], [], [], timeout)
        if not r:
            return False
        chunk = self.sock.recv(65536)
        if not chunk:
            raise EOFError
        self.buf += chunk
        return True

    def parse(self):
        """Return (opcode, payload) for one complete frame, or None."""
        if len(self.buf) < 2:
            return None
        op = self.buf[0] & 0x0F
        ln = self.buf[1] & 0x7F
        pos = 2
        if ln == 126:
            if len(self.buf) < 4:
                return None
            ln = struct.unpack(">H", self.buf[2:4])[0]
            pos = 4
        elif ln == 127:
            if len(self.buf) < 10:
                return None
            ln = struct.unpack(">Q", self.buf[2:10])[0]
            pos = 10
        if len(self.buf) < pos + ln:
            return None
        payload = self.buf[pos:pos + ln]
        self.buf = self.buf[pos + ln:]
        return op, payload

    def send(self, payload, opcode=2):
        mask = os.urandom(4)
        n = len(payload)
        hdr = bytes([0x80 | opcode])
        if n < 126:
            hdr += bytes([0x80 | n])
        elif n < 65536:
            hdr += bytes([0x80 | 126]) + struct.pack(">H", n)
        else:
            hdr += bytes([0x80 | 127]) + struct.pack(">Q", n)
        body = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(hdr + mask + body)

    def touch(self, x, y, pressed):
        self.send(bytes([1]) + struct.pack("<HHB", x, y, 1 if pressed else 0))


def write_png(path, w, h, rgb565):
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        base = y * w * 2
        for x in range(w):
            i = base + x * 2
            v = rgb565[i] | rgb565[i + 1] << 8
            r = (v >> 11) & 0x1F
            g = (v >> 5) & 0x3F
            b = v & 0x1F
            rows += bytes([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)])

    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 6))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="ws://127.0.0.1:10800/ws")
    ap.add_argument("--png", default="/tmp/homectl.png")
    ap.add_argument("--swipe-left", type=int, default=0, help="number of left swipes")
    ap.add_argument("--tap", action="append", default=[], help="tap at 'fx,fy' (0..1 of the screen)")
    ap.add_argument("--drag", action="append", default=[],
                    help="drag at 'fx1,fy1,fx2,fy2' (0..1 of the screen)")
    ap.add_argument("--hold", action="store_true",
                    help="leave the finger down after the last drag (capture mid-gesture)")
    ap.add_argument("--wait", type=float, default=0.0, help="extra seconds to keep reading before the png")
    ap.add_argument("--settle", type=float, default=0.6)
    args = ap.parse_args()

    ws = WS(args.url)
    w = h = 0
    fb = b""
    frames = 0
    first = None
    last_frame_at = time.time()

    def pump(seconds, action=None):
        nonlocal fb, frames, first, last_frame_at, w, h
        end = time.time() + seconds
        acted = False
        while time.time() < end:
            if action and not acted and time.time() > (end - seconds / 2):
                action()
                acted = True
            ws.fill(0.02)
            msg = ws.parse()
            if msg is None:
                continue
            op, data = msg
            if op == 1:
                m = json.loads(data)
                w, h = m["w"], m["h"]
                fb = bytearray(w * h * 2)
            elif op == 2:
                if len(data) < 9:
                    raise SystemExit(f"bad frame: op={op} len={len(data)} {data[:32]!r}")
                t, x, y, rw, rh = struct.unpack("<BHHHH", data[:9])
                assert t == 1, t
                assert x + rw <= w and y + rh <= h, (x, y, rw, rh, w, h)
                row = rw * 2
                for r in range(rh):
                    dst = ((y + r) * w + x) * 2
                    fb[dst:dst + row] = data[9 + r * row:9 + (r + 1) * row]
                frames += 1
                if frames == 1:
                    first = time.time()
                last_frame_at = time.time()

    pump(args.settle)
    base_frames = frames
    nonzero = sum(1 for b in fb if b)
    print(f"size={w}x{h} frames={frames} nonzero_bytes={nonzero}")
    assert w > 0 and h > 0, "no hello message"
    assert nonzero > (w * h * 2) // 100, "screen looks empty"

    for _ in range(args.swipe_left):
        # middle of the screen, swipe from right to left in ~10 steps
        y = h // 2
        ws.touch(int(w * 0.85), y, True)
        time.sleep(0.04)
        for i in range(1, 11):
            ws.touch(int(w * (0.85 - 0.6 * i / 10)), y, True)
            time.sleep(0.04)
            pump(0.01)
        ws.touch(int(w * 0.25), y, False)
        pump(args.settle)
        print(f"after swipe frames={frames} (+{frames - base_frames})")
        assert frames > base_frames, "no frames received while swiping"

    for spec in args.drag:
        fx1, fy1, fx2, fy2 = (float(v) for v in spec.split(","))
        ws.touch(int(w * fx1), int(h * fy1), True)
        time.sleep(0.05)
        for i in range(1, 11):
            t = i / 10
            ws.touch(int(w * (fx1 + (fx2 - fx1) * t)), int(h * (fy1 + (fy2 - fy1) * t)), True)
            time.sleep(0.04)
            pump(0.01)
        if not args.hold:
            ws.touch(int(w * fx2), int(h * fy2), False)
        pump(args.settle)
        print(f"dragged {spec}{' (held)' if args.hold else ''} frames={frames}")

    for spec in args.tap:
        fx, fy = (float(v) for v in spec.split(","))
        ws.touch(int(w * fx), int(h * fy), True)
        time.sleep(0.08)
        ws.touch(int(w * fx), int(h * fy), False)
        pump(0.5)
        print(f"tapped {fx},{fy} frames={frames}")

    if args.wait:
        pump(args.wait)
    write_png(args.png, w, h, fb)
    print(f"png={args.png}")
    print("WS PROBE OK")


if __name__ == "__main__":
    main()
