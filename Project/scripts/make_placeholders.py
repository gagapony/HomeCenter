#!/usr/bin/env python3
"""Generates the placeholder page images in assets/ (stdlib only).

Replace assets/pageN.png with your own design at any time: the app decodes
png/jpg at runtime and scales it into the card. Rerun this only if you want the
placeholder back.
"""
import os
import struct
import zlib

W, H = 800, 480

DIGITS = {
    "1": ["..#..", "##...", "..#..", "..#..", "..#..", "..#..", ".###."],
    "2": [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    "3": ["####.", "....#", "....#", ".###.", "....#", "....#", "####."],
    "4": ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    "5": ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
}

# per page accent colour (r, g, b) and label
PAGES = [
    ((59, 130, 246), "1"),   # 智能家居
    ((34, 197, 94), "2"),    # 3D 打印机
    ((168, 85, 247), "3"),   # 软路由
    ((245, 158, 11), "4"),   # AI
    ((148, 163, 184), "5"),  # 设置
]


class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = bytearray(w * h * 3)

    def put(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.px[i], self.px[i + 1], self.px[i + 2] = c

    def blend(self, x, y, c, a):
        if not (0 <= x < self.w and 0 <= y < self.h):
            return
        i = (y * self.w + x) * 3
        for k in range(3):
            self.px[i + k] = int(self.px[i + k] * (1 - a) + c[k] * a)

    def rect(self, x0, y0, x1, y1, c, a=1.0):
        for y in range(max(0, y0), min(self.h, y1)):
            for x in range(max(0, x0), min(self.w, x1)):
                self.blend(x, y, c, a)

    def rounded(self, x0, y0, x1, y1, r, c, a=1.0):
        for y in range(max(0, y0), min(self.h, y1)):
            for x in range(max(0, x0), min(self.w, x1)):
                cx = min(max(x, x0 + r), x1 - 1 - r)
                cy = min(max(y, y0 + r), y1 - 1 - r)
                if (x - cx) ** 2 + (y - cy) ** 2 <= r * r:
                    self.blend(x, y, c, a)

    def glyph(self, ch, x, y, scale, c):
        rows = DIGITS[ch]
        for gy, row in enumerate(rows):
            for gx, bit in enumerate(row):
                if bit == "#":
                    self.rect(x + gx * scale, y + gy * scale,
                              x + (gx + 1) * scale, y + (gy + 1) * scale, c)

    def png(self, path):
        raw = bytearray()
        stride = self.w * 3
        for y in range(self.h):
            raw.append(0)
            raw += self.px[y * stride:(y + 1) * stride]

        def chunk(tag, data):
            c = tag + data
            return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c))

        out = b"\x89PNG\r\n\x1a\n"
        out += chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0))
        out += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
        out += chunk(b"IEND", b"")
        with open(path, "wb") as f:
            f.write(out)


def page(accent, label, path):
    cv = Canvas(W, H)
    # vertical gradient backdrop
    for y in range(H):
        t = y / H
        base = (int(18 - 8 * t), int(22 - 9 * t), int(28 - 10 * t))
        cv.rect(0, y, W, y + 1, base)
    # soft accent glow behind the number
    for r in range(240, 0, -4):
        cv.rounded(W // 2 - r, H // 2 - r, W // 2 + r, H // 2 + r, r, accent,
                   0.006 * (1 - r / 240))
    # content blocks (fake widgets)
    cv.rounded(60, 60, 380, 170, 22, accent, 0.16)
    cv.rounded(60, 200, 740, 300, 22, (255, 255, 255), 0.05)
    cv.rounded(60, 330, 460, 420, 22, (255, 255, 255), 0.04)
    cv.rounded(500, 330, 740, 420, 22, accent, 0.22)
    # page number
    cv.glyph(label, 700, 40, 14, accent)
    # thin accent rule + grid dots
    cv.rect(60, 315, 740, 316, accent, 0.35)
    for x in range(60, 740, 40):
        for y in range(440, 444):
            cv.blend(x, y, accent, 0.25)
    cv.png(path)


def main():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(here, "assets")
    os.makedirs(out, exist_ok=True)
    for i, (accent, label) in enumerate(PAGES, start=1):
        path = os.path.join(out, f"page{i}.png")
        page(accent, label, path)
        print("wrote", path)


if __name__ == "__main__":
    main()
