"""Son Fener görsel araçları: küçük bir piksel tuvali ve PNG yazıcı (yalnız numpy).

Bütün görseller "sanat pikseli" boyutunda çizilir ve 2x büyütülerek yazılır:
oyunda her sanat pikseli 2x2 ekran pikselidir (karo 16 → 32 px).
"""
import math
import os
import struct
import zlib

import numpy as np

SCALE = 2


def hexc(s, a=255):
    s = s.lstrip("#")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16), a)


def mix(c1, c2, t):
    return tuple(int(round(c1[i] + (c2[i] - c1[i]) * t)) for i in range(4))


def write_png(path, img):
    """img: HxWx4 uint8, satır 0 = üst."""
    img = np.ascontiguousarray(img, dtype=np.uint8)
    h, w = img.shape[:2]
    raw = b"".join(b"\x00" + img[y].tobytes() for y in range(h))

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


def upscale(img, k=SCALE):
    return np.repeat(np.repeat(img, k, axis=0), k, axis=1)


class Canvas:
    """RGBA tuval; (0,0) sol üst, y aşağı."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.a = np.zeros((h, w, 4), dtype=np.uint8)

    def px(self, x, y, c):
        x, y = int(round(x)), int(round(y))
        if 0 <= x < self.w and 0 <= y < self.h:
            if len(c) == 4 and c[3] < 255 and self.a[y, x, 3] > 0:
                t = c[3] / 255.0
                base = self.a[y, x].astype(float)
                self.a[y, x, :3] = (base[:3] * (1 - t) + np.array(c[:3]) * t).astype(np.uint8)
                self.a[y, x, 3] = max(self.a[y, x, 3], c[3])
            else:
                self.a[y, x] = c

    def get(self, x, y):
        if 0 <= x < self.w and 0 <= y < self.h:
            return tuple(int(v) for v in self.a[y, x])
        return (0, 0, 0, 0)

    def rect(self, x0, y0, x1, y1, c):
        """Kapalı aralık [x0,x1] x [y0,y1]."""
        for y in range(int(y0), int(y1) + 1):
            for x in range(int(x0), int(x1) + 1):
                self.px(x, y, c)

    def ellipse(self, cx, cy, rx, ry, c):
        for y in range(int(cy - ry - 1), int(cy + ry + 2)):
            for x in range(int(cx - rx - 1), int(cx + rx + 2)):
                dx = (x + 0.5 - cx) / max(rx, 0.01)
                dy = (y + 0.5 - cy) / max(ry, 0.01)
                if dx * dx + dy * dy <= 1.0:
                    self.px(x, y, c)

    def poly(self, pts, c):
        """Doldurulmuş çokgen (piksel merkezleri içerideyse)."""
        ys = [p[1] for p in pts]
        for y in range(int(math.floor(min(ys))), int(math.ceil(max(ys))) + 1):
            yc = y + 0.5
            xs = []
            n = len(pts)
            for i in range(n):
                x0, y0 = pts[i]
                x1, y1 = pts[(i + 1) % n]
                if (y0 <= yc < y1) or (y1 <= yc < y0):
                    xs.append(x0 + (yc - y0) * (x1 - x0) / (y1 - y0))
            xs.sort()
            for i in range(0, len(xs) - 1, 2):
                for x in range(int(math.ceil(xs[i] - 0.5)), int(math.floor(xs[i + 1] - 0.5)) + 1):
                    self.px(x, y, c)

    def line(self, x0, y0, x1, y1, c):
        steps = int(max(abs(x1 - x0), abs(y1 - y0))) + 1
        for i in range(steps + 1):
            t = i / max(steps, 1)
            self.px(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, c)

    def outline(self, c, only_empty=True):
        """Opak piksellerin çevresine 1 piksel çerçeve."""
        alpha = self.a[:, :, 3] > 0
        grown = alpha.copy()
        grown[1:, :] |= alpha[:-1, :]
        grown[:-1, :] |= alpha[1:, :]
        grown[:, 1:] |= alpha[:, :-1]
        grown[:, :-1] |= alpha[:, 1:]
        edge = grown & ~alpha
        self.a[edge] = c

    def shade_rim(self, light, dark, light_dir=(-1, -1)):
        """Üst-sol kenara açık, alt-sağ kenara koyu ton (hacim hissi)."""
        alpha = self.a[:, :, 3] > 0
        lx, ly = light_dir
        out = self.a.copy()
        for y in range(self.h):
            for x in range(self.w):
                if not alpha[y, x]:
                    continue
                nx, ny = x + lx, y + ly
                if not (0 <= nx < self.w and 0 <= ny < self.h) or not alpha[ny, nx]:
                    if light is not None:
                        out[y, x, :3] = np.array(light[:3])
                    continue
                fx, fy = x - lx, y - ly
                if not (0 <= fx < self.w and 0 <= fy < self.h) or not alpha[fy, fx]:
                    if dark is not None:
                        out[y, x, :3] = np.array(dark[:3])
        self.a = out

    def blit(self, other, ox, oy):
        for y in range(other.h):
            for x in range(other.w):
                c = tuple(int(v) for v in other.a[y, x])
                if c[3] > 0:
                    self.px(ox + x, oy + y, c)

    def flipped(self):
        c = Canvas(self.w, self.h)
        c.a = self.a[:, ::-1].copy()
        return c


def sheet(frames):
    """Kareleri tek satırda yan yana dizer."""
    h = max(f.h for f in frames)
    w = sum(f.w for f in frames)
    out = Canvas(w, h)
    x = 0
    for f in frames:
        out.blit(f, x, h - f.h)
        x += f.w
    return out


def value_noise(w, h, cell, rng, tile=True):
    """Döşenebilir değer gürültüsü (0..1)."""
    gw, gh = max(1, w // cell), max(1, h // cell)
    grid = rng.random((gh + 1, gw + 1))
    if tile:
        grid[gh, :] = grid[0, :]
        grid[:, gw] = grid[:, 0]
    ys = np.linspace(0, gh, h, endpoint=False)
    xs = np.linspace(0, gw, w, endpoint=False)
    y0 = np.floor(ys).astype(int)
    x0 = np.floor(xs).astype(int)
    ty = ys - y0
    tx = xs - x0
    ty = ty * ty * (3 - 2 * ty)
    tx = tx * tx * (3 - 2 * tx)
    a = grid[y0][:, x0]
    b = grid[y0][:, x0 + 1]
    c = grid[y0 + 1][:, x0]
    d = grid[y0 + 1][:, x0 + 1]
    top = a + (b - a) * tx[None, :]
    bot = c + (d - c) * tx[None, :]
    return top + (bot - top) * ty[:, None]


def fbm(w, h, rng, octaves=((8, 0.6), (4, 0.3), (2, 0.1))):
    out = np.zeros((h, w))
    for cell, amp in octaves:
        out += value_noise(w, h, cell, rng) * amp
    return out / sum(a for _, a in octaves)


def radial_glow(size, power=2.0):
    """Yumuşak radyal parıltı (beyaz, alfa düşer) — piksel sanatı değil."""
    img = np.zeros((size, size, 4), dtype=np.uint8)
    c = (size - 1) / 2.0
    yy, xx = np.mgrid[0:size, 0:size]
    d = np.sqrt((xx - c) ** 2 + (yy - c) ** 2) / c
    a = np.clip(1.0 - d, 0, 1) ** power
    img[:, :, :3] = 255
    img[:, :, 3] = (a * 255).astype(np.uint8)
    return img
