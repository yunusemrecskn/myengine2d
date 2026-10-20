#!/usr/bin/env python3
"""Son Fener — bütün görselleri üretir (templates/sonfener/art/).

    python3 tools/sonfener/gen_art.py

Yalnız numpy kullanır; çıktı belirlenimlidir (sabit tohumlar). Görseller sanat
pikseliyle çizilip 2x büyütülür (pixel.py). Sprite sayfaları TEK SATIRDIR:
motor dokuları dikey çevirerek yüklediği için çok satırlı sayfada satır sırası
ters okunurdu.
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pixel import (Canvas, fbm, hexc, mix, radial_glow, sheet, upscale,  # noqa: E402
                   value_noise, write_png)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "templates", "sonfener", "art")


def save(name, canvas_or_array, scale=2):
    arr = canvas_or_array.a if isinstance(canvas_or_array, Canvas) else canvas_or_array
    write_png(os.path.join(OUT, name), upscale(arr, scale) if scale > 1 else arr)


# ══════════════════════════════════════════════════════════════════════════════
#  Oyuncu: kukuletalı fener bekçisi (24x24 sanat pikseli, sağa bakar)
# ══════════════════════════════════════════════════════════════════════════════
CLOAK = hexc("#2f4c7c")
CLOAK_L = hexc("#4a6fa8")
CLOAK_D = hexc("#1d2e4f")
HEM = hexc("#16233d")
FACE = hexc("#0c0a13")
EYE = hexc("#ffe7a3")
LEG = hexc("#1a1624")
BOOT = hexc("#2b2333")
BELT = hexc("#c4893c")


def draw_player(bob=0, lean=0, legs=((-2, 0), (2, 0)), flare=0, eyes="open",
                dash=False, squash=0, wall=False):
    c = Canvas(24, 24)
    hem_y = 20 + squash
    # Bacaklar (gövdenin arkasında kalır)
    for i, (dx, dy) in enumerate(legs):
        x = (10 if i == 0 else 13) + dx
        top = hem_y - 1
        bottom = 23 + dy
        c.rect(x, top, x + 1, bottom - 1, LEG)
        c.rect(x, bottom, x + 2 if i == 1 or dx >= 0 else x + 1, bottom, BOOT)
    body_top = 11 + bob + squash
    if dash:
        body = [(8 + lean, body_top), (16 + lean, body_top), (15 + lean, hem_y),
                (3, hem_y - 1), (5, body_top + 3)]
    else:
        body = [(8 + lean, body_top), (16 + lean, body_top), (17 + flare, hem_y),
                (7 - flare - (1 if wall else 0), hem_y)]
    c.poly(body, CLOAK)
    # Etek kıvrımı
    for x in range(int(7 - flare), int(18 + flare)):
        if c.get(x, hem_y - 1)[3] > 0 and (x + bob) % 3 == 0:
            c.px(x, hem_y - 1, CLOAK_D)
    # Kukuleta
    hx, hy = 12.5 + lean, 7.5 + bob + squash
    c.ellipse(hx, hy, 4.6, 4.4 - squash * 0.3, CLOAK)
    # Kukuletanın arkaya sarkan ucu
    tip = [(hx - 2.5, hy - 3.8), (hx - 6.8, hy - 1.2 + (1 if dash else 0)), (hx - 3.2, hy + 0.2)]
    c.poly(tip, CLOAK)
    # Yüz boşluğu ve gözler
    c.ellipse(hx + 1.7, hy + 1.0, 2.5, 2.1, FACE)
    ex, ey = int(hx + 1), int(hy + 0.5)
    if eyes == "open":
        c.px(ex, ey, EYE)
        c.px(ex + 2, ey, EYE)
    elif eyes == "x":
        for e in (ex, ex + 2):
            c.px(e, ey, hexc("#ff8a6a"))
    elif eyes == "closed":
        c.px(ex, ey + 1, hexc("#8a7a5a"))
        c.px(ex + 2, ey + 1, hexc("#8a7a5a"))
    # Kemer
    by = int(15 + bob + squash)
    for x in range(c.w):
        if c.get(x, by)[:3] == CLOAK[:3]:
            c.px(x, by, BELT)
    # Hacim: fener önde (sağda) → sağ üst kenar aydınlık, sol alt koyu
    c.shade_rim(CLOAK_L, HEM, light_dir=(1, -1))
    # Göz ve kemer gölgelenmesin
    if eyes == "open":
        c.px(ex, ey, EYE)
        c.px(ex + 2, ey, EYE)
    return c


def player_frames():
    f = []
    f.append(draw_player(bob=0))                                   # 0 bekleme
    f.append(draw_player(bob=1, eyes="open"))                      # 1 bekleme (nefes)
    run_legs = [((-3, 0), (2, -1)), ((-2, -1), (1, 0)), ((0, -2), (0, 0)),
                ((2, -1), (-3, 0)), ((1, 0), (-2, -1)), ((0, 0), (0, -2))]
    run_bob = [0, -1, -1, 0, -1, -1]
    for i in range(6):                                             # 2-7 koşu
        f.append(draw_player(bob=run_bob[i], lean=1, legs=run_legs[i], flare=i % 2))
    f.append(draw_player(bob=-1, legs=((0, -2), (1, -1)), flare=-1))      # 8 zıplama
    f.append(draw_player(bob=0, legs=((-1, 0), (2, 0)), flare=2))         # 9 düşüş
    f.append(draw_player(bob=0, lean=-1, legs=((-2, -1), (1, 0)), wall=True))  # 10 duvar
    f.append(draw_player(bob=0, lean=2, legs=((-3, -1), (-1, -1)), dash=True))  # 11 atılma
    f.append(draw_player(bob=1, lean=-1, eyes="x", legs=((-1, 0), (1, -1))))  # 12 hasar
    f.append(draw_player(squash=2, flare=2, legs=((-2, 0), (2, 0))))      # 13 iniş
    f.append(draw_player(bob=1, eyes="closed"))                    # 14 göz kırpma
    return f


def lantern():
    c = Canvas(8, 11)
    metal = hexc("#4b3b2c")
    metal_l = hexc("#7a6040")
    glass = hexc("#ffcf6e")
    core = hexc("#fff6cf")
    c.rect(3, 0, 4, 0, metal_l)
    c.px(2, 1, metal), c.px(5, 1, metal)
    c.rect(1, 2, 6, 2, metal_l)
    c.rect(1, 3, 6, 8, glass)
    c.rect(1, 3, 1, 8, metal)
    c.rect(6, 3, 6, 8, metal)
    c.rect(3, 4, 4, 7, core)
    c.px(2, 5, hexc("#ffe3a0")), c.px(5, 6, hexc("#ffe3a0"))
    c.rect(1, 9, 6, 9, metal_l)
    c.rect(2, 10, 5, 10, metal)
    return c


# ══════════════════════════════════════════════════════════════════════════════
#  Düşmanlar
# ══════════════════════════════════════════════════════════════════════════════
def shade_frame(i):
    c = Canvas(24, 24)
    base = hexc("#25173b", 235)
    light = hexc("#3d2766", 235)
    dark = hexc("#110a1d", 235)
    c.ellipse(12, 10, 7.2, 7.0, base)
    c.poly([(5, 10), (19, 10), (18, 16), (6, 16)], base)
    # Alttaki dalgalanan uzantılar
    for k, x0 in enumerate((7, 11.5, 16)):
        phase = i * math.pi / 2 + k * 1.7
        for y in range(15, 23):
            t = (y - 15) / 8.0
            w = 2.2 * (1 - t) + 0.4
            x = x0 + math.sin(phase + t * 3.0) * 1.6 * t
            a = int(235 * (1 - t * 0.6))
            for xx in range(int(x - w), int(x + w) + 1):
                c.px(xx, y, (base[0], base[1], base[2], a))
    c.shade_rim(light, dark, light_dir=(0, -1))
    return c


def shade_eyes():
    c = Canvas(24, 24)
    eye = hexc("#ff63d2")
    core = hexc("#ffd6f4")
    for x0, d in ((7, 1), (14, -1)):
        c.rect(x0, 9, x0 + 3, 11, eye)
        c.rect(x0 + (2 if d > 0 else 0), 8, x0 + (3 if d > 0 else 1), 8, eye)
        c.rect(x0 + 1, 10, x0 + 2, 10, core)
    return c


STONE = hexc("#565c70")
STONE_L = hexc("#7d86a0")
STONE_D = hexc("#353948")
CRYSTAL = hexc("#5ef2d6")
CRYSTAL_L = hexc("#c4fff2")


def beetle_frame(i, squashed=False):
    c = Canvas(24, 16)
    if squashed:
        c.ellipse(12, 13, 9.5, 2.6, STONE)
        c.rect(3, 13, 21, 15, STONE_D)
        c.px(11, 11, CRYSTAL), c.px(13, 12, CRYSTAL)
        c.shade_rim(STONE_L, STONE_D)
        return c
    # Bacaklar
    for k, x in enumerate((6, 11, 16)):
        lift = 1 if (i + k) % 2 == 0 else 0
        c.rect(x, 13 - lift, x, 15 - lift, STONE_D)
        c.px(x + 1, 15 - lift, STONE_D)
    # Kabuk (yarım kubbe)
    c.ellipse(11.5, 11, 8.8, 6.4, STONE)
    c.rect(2, 11, 21, 13, STONE)
    for y in range(14, 16):
        for x in range(c.w):
            if c.get(x, y)[:3] == STONE[:3]:
                c.px(x, y, (0, 0, 0, 0))
    # Kafa
    c.rect(19, 9, 22, 13, STONE_D)
    c.px(21, 10, hexc("#ffb347"))
    # Sırttaki kristal
    c.poly([(10.5, 5), (12, 1.5), (13.5, 5), (12, 6.5)], CRYSTAL)
    c.px(12, 3, CRYSTAL_L)
    # Kabuk çizgileri
    for x in (8, 15):
        for y in range(7, 13):
            if c.get(x, y)[:3] == STONE[:3]:
                c.px(x, y, STONE_D)
    c.shade_rim(STONE_L, STONE_D)
    c.poly([(10.5, 5), (12, 1.5), (13.5, 5), (12, 6.5)], CRYSTAL)
    c.px(12, 3, CRYSTAL_L)
    return c


# ══════════════════════════════════════════════════════════════════════════════
#  Toplanabilirler ve ışık kaynakları
# ══════════════════════════════════════════════════════════════════════════════
def spark_frame(i):
    c = Canvas(8, 8)
    gold = hexc("#ffcf4a")
    pale = hexc("#fff7cf")
    arm = [3, 2, 3, 1][i]
    for d in range(1, arm + 1):
        a = 255 if d < arm else 170
        for x, y in ((3 - d, 3), (4 + d, 4), (3, 3 - d), (4, 4 + d)):
            pass
        c.px(3 - d, 3, (gold[0], gold[1], gold[2], a)), c.px(3 - d, 4, (gold[0], gold[1], gold[2], a))
        c.px(4 + d, 3, (gold[0], gold[1], gold[2], a)), c.px(4 + d, 4, (gold[0], gold[1], gold[2], a))
        c.px(3, 3 - d, (gold[0], gold[1], gold[2], a)), c.px(4, 3 - d, (gold[0], gold[1], gold[2], a))
        c.px(3, 4 + d, (gold[0], gold[1], gold[2], a)), c.px(4, 4 + d, (gold[0], gold[1], gold[2], a))
    c.rect(3, 3, 4, 4, pale)
    if i in (1, 3):
        for x, y in ((2, 2), (5, 2), (2, 5), (5, 5)):
            c.px(x, y, hexc("#ffe08a", 200))
    return c


def flame_frame(i, w=8, h=12, colors=("#ff5a1f", "#ffa62b", "#fff0a0")):
    c = Canvas(w, h)
    outer, mid, core = (hexc(x) for x in colors)
    sway = [0, 1, 0, -1][i]
    cx = (w - 1) / 2.0
    for layer, col, shrink in ((0, outer, 0.0), (1, mid, 0.33), (2, core, 0.62)):
        top = 1 + shrink * h * 0.55 + (i % 2)
        for y in range(int(top), h):
            t = (y - top) / max(1.0, (h - top))
            width = (math.sin(min(t, 1.0) * math.pi * 0.85) * (cx + 0.6)) * (1.0 - shrink * 0.8)
            x_mid = cx + sway * (1 - t) * 1.2
            for x in range(int(round(x_mid - width)), int(round(x_mid + width)) + 1):
                if 0 <= x < w:
                    c.px(x, y, col)
    return c


def torch_sconce(lit):
    c = Canvas(8, 16)
    iron = hexc("#4a4552")
    iron_l = hexc("#6e6878")
    wood = hexc("#6b4a2e")
    c.rect(3, 4, 4, 13, wood)
    c.rect(1, 2, 6, 3, iron_l)
    c.rect(2, 4, 5, 4, iron)
    c.rect(2, 12, 5, 12, iron)
    c.rect(3, 13, 4, 15, iron)
    c.px(3, 1, iron), c.px(4, 1, iron)
    if not lit:
        c.px(3, 1, hexc("#7a2a10")), c.px(4, 1, hexc("#3a1a10"))
    return c


def glow():
    return radial_glow(64, power=2.2)


def crate():
    c = Canvas(16, 16)
    wood = hexc("#7c5534")
    wood_d = hexc("#5a3b22")
    wood_l = hexc("#9a6d43")
    metal = hexc("#8b90a0")
    c.rect(0, 0, 15, 15, wood)
    for y in (4, 8, 12):
        c.rect(1, y, 14, y, wood_d)
    c.rect(0, 0, 15, 1, wood_l)
    c.rect(0, 14, 15, 15, wood_d)
    c.rect(0, 0, 1, 15, wood_d)
    c.rect(14, 0, 15, 15, wood_d)
    c.line(2, 13, 13, 2, wood_d)
    c.line(2, 12, 12, 2, wood_l)
    for x, y in ((0, 0), (13, 0), (0, 13), (13, 13)):
        c.rect(x, y, x + 2, y + 2, metal)
        c.px(x + 1, y + 1, hexc("#c6cad6"))
    return c


def plate(pressed):
    c = Canvas(16, 4)
    stone = hexc("#5d6274")
    top = hexc("#8a90a6")
    rune = hexc("#5ef2d6") if pressed else hexc("#3a4052")
    y0 = 2 if pressed else 0
    c.rect(1, y0, 14, 3, stone)
    c.rect(1, y0, 14, y0, top)
    c.rect(6, y0 + 1, 9, y0 + 1, rune)
    c.rect(0, 3, 15, 3, hexc("#3a3e4c"))
    return c


def door():
    c = Canvas(16, 48)
    s = hexc("#4a4860")
    s_l = hexc("#66637f")
    s_d = hexc("#2c2a3c")
    c.rect(0, 0, 15, 47, s)
    for y in range(0, 48, 12):
        c.rect(0, y, 15, y, s_d)
        c.rect(0, y + 1, 15, y + 1, s_l)
    c.rect(0, 0, 0, 47, s_l)
    c.rect(15, 0, 15, 47, s_d)
    # Kapıdaki işaret
    rune = hexc("#2e2b40")
    c.rect(6, 18, 9, 29, rune)
    c.rect(4, 22, 11, 25, rune)
    c.px(7, 23, hexc("#5ef2d6")), c.px(8, 24, hexc("#5ef2d6"))
    return c


def spring(squashed):
    c = Canvas(16, 12)
    cap = hexc("#d4573c")
    cap_l = hexc("#f08a5c")
    cap_d = hexc("#8e3326")
    stem = hexc("#d9cba8")
    stem_d = hexc("#a8977a")
    if squashed:
        c.rect(5, 9, 10, 11, stem)
        c.ellipse(7.5, 9, 7.5, 2.6, cap)
        c.rect(0, 9, 15, 9, cap_d)
    else:
        c.rect(5, 6, 10, 11, stem)
        c.rect(5, 6, 5, 11, stem_d)
        c.ellipse(7.5, 5, 7.5, 4.5, cap)
        c.rect(0, 5, 15, 6, cap)
        c.rect(0, 7, 15, 7, cap_d)
    c.shade_rim(cap_l, None, light_dir=(0, -1))
    for x, y in ((4, 3), (10, 2), (12, 5)) if not squashed else ((4, 8), (11, 8)):
        c.px(x, y, hexc("#ffe2c6"))
    return c


def stone_slab(w, h, cracked=False, runes=False, seed=1):
    rng = np.random.default_rng(seed)
    c = Canvas(w, h)
    base = hexc("#5a5568")
    light = hexc("#857f98")
    dark = hexc("#34303f")
    c.rect(0, 0, w - 1, h - 1, base)
    c.rect(0, 0, w - 1, 0, light)
    c.rect(0, h - 1, w - 1, h - 1, dark)
    c.rect(0, 0, 0, h - 1, light)
    c.rect(w - 1, 0, w - 1, h - 1, dark)
    for _ in range(w // 3):
        x, y = rng.integers(1, w - 1), rng.integers(1, h - 1)
        c.px(x, y, mix(base, dark, 0.5))
    if cracked:
        x = w // 3
        for y in range(h):
            c.px(x + (y % 2), y, dark)
        x = 2 * w // 3
        for y in range(h // 2, h):
            c.px(x - (y % 2), y, dark)
    if runes:
        for x in range(4, w - 4, 6):
            c.px(x, h // 2, CRYSTAL)
            c.px(x + 1, h // 2, CRYSTAL)
    return c


def spikes():
    c = Canvas(16, 8)
    m = hexc("#8a92a6")
    m_l = hexc("#cfd6e6")
    m_d = hexc("#454b5c")
    for k in range(4):
        x0 = k * 4
        c.poly([(x0, 8), (x0 + 2, 0.5), (x0 + 4, 8)], m)
        c.line(x0 + 2, 1, x0 + 2, 7, m_l)
        c.line(x0 + 3, 4, x0 + 3, 7, m_d)
    return c


def plank():
    c = Canvas(16, 4)
    c.rect(0, 0, 15, 3, hexc("#7a5434"))
    c.rect(0, 0, 15, 0, hexc("#9e7048"))
    c.rect(0, 3, 15, 3, hexc("#4e331e"))
    c.px(3, 1, hexc("#3a2616")), c.px(12, 2, hexc("#3a2616"))
    return c


def spiked_ball():
    c = Canvas(16, 16)
    iron = hexc("#3b4050")
    iron_l = hexc("#6a7188")
    spike = hexc("#8a92a6")
    for a in range(8):
        ang = a * math.pi / 4
        c.line(7.5 + math.cos(ang) * 4, 7.5 + math.sin(ang) * 4,
               7.5 + math.cos(ang) * 7.4, 7.5 + math.sin(ang) * 7.4, spike)
    c.ellipse(7.5, 7.5, 5, 5, iron)
    c.shade_rim(iron_l, hexc("#22252f"))
    return c


def beacon(lit):
    c = Canvas(32, 48)
    st = hexc("#4b4a5e")
    st_l = hexc("#6e6c86")
    st_d = hexc("#2b2a38")
    # Kaide (üç basamak)
    c.rect(4, 42, 27, 47, st)
    c.rect(7, 37, 24, 41, st)
    c.rect(10, 33, 21, 36, st)
    for y in (42, 37, 33):
        c.rect(4 if y == 42 else (7 if y == 37 else 10), y,
               27 if y == 42 else (24 if y == 37 else 21), y, st_l)
    c.rect(4, 47, 27, 47, st_d)
    # Kristal
    if lit:
        edge, mid_c, core = hexc("#ff9a3a"), hexc("#ffd27a"), hexc("#fff8dc")
    else:
        edge, mid_c, core = hexc("#2b3650"), hexc("#3d4c6c"), hexc("#566b90")
    pts = [(16, 1), (22, 9), (21, 30), (16, 33), (11, 30), (10, 9)]
    c.poly(pts, edge)
    c.poly([(16, 4), (20, 10), (19, 28), (16, 30), (13, 28), (12, 10)], mid_c)
    c.poly([(16, 8), (18, 12), (17.5, 25), (16, 27), (14.5, 25), (14, 12)], core)
    c.line(16, 2, 16, 32, mix(core, edge, 0.3))
    return c


def app_icon():
    """Oyun simgesi (32x32 sanat pikseli, 8x büyütülür → 256 px): yanan fener kristali."""
    c = Canvas(32, 32)
    bg_top, bg_bot = hexc("#1b1830"), hexc("#0b0a14")
    for y in range(32):   # köşeleri yuvarlatılmış koyu kare
        for x in range(32):
            dx = max(0, max(3 - x, x - 28))
            dy = max(0, max(3 - y, y - 28))
            if dx * dx + dy * dy <= 9:
                c.px(x, y, mix(bg_top, bg_bot, y / 31))
    for r, a in ((13, 40), (10, 60), (7, 90)):   # sıcak ışık halesi
        c.ellipse(16, 15, r, r, hexc("#ff9a3a", a))
    st, st_l = hexc("#4b4a5e"), hexc("#6e6c86")
    c.rect(8, 27, 23, 28, st)
    c.rect(8, 27, 23, 27, st_l)
    c.rect(11, 24, 20, 26, st)
    c.rect(11, 24, 20, 24, st_l)
    edge, mid_c, core = hexc("#ff9a3a"), hexc("#ffd27a"), hexc("#fff8dc")
    c.poly([(16, 2), (21, 8), (20, 21), (16, 24), (12, 21), (11, 8)], edge)
    c.poly([(16, 5), (19, 9), (18, 20), (16, 22), (14, 20), (13, 9)], mid_c)
    c.poly([(16, 8), (17.5, 11), (17, 18), (16, 20), (15, 18), (14.5, 11)], core)
    return c


def ember_heart(i):
    return flame_frame(i, 10, 12, ("#ff3b1f", "#ff8c2a", "#fff1a8"))


# ══════════════════════════════════════════════════════════════════════════════
#  Tileset'ler: 16x16 sanat pikseli karolar, 8 sütun x 4 satır
#    0-15 : 4 bitlik komşuluk maskesi (1 K, 2 D, 4 G, 8 B dolu) → kenarlar
#    16-23: iç dolgu çeşitleri
#    24-31: süs (çarpışmasız katman): sarkıt, yosun, ot, çakıl, kristal, kök
# ══════════════════════════════════════════════════════════════════════════════
THEMES = {
    "cave": {
        "tones": ["#2b3450", "#3a4668", "#4c5a85", "#6172a2"],
        "top": ["#4f9a57", "#78c872", "#3a7444"],
        "edge": "#1a2033", "under": "#20283d",
    },
    "temple": {
        "tones": ["#34324a", "#45425f", "#57537a", "#6b6696"],
        "top": ["#8a86b0", "#b0acd2", "#6a6690"],
        "edge": "#1e1c2c", "under": "#25233a",
    },
    "ember": {
        "tones": ["#2c1e22", "#3c2a30", "#4e363c", "#62444a"],
        "top": ["#7a3a2c", "#ff8a3a", "#4e261e"],
        "edge": "#140c0e", "under": "#1c1214",
    },
}


def tile_base(theme, rng, variant):
    t = THEMES[theme]
    tones = [hexc(x) for x in t["tones"]]
    n = fbm(16, 16, rng, octaves=((8, 0.6), (4, 0.3), (2, 0.1)))
    c = Canvas(16, 16)
    if theme == "temple":
        # Tuğla örgüsü: 4 piksel yüksek sıralar, sıra aşırı kaydırma
        for y in range(16):
            row = y // 4
            off = 4 if row % 2 else 0
            for x in range(16):
                mortar = (y % 4 == 3) or ((x + off) % 8 == 7)
                if mortar:
                    c.px(x, y, tones[0])
                else:
                    k = 1 + int(n[y, x] * 2.6)
                    c.px(x, y, tones[min(k, 3)])
    else:
        for y in range(16):
            for x in range(16):
                k = int(n[y, x] * 3.99)
                c.px(x, y, tones[k])
        # Çatlaklar
        for _ in range(1 + variant % 2):
            x, y = rng.integers(2, 14), rng.integers(2, 14)
            for s in range(rng.integers(3, 6)):
                c.px(x, y, tones[0])
                x += rng.integers(-1, 2)
                y += 1
        if theme == "ember" and variant % 3 == 0:
            x, y = rng.integers(3, 13), rng.integers(3, 13)
            c.px(x, y, hexc("#a8381a"))
            c.px(x + 1, y, hexc("#ff7a2a"))
    return c


def tile_edges(c, theme, mask, rng):
    t = THEMES[theme]
    top_cols = [hexc(x) for x in t["top"]]
    edge = hexc(t["edge"])
    under = hexc(t["under"])
    n_open = not (mask & 1)
    e_open = not (mask & 2)
    s_open = not (mask & 4)
    w_open = not (mask & 8)
    r = 3
    for y in range(16):
        for x in range(16):
            # Dış köşe yuvarlatma
            corner = None
            if n_open and w_open and x < r and y < r:
                corner = (r, r)
            elif n_open and e_open and x > 15 - r and y < r:
                corner = (15 - r, r)
            elif s_open and w_open and x < r and y > 15 - r:
                corner = (r, 15 - r)
            elif s_open and e_open and x > 15 - r and y > 15 - r:
                corner = (15 - r, 15 - r)
            if corner and (x - corner[0]) ** 2 + (y - corner[1]) ** 2 > r * r + 1:
                c.px(x, y, (0, 0, 0, 0))
                c.a[y, x] = 0
                continue
            if w_open and x == 0 or e_open and x == 15:
                c.px(x, y, edge)
            elif w_open and x == 1 or e_open and x == 14:
                c.px(x, y, mix(c.get(x, y), edge, 0.45))
            if s_open and y == 15:
                c.px(x, y, edge)
            elif s_open and y == 14:
                c.px(x, y, under)
    if n_open:
        for x in range(16):
            if c.a[0, x, 3] == 0 and c.a[1, x, 3] == 0:
                continue
            depth = 2 + (1 if rng.random() < 0.35 else 0)
            for y in range(depth):
                if c.a[y, x, 3] == 0:
                    continue
                col = top_cols[1] if y == 0 else top_cols[0]
                if theme == "ember" and y == 0 and rng.random() < 0.55:
                    col = top_cols[0]
                c.px(x, y, col)
            if theme != "temple" and rng.random() < 0.18 and c.a[depth, x, 3]:
                c.px(x, depth, top_cols[2])   # sarkan yosun/kabuk
        if theme == "temple":
            for x in range(16):
                if c.a[2, x, 3]:
                    c.px(x, 2, top_cols[2])
    return c


def decor_tiles(theme, rng):
    t = THEMES[theme]
    tones = [hexc(x) for x in t["tones"]]
    top = [hexc(x) for x in t["top"]]
    out = []
    # 24 küçük sarkıt
    c = Canvas(16, 16)
    c.poly([(5, 0), (11, 0), (8.5, 9), (7.5, 9)], tones[2])
    c.line(7, 0, 8, 7, tones[3])
    out.append(c)
    # 25 büyük sarkıt
    c = Canvas(16, 16)
    c.poly([(2, 0), (14, 0), (9, 15.5), (7.5, 15.5)], tones[1])
    c.line(5, 0, 8, 12, tones[3])
    c.line(11, 0, 9, 10, tones[0])
    out.append(c)
    # 26 sarkan yosun/zincir
    c = Canvas(16, 16)
    if theme == "temple":
        for y in range(0, 16, 3):
            c.rect(7, y, 8, y + 1, hexc("#6a6878"))
            c.px(7, y + 2, hexc("#3e3c4a"))
    else:
        for x0 in (3, 7, 12):
            ln = rng.integers(5, 14)
            for y in range(ln):
                c.px(x0 + (1 if (y // 3) % 2 else 0), y, top[0] if y < ln - 2 else top[2])
    out.append(c)
    # 27 ot / kor filizi (zemin üstü)
    c = Canvas(16, 16)
    for x in range(1, 15):
        h = rng.integers(1, 6)
        col = top[1] if rng.random() < 0.5 else top[0]
        if theme == "ember":
            col = hexc("#ff8a3a") if rng.random() < 0.25 else hexc("#3a2420")
        for y in range(16 - h, 16):
            if rng.random() < 0.8:
                c.px(x, y, col)
    out.append(c)
    # 28 çakıl
    c = Canvas(16, 16)
    for _ in range(5):
        x, y = rng.integers(1, 14), rng.integers(12, 15)
        c.rect(x, y, x + 1, y + 1, tones[3])
        c.px(x, y, tones[2])
    out.append(c)
    # 29 kristal kümesi (ışık yayan süs)
    c = Canvas(16, 16)
    col = CRYSTAL if theme != "ember" else hexc("#ff9a3a")
    col_l = CRYSTAL_L if theme != "ember" else hexc("#ffe3a8")
    for x0, h in ((4, 8), (8, 12), (11, 6)):
        c.poly([(x0 - 1.5, 16), (x0, 16 - h), (x0 + 1.5, 16)], col)
        c.line(x0, 16 - h + 1, x0, 15, col_l)
    out.append(c)
    # 30 kökler
    c = Canvas(16, 16)
    root = hexc("#4a3a2a") if theme == "cave" else tones[3]
    x = 8
    for y in range(16):
        c.px(x, y, root)
        if y % 4 == 3:
            x += rng.integers(-1, 2)
            c.px(x + 2, y, root)
    out.append(c)
    # 31 kemik / kırık sütun parçası
    c = Canvas(16, 16)
    c.rect(4, 12, 11, 14, tones[3])
    c.rect(5, 11, 10, 11, tones[2])
    c.px(6, 13, tones[1])
    out.append(c)
    return out


def tileset(theme, seed):
    rng = np.random.default_rng(seed)
    tiles = []
    for mask in range(16):
        tiles.append(tile_edges(tile_base(theme, rng, mask), theme, mask, rng))
    for v in range(8):
        tiles.append(tile_base(theme, rng, v + 16))
    tiles.extend(decor_tiles(theme, rng))
    # 32-39: derin iç dolgu (koyu), 40-47: orta derinlik
    for factor in (0.55, 0.76):
        for v in range(8):
            c = tile_base(theme, rng, v + 40)
            c.a[:, :, :3] = (c.a[:, :, :3].astype(float) * factor).astype(np.uint8)
            tiles.append(c)
    atlas = Canvas(16 * 8, 16 * 6)
    for i, t in enumerate(tiles):
        atlas.blit(t, (i % 8) * 16, (i // 8) * 16)
    return atlas


def write_terrain(name):
    """Kenar 16 terrain'i: maske m (K=1 D=2 G=4 B=8) → karo m+1; dolu karonun
    8 çeşidi 17-24 (level_kit.tilemap_solid ile aynı kural). Derindeki koyu iç
    dolgu (33-48) elle konan dolu karodur: komşuda kaya sayılır. Scene/Autotile.h."""
    import json
    tiles = {str(m): [m + 1] for m in range(15)}
    tiles["15"] = list(range(17, 25))
    doc = {"format": 1, "terrains": [{"name": "Kaya", "mode": "sides", "tiles": tiles,
                                      "extraFull": list(range(33, 49))}]}
    with open(os.path.join(OUT, name), "w", encoding="utf-8") as fh:
        json.dump(doc, fh, ensure_ascii=False, indent=2)
        fh.write("\n")


def backwall(theme, seed):
    """Mabet içi arka duvar (çarpışmasız, koyu) — 8 karoluk tek satır."""
    rng = np.random.default_rng(seed)
    atlas = Canvas(16 * 8, 16)
    for v in range(8):
        c = tile_base(theme, rng, v)
        c.a[:, :, :3] = (c.a[:, :, :3].astype(float) * 0.55).astype(np.uint8)
        if v == 7:   # sütun
            c.rect(5, 0, 10, 15, hexc("#2a2838"))
            c.rect(5, 0, 5, 15, hexc("#3a3850"))
        atlas.blit(c, v * 16, 0)
    return atlas


# ══════════════════════════════════════════════════════════════════════════════
#  Arka planlar (parallax): 640x360 sanat → 1280x720, yatayda döşenir
# ══════════════════════════════════════════════════════════════════════════════
def silhouette_heights(w, rng, base, amp, cell, spikes_n=0, spike_h=0):
    n = value_noise(w, 1, cell, rng)[0]
    h = base + n * amp
    for _ in range(spikes_n):
        x = rng.integers(0, w)
        width = rng.integers(6, 18)
        hh = rng.integers(spike_h // 2, spike_h)
        for dx in range(-width, width + 1):
            xx = (x + dx) % w
            h[xx] = max(h[xx], base + hh * (1 - abs(dx) / (width + 1)) ** 1.5)
    return h


def bg_layer(theme, layer, seed):
    rng = np.random.default_rng(seed)
    W, H = 640, 360
    img = np.zeros((H, W, 4), dtype=np.uint8)
    if layer == 0:
        # Uzak katman: gradyan + silüetler (opak)
        if theme == "ember":
            top, bot = np.array(hexc("#0b0507")[:3]), np.array(hexc("#2a0e08")[:3])
            sil = np.array(hexc("#160a0b")[:3])
        elif theme == "temple":
            top, bot = np.array(hexc("#05060d")[:3]), np.array(hexc("#0c1222")[:3])
            sil = np.array(hexc("#10162a")[:3])
        else:
            top, bot = np.array(hexc("#04050b")[:3]), np.array(hexc("#0a0f1e")[:3])
            sil = np.array(hexc("#0f1528")[:3])
        for y in range(H):
            t = y / (H - 1)
            img[y, :, :3] = (top * (1 - t) + bot * t).astype(np.uint8)
        img[:, :, 3] = 255
        ceil = silhouette_heights(W, rng, 30, 50, 40, spikes_n=26, spike_h=120)
        floor = silhouette_heights(W, rng, 40, 40, 32, spikes_n=18, spike_h=90)
        for x in range(W):
            img[: int(ceil[x]), x, :3] = sil
            img[H - int(floor[x]):, x, :3] = sil
        if theme == "temple":
            # Uzak kemerler ve sütunlar
            for cx in range(40, W, 160):
                for y in range(90, H - 40):
                    for x in range(cx - 10, cx + 10):
                        img[y, x % W, :3] = sil
                for a in range(0, 180):
                    ang = math.radians(a)
                    for r in range(60, 72):
                        x = int(cx + 80 + math.cos(ang) * r)
                        y = int(170 - math.sin(ang) * r)
                        if 0 <= y < H:
                            img[y, x % W, :3] = sil
        if theme == "ember":
            # Uzak lav şelaleleri
            for cx in rng.integers(0, W, 4):
                for y in range(int(ceil[cx % W]), H):
                    t = y / H
                    for dx in range(-3, 4):
                        fall = 1.0 - abs(dx) / 4.0
                        col = np.array([255, 110 + int(60 * (1 - t)), 40]) * (0.12 + 0.12 * t) * fall
                        img[y, (cx + dx) % W, :3] = np.minimum(255, img[y, (cx + dx) % W, :3] + col).astype(np.uint8)
    else:
        # Yakın katman: daha açık silüetler, arası saydam
        if theme == "ember":
            sil = hexc("#24141a")
        elif theme == "temple":
            sil = hexc("#171d36")
        else:
            sil = hexc("#141b33")
        ceil = silhouette_heights(W, rng, 10, 30, 24, spikes_n=14, spike_h=150)
        floor = silhouette_heights(W, rng, 20, 30, 20, spikes_n=10, spike_h=110)
        for x in range(W):
            img[: int(ceil[x]), x] = sil
            img[H - int(floor[x]):, x] = sil
        if theme == "temple":
            for cx in range(80, W, 220):
                img[60:H, cx - 14: cx + 14] = sil
                img[60:72, cx - 22: cx + 22] = sil
        if theme == "ember":
            # Bazalt sütunlar: koyu ve kapaksız (ön plandaki basamaklarla karışmasın)
            for cx in range(30, W, 90):
                hh = rng.integers(80, 200)
                img[H - hh:, cx: cx + 18] = hexc("#1c0f13")
    return upscale(img, 2)


def light_shaft():
    """Yukarıdan inen soluk ışık huzmesi (toplamalı sprite)."""
    W, H = 64, 256
    img = np.zeros((H, W, 4), dtype=np.uint8)
    for y in range(H):
        t = y / (H - 1)
        for x in range(W):
            u = abs((x + 0.5) / W - 0.5) * 2
            a = (1 - u) ** 2 * (1 - t) ** 1.4
            img[y, x] = (255, 236, 200, int(a * 90))
    return img


def gradient_tex(c_top, c_bot, w=16, h=64):
    img = np.zeros((h, w, 4), dtype=np.uint8)
    a, b = np.array(hexc(c_top)), np.array(hexc(c_bot))
    for y in range(h):
        t = y / (h - 1)
        img[y, :] = (a * (1 - t) + b * t).astype(np.uint8)
    return img


# ══════════════════════════════════════════════════════════════════════════════
#  Arayüz simgeleri
# ══════════════════════════════════════════════════════════════════════════════
def flame_icon(full):
    c = flame_frame(0, 12, 14) if full else Canvas(12, 14)
    if not full:
        f = flame_frame(0, 12, 14, ("#3a3448", "#2c2838", "#463f58"))
        c.blit(f, 0, 0)
    return c


def vignette_spot():
    """Ölüm/hasar ekranı için kırmızı kenar (ekran boyutuna gerilir)."""
    W, H = 128, 72
    img = np.zeros((H, W, 4), dtype=np.uint8)
    for y in range(H):
        for x in range(W):
            dx = (x + 0.5) / W - 0.5
            dy = (y + 0.5) / H - 0.5
            d = math.sqrt(dx * dx * 1.2 + dy * dy * 2.0) * 1.6
            a = max(0.0, min(1.0, (d - 0.45) / 0.55)) ** 1.5
            img[y, x] = (120, 10, 20, int(a * 255))
    return img


def main():
    os.makedirs(OUT, exist_ok=True)
    # Oyuncu
    pf = player_frames()
    save("player.png", sheet(pf))
    save("lantern.png", lantern())
    # Düşmanlar
    save("shade.png", sheet([shade_frame(i) for i in range(4)]))
    save("shade_eyes.png", shade_eyes())
    save("beetle.png", sheet([beetle_frame(i) for i in range(4)] + [beetle_frame(0, True)]))
    # Nesneler
    save("spark.png", sheet([spark_frame(i) for i in range(4)]))
    save("ember.png", sheet([ember_heart(i) for i in range(4)]))
    save("flame.png", sheet([flame_frame(i) for i in range(4)]))
    save("torch.png", torch_sconce(False))
    save("torch_lit.png", torch_sconce(True))
    write_png(os.path.join(OUT, "glow.png"), glow())
    save("crate.png", crate())
    save("plate.png", sheet([plate(False), plate(True)]))
    save("door.png", door())
    save("spring.png", sheet([spring(False), spring(True)]))
    save("falling.png", stone_slab(32, 8, cracked=True, seed=3))
    save("mover.png", stone_slab(48, 8, runes=True, seed=4))
    save("spikes.png", spikes())
    save("plank.png", plank())
    save("ball.png", spiked_ball())
    save("beacon.png", beacon(False))
    save("beacon_lit.png", beacon(True))
    # Tileset'ler (+ editörün terrain fırçası için kenar kuralı: tiles_<tema>.tileset.json)
    for i, theme in enumerate(("cave", "temple", "ember")):
        save(f"tiles_{theme}.png", tileset(theme, 100 + i))
        write_terrain(f"tiles_{theme}.tileset.json")
    save("backwall_temple.png", backwall("temple", 77))
    # Arka planlar
    for i, theme in enumerate(("cave", "temple", "ember")):
        write_png(os.path.join(OUT, f"bg_{theme}_far.png"), bg_layer(theme, 0, 200 + i))
        write_png(os.path.join(OUT, f"bg_{theme}_near.png"), bg_layer(theme, 1, 300 + i))
    write_png(os.path.join(OUT, "shaft.png"), light_shaft())
    write_png(os.path.join(OUT, "water.png"), gradient_tex("#1d5a6e", "#061822"))
    write_png(os.path.join(OUT, "lava.png"), gradient_tex("#ffd26a", "#c8300f"))
    write_png(os.path.join(OUT, "fade.png"), vignette_spot())
    # Arayüz
    save("ui_spark.png", spark_frame(0))
    save("ui_flame.png", flame_icon(True))
    save("ui_flame_empty.png", flame_icon(False))
    save("icon.png", app_icon(), scale=8)   # project.json game.icon (pencere + uygulama simgesi)
    print("görseller:", OUT)


if __name__ == "__main__":
    main()
