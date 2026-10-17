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


LEVELS = [level1]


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
