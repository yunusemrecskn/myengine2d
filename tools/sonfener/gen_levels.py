#!/usr/bin/env python3
"""Son Fener — prefab'ları ve bütün sahneleri üretir (templates/sonfener/).

    python3 tools/sonfener/gen_levels.py [--preview <klasör>]

Bölümler level_kit.Level tanım diliyle yazılır; her bölümün yerleşim önizlemesi
--preview ile PNG olarak çıkarılabilir (tasarımı göz ile denetlemek için).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prefabs  # noqa: E402
import screens  # noqa: E402
from level_kit import Level, write_scene  # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
                    "templates", "sonfener")


# ══════════════════════════════════════════════════════════════════════════════
#  Bölüm 1 — Fısıldayan Mağara (öğretici)
# ══════════════════════════════════════════════════════════════════════════════
def level1():
    L = Level("Level1", "Level1.json", 192, 30, "cave", "BOLUM1_AD", "BOLUM1_ALT", "Level2.json",
              "music/magara.mp3", seed=11)
    # ── Mağara ağzı: yürü, zıpla ────────────────────────────────────────
    L.room(2, 33, 8, 22)
    L.solid(16, 21, 19, 21)                 # 1 karoluk basamak
    L.air(24, 22, 26, 24)                   # sığ çukur (dikensiz)
    # ── Yüksek basamak ve dikenli çukur ─────────────────────────────────
    L.room(34, 44, 8, 19)
    L.room(45, 49, 8, 27)
    L.room(50, 62, 8, 19)
    # ── Duvar bacası: iki duvar arasında yukarı ─────────────────────────
    L.air(63, 16, 63, 18)                   # bacanın girişi
    L.air(64, 3, 67, 18)
    # ── Üst koridor ─────────────────────────────────────────────────────
    L.air(68, 2, 107, 6)
    # ── Atılma boşluğu: dikenli derin yarık ─────────────────────────────
    L.air(108, 2, 114, 26)
    L.air(115, 2, 119, 6)
    # ── Gölge mağarası ──────────────────────────────────────────────────
    L.room(120, 171, 4, 18)
    # ── Son: yukarı atılmayla çıkılan duvar, Işık Taşı ──────────────────
    L.room(172, 190, 3, 12)
    L.roughen(2, 62)
    L.roughen(122, 168)

    L.put("player", 5, 21)
    L.put("torch", 31, 21)
    L.put("torch", 101, 6)
    L.put("torch", 123, 17)
    L.put("hint", 8, 17, key="HINT_YURU")
    L.put("hint", 18, 16, key="HINT_ZIPLA")
    L.put("hint", 31, 16, key="HINT_MESALE")
    L.put("hint", 40, 14, key="HINT_YUKSEK")
    L.put("hint", 55, 14, key="HINT_BOCEK")
    L.put("hint", 61, 13, key="HINT_DUVAR")
    L.put("hint", 102, 3, key="HINT_ATIL", radius=280)
    L.put("hint", 127, 13, key="HINT_GOLGE", radius=300)
    L.put("hint", 168, 13, key="HINT_YUKARI", radius=260)
    L.put("spikes", 45, 26, x1=49)
    L.put("spikes", 108, 26, x1=114)
    for x, y in [(8, 21), (10, 21), (12, 21), (17, 19), (18, 19), (24, 19), (25, 18), (26, 19),
                 (29, 21), (36, 18), (38, 18), (40, 17), (46, 15), (47, 14), (48, 15), (53, 18),
                 (60, 18), (65, 14), (66, 10), (65, 6), (72, 6), (75, 6), (84, 5), (88, 6),
                 (96, 5), (110, 4), (112, 4), (130, 17), (133, 12), (143, 9), (144, 9),
                 (153, 12), (160, 17), (176, 11), (179, 11)]:
        L.put("spark", x, y)
    L.put("ember", 143, 5)
    L.put("beetle", 57, 18)
    L.put("beetle", 79, 6)
    L.put("beetle", 93, 6)
    L.put("oneway", 132, 14, x1=135)
    L.put("oneway", 142, 11, x1=145)
    L.put("oneway", 152, 14, x1=155)
    L.put("shade", 139, 9)
    L.put("shade", 149, 7)
    L.put("shade", 159, 11)
    L.put("shaft", 12, 9, height=12, alpha=0.25)
    L.put("shaft", 146, 5, height=12, alpha=0.18)
    L.put("beacon", 183, 11)
    return L


# ══════════════════════════════════════════════════════════════════════════════
#  Bölüm 2 — Batık Mabet (bulmaca, hareketli platformlar, köprü, labirent)
# ══════════════════════════════════════════════════════════════════════════════
def level2():
    L = Level("Level2", "Level2.json", 206, 32, "temple", "BOLUM2_AD", "BOLUM2_ALT", "Level3.json",
              "music/mabet.mp3", seed=22)
    # ── Giriş salonu: sandık → plaka → kapı ─────────────────────────────
    L.room(2, 30, 14, 24)
    L.solid(27, 15, 29, 20)                 # kapının üstü: geçit 3 karo
    # ── Kara su havuzu ve hareketli platformlar ─────────────────────────
    L.room(31, 72, 10, 22)
    L.room(35, 66, 10, 29)
    L.solid(48, 19, 50, 28)                 # ortadaki ada
    # ── İp köprü, altında kara su ───────────────────────────────────────
    L.room(73, 112, 9, 18)
    L.room(79, 97, 9, 29)
    # ── İki katlı labirent ──────────────────────────────────────────────
    L.room(113, 152, 6, 18)
    L.solid(116, 14, 148, 14)               # galeri zemini
    L.air(119, 14, 120, 14)                 # tek yönlü raf deliği
    L.solid(118, 17, 118, 17)               # basamak
    L.air(146, 14, 147, 14)                 # inme deliği
    L.solid(144, 13, 144, 13)               # sandığı durduran çıkıntı
    L.solid(149, 7, 151, 14)                # kapının üstü
    L.air(122, 3, 125, 6)                   # gizli Kor oyuğu
    # ── Sarkaçlı diken tarlası ──────────────────────────────────────────
    L.room(152, 185, 6, 20)
    L.solid(162, 17, 163, 19)
    L.solid(169, 16, 170, 19)
    L.solid(176, 17, 177, 19)
    L.solid(179, 18, 185, 19)
    # ── Işık Taşı odası ─────────────────────────────────────────────────
    L.room(186, 204, 6, 18)
    L.roughen(31, 72, 1)

    L.put("player", 5, 23)
    L.put("torch", 9, 23)
    L.put("hint", 16, 19, key="HINT_SANDIK")
    L.put("crate", 14, 23)
    L.put("plate", 24, 23, door="Kapi1", sticky=True)
    L.put("door", 28, 23, name="Kapi1")
    L.put("hint", 36, 16, key="HINT_ASANSOR")
    L.put("water", 35, 23, x1=66, y1=28)
    L.put("mover", 36, 20, path=[(8, 0)], seg_time=2.4, pause=0.7)
    L.put("torch", 49, 18)
    L.put("mover", 52, 19, path=[(0, -4)], seg_time=2.0, pause=0.8)
    L.put("mover", 57, 15, path=[(6, 0)], seg_time=2.2, pause=0.7)
    L.put("shade", 56, 12)
    L.put("hint", 76, 14, key="HINT_KOPRU")
    L.put("water", 79, 25, x1=97, y1=28)
    L.put("bridge", 78, 17, x1=98)
    L.put("pendulum", 88, 10, length=6, period=1.9, swing=58.0)
    L.put("torch", 101, 17)
    L.put("torch", 114, 17)
    L.put("oneway", 119, 14, x1=120)
    L.put("crate", 126, 13)
    L.put("plate", 143, 13, door="Kapi2", sticky=True)
    L.put("door", 150, 17, name="Kapi2")
    L.put("ember", 123, 4)
    L.put("shade", 129, 16)
    L.put("shade", 139, 16)
    L.put("shade", 134, 9)
    L.put("torch", 155, 19)
    L.put("hint", 157, 14, key="HINT_SARKAC")
    L.put("spikes", 158, 19, x1=178)
    L.put("pendulum", 166, 7, length=7, period=1.6, swing=50.0)
    L.put("pendulum", 173, 7, length=6, period=2.1, swing=55.0)
    L.put("beacon", 198, 17)
    for x, y in [(8, 22), (11, 22), (19, 22), (21, 21), (33, 20), (38, 17), (42, 17), (46, 17),
                 (49, 15), (53, 14), (55, 12), (60, 12), (63, 12), (69, 20), (75, 16), (83, 15),
                 (86, 15), (90, 15), (93, 15), (105, 16), (117, 16), (124, 11), (130, 11),
                 (136, 11), (131, 16), (142, 16), (148, 16), (160, 15), (162, 14), (167, 12),
                 (170, 13), (174, 12), (177, 14), (190, 17), (194, 17)]:
        L.put("spark", x, y)
    return L


# ══════════════════════════════════════════════════════════════════════════════
#  Bölüm 3 — Kor Derinlikleri (lav, yaylar, çöken taşlar, yükselen lavdan kaçış)
# ══════════════════════════════════════════════════════════════════════════════
def level3():
    L = Level("Level3", "Level3.json", 164, 56, "ember", "BOLUM3_AD", "BOLUM3_ALT", "Ending.json",
              "music/kor.mp3", seed=33, bg_scroll_y=0.0)
    # ── Başlangıç ve ilk lav çukuru (yay mantarıyla) ────────────────────
    L.room(2, 30, 39, 50)
    L.room(14, 22, 39, 55)
    # ── Lav denizi ve çöken taşlar ──────────────────────────────────────
    L.room(31, 80, 38, 55)
    L.solid(75, 49, 80, 55)                 # karşı kıyı
    # ── Mantar zinciri ──────────────────────────────────────────────────
    L.room(81, 110, 26, 50)
    L.solid(88, 43, 92, 44)
    L.solid(96, 36, 100, 37)
    L.solid(104, 29, 110, 30)
    L.room(111, 119, 24, 29)                # kaçıştan önceki koridor
    # ── Kaçış bacası ────────────────────────────────────────────────────
    L.room(120, 160, 3, 53)
    L.solid(120, 29, 126, 30)               # giriş çıkıntısı
    L.solid(140, 21, 142, 22)               # mantar platformu
    L.solid(146, 14, 150, 15)               # büyük çıkıntı
    L.solid(121, 6, 126, 7)                 # tepe: Işık Taşı
    L.roughen(31, 80, 1)

    L.put("player", 4, 49)
    L.put("torch", 8, 49)
    L.put("hint", 10, 44, key="HINT_YAY")
    L.put("spring", 12, 49)
    L.put("lava", 14, 51, x1=22, y1=55)
    L.put("lava", 31, 51, x1=74, y1=55)
    L.put("hint", 33, 44, key="HINT_DUSEN")
    for i, (x, y) in enumerate([(35, 48), (41, 47), (47, 48), (53, 46), (59, 47), (65, 48), (70, 47)]):
        L.put("falling", x, y)
    L.put("shade", 44, 42)
    L.put("shade", 62, 41)
    L.put("torch", 78, 48)
    L.put("spring", 84, 49)
    L.put("spring", 91, 42)
    L.put("spring", 99, 35)
    L.put("beetle", 107, 28)
    L.put("torch", 114, 28)
    L.put("trigger", 124, 27, event="lav", half=(40, 120), toast="BILDIRIM_KAC")
    L.put("oneway", 129, 26, x1=132)
    L.put("oneway", 135, 23, x1=138)
    L.put("spring", 141, 20)
    L.put("shade", 152, 10)
    L.put("oneway", 141, 11, x1=144)
    L.put("falling", 135, 9)
    L.put("falling", 130, 8)
    L.put("rising_lava", 120, 160, start_row=50, stop_row=8, speed=62.0)
    L.put("beacon", 123, 5)
    L.put("ember", 157, 12)
    for x, y in [(6, 48), (10, 48), (15, 44), (18, 42), (21, 44), (26, 48), (36, 45), (42, 44),
                 (48, 45), (54, 43), (60, 44), (66, 45), (71, 44), (86, 44), (89, 39), (93, 37),
                 (98, 32), (101, 30), (106, 26), (112, 27), (116, 27), (130, 24), (136, 21),
                 (147, 12), (149, 12), (142, 9), (136, 7), (131, 6), (124, 4)]:
        L.put("spark", x, y)
    return L


LEVELS = [level1, level2, level3]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--preview")
    args = ap.parse_args()
    prefabs.write_all(ROOT)
    for fn in LEVELS:
        L = fn()
        write_scene(ROOT, L.file, L.build())
        if args.preview:
            os.makedirs(args.preview, exist_ok=True)
            L.preview(os.path.join(args.preview, L.name + ".png"))
        print(f"{L.file}: {L.w}x{L.h}, {len(L.items)} nesne")
    screens.write_all(ROOT)


if __name__ == "__main__":
    main()
