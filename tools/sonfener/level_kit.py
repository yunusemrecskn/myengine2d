"""Son Fener bölüm tanım dili: hücre ızgarası + nesne yerleşimi → sahne JSON.

Koordinatlar hücredir: (x sütun, y satır), satır 0 EN ÜST. Bölüm "her yer dolu"
başlar; air() ile boşluk oyulur. Nesneler hücreye yerleştirilir; "zeminde"
denen nesneler o hava hücresinin tabanına (altındaki zeminin üstüne) oturur.

Dünya: tilemap'in sol üst köşesi (0, H*32); y yukarı. Hücre (x, y)'nin
tabanı = (H-1-y)*32.
"""
import json
import math
import os
import random

import numpy as np

import prefabs
from scene_kit import (FONT, TILE, anchored, anim_player, body, box, button, clip, container,
                       entity, environment, event_track, full_rect, gpu_particles, image, label,
                       light, line, rect, scene, script, shader, sprite, sprite_anim, style, text,
                       track, ui)

THEME_ENV = {
    "cave": environment((0.015, 0.02, 0.04, 1), (0.21, 0.22, 0.33), glow=0.85, threshold=0.75,
                        tint=(1.0, 0.98, 1.03)),
    "temple": environment((0.01, 0.02, 0.04, 1), (0.18, 0.22, 0.33), glow=0.9, threshold=0.75,
                          tint=(0.97, 1.0, 1.05), saturation=1.12),
    "ember": environment((0.03, 0.012, 0.01, 1), (0.30, 0.17, 0.13), glow=1.05, threshold=0.7,
                         tint=(1.05, 0.98, 0.94), saturation=1.15),
}
THEME_DUST = {
    "cave": ((1.0, 0.92, 0.75, 0.5), (0.7, 0.8, 1.0, 0.0)),
    "temple": ((0.7, 0.95, 1.0, 0.5), (0.5, 0.7, 1.0, 0.0)),
    "ember": ((1.0, 0.6, 0.25, 0.8), (1.0, 0.25, 0.05, 0.0)),
}


class Level:
    def __init__(self, scene_name, file, w, h, theme, title_key, sub_key, next_scene, music,
                 seed=1, bg_scroll_y=0.04):
        self.name, self.file = scene_name, file
        self.w, self.h, self.theme = w, h, theme
        self.title_key, self.sub_key, self.next = title_key, sub_key, next_scene
        self.music = music
        self.bg_scroll_y = bg_scroll_y
        self.grid = np.ones((h, w), dtype=np.uint8)   # 1 dolu, 0 hava
        self.items = []
        self.extra = []          # hazır sahne nesneleri
        self.counters = {}
        self.rng = random.Random(seed)
        self.no_decor = set()    # süs konmayacak hücreler
        self.rough = []

    # ── Izgara ─────────────────────────────────────────────────────────
    def air(self, x0, y0, x1, y1):
        self.grid[y0:y1 + 1, x0:x1 + 1] = 0

    def solid(self, x0, y0, x1, y1):
        self.grid[y0:y1 + 1, x0:x1 + 1] = 1

    def room(self, x0, x1, ceil, ground):
        """x0..x1 sütunlarında tavan satırı `ceil` (dolu) ile zemin satırı `ground`
        (dolu) arası hava."""
        self.air(x0, ceil + 1, x1, ground - 1)

    def roughen(self, x0, x1, amount=2):
        """Tavanı organikleştirir (build sırasında, nesnelerin hücrelerine dokunmadan)."""
        self.rough.append((x0, x1, amount))

    def _apply_roughen(self):
        busy = set()
        for kind, x, y, kw in self.items:
            for dy in range(-3, 2):
                busy.add((x, y + dy))
                busy.add((x + 1, y + dy))
        for x0, x1, amount in self.rough:
            self._roughen(x0, x1, amount, busy)

    def _roughen(self, x0, x1, amount, busy):
        for x in range(x0, x1 + 1):
            col = self.grid[:, x]
            top = None
            for y in range(self.h):
                if col[y] == 0:
                    top = y
                    break
            if top is None:
                continue
            bottom = top
            while bottom + 1 < self.h and col[bottom + 1] == 0:
                bottom += 1
            if bottom - top < 6:
                continue
            k = self.rng.randint(0, amount)
            for y in range(top, top + k):
                if (x, y) not in busy:
                    col[y] = 1

    def is_solid(self, x, y):
        if x < 0 or x >= self.w or y < 0 or y >= self.h:
            return True
        return self.grid[y, x] == 1

    # ── Dünya koordinatları ────────────────────────────────────────────
    def cx(self, x):
        return x * TILE + TILE / 2

    def floor_y(self, y):
        return (self.h - 1 - y) * TILE

    def cy(self, y):
        return self.floor_y(y) + TILE / 2

    def uid(self, prefix):
        self.counters[prefix] = self.counters.get(prefix, 0) + 1
        return f"{prefix}{self.counters[prefix]}"

    def put(self, kind, x, y, **kw):
        self.items.append((kind, x, y, kw))

    # ── Sahne ──────────────────────────────────────────────────────────
    # Hiyerarşi klasörleri: editörde 150+ nesnelik düz liste yerine.
    FOLDERS = {
        "spark": "Kivilcimlar", "ember": "Kivilcimlar", "torch": "Mesaleler",
        "shade": "Dusmanlar", "beetle": "Dusmanlar",
        "spikes": "Tuzaklar", "water": "Tuzaklar", "lava": "Tuzaklar", "pendulum": "Tuzaklar",
        "rising_lava": "Tuzaklar",
        "oneway": "Platformlar", "mover": "Platformlar", "falling": "Platformlar",
        "spring": "Platformlar", "crate": "Bulmaca", "plate": "Bulmaca", "door": "Bulmaca",
        "hint": "Ipuclari", "trigger": "Ipuclari", "shaft": "ArkaPlan",
    }

    def build(self):
        self._apply_roughen()
        folders = {}

        def put(folder, e):
            folders.setdefault(folder, []).append(e)

        ents = [self.camera()]
        for e in self.backgrounds():
            put("ArkaPlan", e)
        put("Harita", self.tilemap_solid())
        put("Harita", self.tilemap_decor())
        if self.theme == "temple":
            put("Harita", self.tilemap_backwall())
        for e in self.dust():
            put("Ortam", e)
        for e in self.extra:
            put("Ortam", e)
        roots = []
        for kind, x, y, kw in self.items:
            built = getattr(self, "make_" + kind)(x, y, **kw)
            if kind == "bridge":   # her köprü kendi klasöründe
                name = built[0]["Tag"]["name"].split("_")[0]
                put("Platformlar", entity(name, children=built))
            elif kind in self.FOLDERS:
                put(self.FOLDERS[kind], built)
            else:
                roots.append(built)
        for name in ("ArkaPlan", "Harita", "Ortam", "Mesaleler", "Kivilcimlar", "Dusmanlar",
                     "Tuzaklar", "Platformlar", "Bulmaca", "Ipuclari"):
            if name in folders:
                ents.append(entity(name, children=folders[name]))
        ents.extend(roots)
        ents.append(entity("Seviye", Script=script("Level", next=self.next, killY=-48.0)))
        ents.extend(hud(self.title_key, self.sub_key))
        nav = {"cellSize": 16.0, "agentRadius": 14.0, "diagonal": True}
        return scene(self.name, ents, music=self.music, music_volume=0.5,
                     environment=THEME_ENV[self.theme], navigation=nav)

    def camera(self):
        cam = {"zoom": 1.0, "near": -1.0, "far": 1.0, "primary": True, "followTag": "Player",
               "followOffset": [0.0, 20.0], "followSmoothing": 0.12, "useLimits": True,
               "limits": [0.0, 0.0, float(self.w * TILE), float(self.h * TILE)]}
        px, py = 640.0, 360.0
        for kind, x, y, _ in self.items:
            if kind == "player":
                px, py = self.cx(x), self.floor_y(y) + 20
        return entity("Kamera", px, py, Camera=cam, Script=script("Camera"))

    def backgrounds(self):
        # Parallax kayması dünya kökenine göredir: (0,0)'daki katman kamerayla ortalanır.
        far = entity("ArkaPlanUzak", 0, 0,
                     Sprite=sprite(f"art/bg_{self.theme}_far.png", 1280, 760, layer=0,
                                   unshaded=True, nearest=False),
                     Parallax={"scrollScale": [0.12, 0.0], "repeatSize": [1280.0, 0.0],
                               "autoScroll": [0.0, 0.0]})
        near = entity("ArkaPlanYakin", 0, 0,
                      Sprite=sprite(f"art/bg_{self.theme}_near.png", 1280, 760, layer=1,
                                    unshaded=True, nearest=False),
                      Parallax={"scrollScale": [0.32, self.bg_scroll_y], "repeatSize": [1280.0, 0.0],
                                "autoScroll": [0.0, 0.0]})
        return [far, near]

    def tilemap_solid(self):
        tiles = []
        for y in range(self.h):
            for x in range(self.w):
                if not self.grid[y, x]:
                    tiles.append(0)
                    continue
                mask = (1 if self.is_solid(x, y - 1) else 0) | (2 if self.is_solid(x + 1, y) else 0) \
                    | (4 if self.is_solid(x, y + 1) else 0) | (8 if self.is_solid(x - 1, y) else 0)
                if mask == 15:
                    # İç dolgu; yüzeyden 2+ hücre derindeyse koyu çeşit (fener
                    # ışığı kayanın derinine yayılmış görünmesin).
                    def surrounded(r):
                        return all(self.is_solid(x + dx, y + dy) for dx in range(-r, r + 1)
                                   for dy in range(-r, r + 1))
                    base = 33 if surrounded(3) else (41 if surrounded(2) else 17)
                    tiles.append(base + self.rng.randint(0, 7))
                else:
                    tiles.append(mask + 1)
        tm = {"tilesetPath": f"art/tiles_{self.theme}.png", "tilesetColumns": 8, "tilesetRows": 6,
              "width": self.w, "height": self.h, "cellSize": float(TILE), "tiles": tiles,
              "layer": 5, "tint": [1.0, 1.0, 1.0, 1.0], "generateColliders": True,
              "filter": "nearest", "castShadows": True}
        return entity("Zemin", 0, self.h * TILE, Tilemap=tm)

    def tilemap_decor(self):
        tiles = [0] * (self.w * self.h)
        self.crystals = []
        for y in range(self.h):
            for x in range(self.w):
                if self.grid[y, x] or (x, y) in self.no_decor:
                    continue
                r = self.rng.random()
                if self.is_solid(x, y + 1) and not self.is_solid(x, y - 1):
                    if r < 0.22:
                        tiles[y * self.w + x] = 28          # ot / filiz
                    elif r < 0.27:
                        tiles[y * self.w + x] = 29          # çakıl
                    elif r < 0.30:
                        tiles[y * self.w + x] = 30          # kristal
                        self.crystals.append((x, y))
                    elif r < 0.32:
                        tiles[y * self.w + x] = 32          # kemik/taş
                elif self.is_solid(x, y - 1) and not self.is_solid(x, y + 1):
                    if r < 0.14:
                        tiles[y * self.w + x] = 25          # küçük sarkıt
                    elif r < 0.19 and not self.is_solid(x, y + 2):
                        tiles[y * self.w + x] = 26          # büyük sarkıt
                    elif r < 0.27:
                        tiles[y * self.w + x] = 27          # yosun / zincir
                    elif r < 0.31:
                        tiles[y * self.w + x] = 31          # kök
        tm = {"tilesetPath": f"art/tiles_{self.theme}.png", "tilesetColumns": 8, "tilesetRows": 6,
              "width": self.w, "height": self.h, "cellSize": float(TILE), "tiles": tiles,
              "layer": 4, "tint": [0.85, 0.85, 0.9, 1.0], "generateColliders": False,
              "filter": "nearest", "castShadows": False}
        ents = entity("Sus", 0, self.h * TILE, Tilemap=tm)
        # Bazı kristaller hafif ışık yayar (ortam ışığı noktaları)
        lights = []
        col = (0.35, 1.0, 0.9) if self.theme != "ember" else (1.0, 0.55, 0.2)
        for i, (x, y) in enumerate(self.crystals):
            if i % 2 == 0 and len(lights) < 10:
                lights.append(entity(f"KristalIsik{len(lights) + 1}", self.cx(x), self.floor_y(y) + 10,
                                     Light2D=light(col, 0.7, 120, falloff=1.6)))
        self.extra.extend(lights)
        return ents

    def tilemap_backwall(self):
        tiles = []
        for y in range(self.h):
            for x in range(self.w):
                if self.grid[y, x]:
                    tiles.append(0)
                else:
                    tiles.append(8 if x % 14 == 0 else 1 + self.rng.randint(0, 6))
        tm = {"tilesetPath": "art/backwall_temple.png", "tilesetColumns": 8, "tilesetRows": 1,
              "width": self.w, "height": self.h, "cellSize": float(TILE), "tiles": tiles,
              "layer": 2, "tint": [0.85, 0.85, 0.95, 1.0], "generateColliders": False,
              "filter": "nearest", "castShadows": False}
        return entity("ArkaDuvar", 0, self.h * TILE, Tilemap=tm)

    def dust(self):
        c0, c1 = THEME_DUST[self.theme]
        out = []
        for i, x in enumerate(range(20, self.w, 40)):
            g = gpu_particles(amount=70, lifetime=7.0, shape="box", extents=(640, self.h * TILE / 2),
                              direction=90, spread=180, speed=(4, 14), gravity=(0, 4 if self.theme != "ember" else 18),
                              size=(3, 1.5), size_random=0.6, c0=c0, c1=c1, blend="add",
                              unshaded=False, preprocess=7.0, layer=12, seed=i + 3)
            out.append(entity(f"Toz{i + 1}", x * TILE, self.h * TILE / 2, GPUParticles=g))
        return out

    # ── Nesne kurucuları ───────────────────────────────────────────────
    def make_player(self, x, y):
        return prefabs.instance("player", "Player", self.cx(x), self.floor_y(y) + 20)

    def make_spark(self, x, y):
        return prefabs.instance("spark", self.uid("Kivilcim"), self.cx(x), self.cy(y))

    def make_ember(self, x, y):
        return prefabs.instance("ember", self.uid("Kor"), self.cx(x), self.cy(y))

    def make_torch(self, x, y):
        self.no_decor.add((x, y))
        return prefabs.instance("torch", self.uid("Mesale"), self.cx(x), self.floor_y(y) + 40)

    def make_shade(self, x, y):
        return prefabs.instance("shade", self.uid("Golge"), self.cx(x), self.cy(y))

    def make_beetle(self, x, y):
        return prefabs.instance("beetle", self.uid("Bocek"), self.cx(x), self.floor_y(y) + 16)

    def make_crate(self, x, y):
        return prefabs.instance("crate", self.uid("Sandik"), self.cx(x), self.floor_y(y) + 16)

    def make_spring(self, x, y):
        self.no_decor.add((x, y))
        return prefabs.instance("spring", self.uid("Yay"), self.cx(x), self.floor_y(y) + 12)

    def make_falling(self, x, y):
        return prefabs.instance("falling", self.uid("DusenPlatform"), x * TILE + TILE,
                                self.floor_y(y) + TILE - 7)

    def make_hint(self, x, y, key, radius=240):
        t = text(key, size=24, color=(0.88, 0.92, 1.0, 0.0), layer=13)
        return entity(self.uid("Ipucu"), self.cx(x), self.cy(y), Text=t,
                      Script=script("Hint", radius=float(radius)))

    def make_spikes(self, x0, y, x1=None, ceiling=False):
        x1 = x1 if x1 is not None else x0
        n = x1 - x0 + 1
        for xx in range(x0, x1 + 1):
            self.no_decor.add((xx, y))
        cx = (x0 + x1 + 1) * TILE / 2
        if ceiling:
            yy = self.floor_y(y) + TILE - 8
        else:
            yy = self.floor_y(y) + 8
        return entity(self.uid("Diken"), cx, yy,
                      Sprite=sprite("art/spikes.png", n * TILE, 16, layer=6, wrap="repeat",
                                    tiling=(n, 1), flip_y=ceiling),
                      Script=script("Hazard", half=(n * TILE / 2 - 5, 5.0), offset=(0.0, -1.0 if not ceiling else 1.0),
                                    respawn=True))

    def make_oneway(self, x0, y, x1):
        n = x1 - x0 + 1
        cx = (x0 + x1 + 1) * TILE / 2
        top = self.floor_y(y) + TILE
        tint = {"cave": (0.95, 0.88, 0.8, 1), "temple": (0.9, 0.9, 1.0, 1), "ember": (1.0, 0.72, 0.55, 1)}[self.theme]
        return entity(self.uid("Raf"), cx, top - 4,
                      RigidBody=body("Static"),
                      BoxCollider=box(n * TILE, 8, friction=0.8, one_way=True),
                      Sprite=sprite("art/plank.png", n * TILE, 8, layer=6, wrap="repeat",
                                    tiling=(n, 1), color=tint))

    def make_water(self, x0, y0, x1, y1):
        w = (x1 - x0 + 1) * TILE
        h = (y1 - y0 + 1) * TILE - 10
        cx = (x0 + x1 + 1) * TILE / 2
        top = self.floor_y(y0) + TILE - 10
        cy = top - h / 2
        for xx in range(x0, x1 + 1):
            for yy in range(y0, y1 + 1):
                self.no_decor.add((xx, yy))
        return entity(self.uid("Su"), cx, cy,
                      Sprite=sprite("art/water.png", w, h, layer=11, color=(0.55, 0.85, 1.0, 0.9),
                                    nearest=False),
                      ShaderMaterial=shader("shaders/kara_su.shader", {},
                                            {"gurultu": "shaders/gurultu.png"}),
                      Script=script("Hazard", half=(w / 2, h / 2 - 8), offset=(0.0, -6.0),
                                    respawn=True))

    def make_lava(self, x0, y0, x1, y1):
        w = (x1 - x0 + 1) * TILE
        h = (y1 - y0 + 1) * TILE - 8
        cx = (x0 + x1 + 1) * TILE / 2
        top = self.floor_y(y0) + TILE - 8
        cy = top - h / 2
        for xx in range(x0, x1 + 1):
            for yy in range(y0, y1 + 1):
                self.no_decor.add((xx, yy))
        kids = []
        for i, lx in enumerate(range(0, int(w), 192)):
            kids.append(entity(f"Isik{i + 1}", -w / 2 + lx + 96, h / 2 + 10,
                               Light2D=light((1.0, 0.45, 0.15), 1.3, 230, falloff=1.1)))
        kids.append(entity("Kor", 0, h / 2, GPUParticles=gpu_particles(
            amount=max(20, int(w / 12)), lifetime=2.2, shape="box", extents=(w / 2, 4),
            direction=90, spread=20, speed=(30, 90), gravity=(0, 20), size=(4, 0),
            c0=(1, 0.8, 0.3, 1), c1=(1, 0.2, 0.05, 0), preprocess=2.0, layer=12, seed=x0)))
        name = self.uid("Lav")
        return entity(name, cx, cy, children=kids,
                      Sprite=sprite("art/lava.png", w, h, layer=11, unshaded=True, nearest=False),
                      ShaderMaterial=shader("shaders/lav.shader", {}, {"gurultu": "shaders/gurultu.png"}),
                      Script=script("Hazard", half=(w / 2, h / 2 - 6), offset=(0.0, -4.0), respawn=True))

    def make_beacon(self, x, y):
        self.no_decor.add((x, y))
        fy = self.floor_y(y)
        kids = [
            entity("Kaide", 0, 48, Sprite=sprite("art/beacon.png", 64, 96, layer=6)),
            entity("KristalIsik", 0, 48, Sprite=sprite("art/beacon_lit.png", 64, 96, layer=7,
                                                       unshaded=True, color=(1, 1, 1, 0))),
            entity("Isik", 0, 70, Light2D=light((1.0, 0.82, 0.5), 0.0, 140, falloff=1.1, height=60,
                                                shadows=True, softness=3.0)),
            entity("Huzme", 0, 330, Sprite=sprite("art/shaft.png", 150, 560, layer=3, blend="add",
                                                  unshaded=True, nearest=False, color=(1, 0.9, 0.7, 0))),
            entity("Hale", 0, 70, Sprite=sprite("art/glow.png", 220, 220, layer=5, blend="add",
                                                unshaded=True, nearest=False, color=(1, 0.75, 0.4, 0.12))),
            entity("Patlama", 0, 70, GPUParticles=gpu_particles(
                amount=260, lifetime=1.6, shape="circle", extents=(10, 10), direction=90,
                spread=180, speed=(160, 420), gravity=(0, -160), damping=1.2, size=(7, 0),
                c0=(1, 0.95, 0.7, 1), c1=(1, 0.45, 0.1, 0), emitting=False, one_shot=True,
                explosiveness=1.0, layer=14, seed=7)),
        ]
        yan = clip("yan", 3.6, [
            track("KristalIsik", "sprite.color", [(0, (1, 1, 1, 0), "In"), (1.2, (1, 1, 1, 1))]),
            track("Isik", "light.energy", [(0, 0.0, "In"), (1.2, 1.6, "Out"), (1.4, 3.2, "InOut"), (3.6, 2.2)]),
            track("Isik", "light.radius", [(0, 120.0, "In"), (1.2, 360.0, "Out"), (1.5, 760.0, "InOut"), (3.6, 600.0)]),
            track("Huzme", "sprite.color", [(1.2, (1, 0.9, 0.7, 0), "Out"), (2.2, (1, 0.9, 0.7, 0.6))]),
            track("Hale", "sprite.color", [(0, (1, 0.75, 0.4, 0.12), "In"), (1.3, (1, 0.75, 0.4, 0.55))]),
            event_track("", [(1.2, "patlama"), (3.6, "bitti")]),
        ])
        return entity("IsikTasi", self.cx(x), fy, children=kids, Script=script("Beacon"),
                      AnimationPlayer=anim_player([yan]))

    def make_shaft(self, x, y, height=10, alpha=0.35):
        h = height * TILE
        return entity(self.uid("Huzme"), self.cx(x), self.floor_y(y) + TILE - h / 2,
                      Sprite=sprite("art/shaft.png", 90, h, layer=3, blend="add", unshaded=True,
                                    nearest=False, color=(0.85, 0.92, 1.0, alpha)))

    def make_plate(self, x, y, door, sticky=False):
        self.no_decor.add((x, y))
        return entity(self.uid("Plaka"), self.cx(x), self.floor_y(y) + 4,
                      Sprite=sprite("art/plate.png", 32, 8, layer=6, frames=2),
                      Script=script("Plate", door=door, sticky=sticky))

    def make_door(self, x, y, name, rise=3):
        """y: kapının en alt hücresi; 3 hücre yüksek."""
        for yy in range(y - 2, y + 1):
            self.no_decor.add((x, yy))
        return entity(name, self.cx(x), self.floor_y(y) + 48,
                      RigidBody=body("Kinematic"), BoxCollider=box(30, 96),
                      Sprite=sprite("art/door.png", 32, 96, layer=6),
                      Script=script("Door", openOffset=(0.0, rise * TILE), speed=220.0))

    def make_mover(self, x, y, path, seg_time=2.0, pause=0.6):
        """path: hücre cinsinden göreli duraklar [(dx, dy)], dy aşağı pozitif."""
        cx0 = x * TILE + 48
        cy0 = self.floor_y(y) + TILE - 7
        pts = [(0, 0)] + list(path)
        keys = []
        t = 0.0
        for i, (dx, dy) in enumerate(pts):
            p = (cx0 + dx * TILE, cy0 - dy * TILE)
            keys.append((t, p, "InOut"))
            t += pause
            keys.append((t, p, "InOut"))
            t += seg_time
        t -= seg_time
        # Geri dönüş: ileri-geri döngü
        trk = track("", "position", keys)
        c = clip("yol", t, [trk], loop="pingpong")
        return entity(self.uid("Asansor"), cx0, cy0, groups=["guvensiz"],
                      RigidBody=body("Kinematic"), BoxCollider=box(94, 14, friction=0.9),
                      Sprite=sprite("art/mover.png", 96, 16, layer=6),
                      AnimationPlayer=anim_player([c], autoplay="yol"))

    def make_pendulum(self, x, y, length=6, period=1.8, swing=55.0, phase=0.0):
        """y: tavanın hemen altındaki hava hücresi (mil tavana çakılı)."""
        L = length * TILE
        ball = entity("Gulle", 0, -L, Sprite=sprite("art/ball.png", 32, 32, layer=7),
                      Script=script("Hazard", half=(12.0, 12.0), respawn=False))
        chain = entity("Zincir", 0, 0, Line2D=line([(0, 0), (0, -L + 12)], width=3,
                                                   color=(0.45, 0.45, 0.52, 1), layer=6, cap="none"))
        keys = [(0, -swing, "InOut"), (period, swing, "InOut")]
        c = clip("salla", period, [track("", "rotation", keys)], loop="pingpong")
        ap = anim_player([c], autoplay="salla")
        pivot = entity(self.uid("Sarkac"), self.cx(x), self.floor_y(y) + TILE, children=[chain, ball],
                       AnimationPlayer=ap)
        return pivot

    def make_bridge(self, x0, y, x1):
        """x0 ve x1 zemin kenarındaki sütunlar; aradaki her hücreye bir tahta."""
        name = self.uid("Kopru")
        top = self.floor_y(y)
        ents = []
        left = entity(f"{name}_Sol", x0 * TILE + TILE - 2, top - 4,
                      RigidBody=body("Static"), BoxCollider=box(4, 8))
        right_name = f"{name}_Sag"
        ents.append(left)
        prev = left["Tag"]["name"]
        chain = [prev]
        n = x1 - x0 - 1
        for i in range(n):
            px = (x0 + 1 + i) * TILE + TILE / 2
            pname = f"{name}_Tahta{i + 1}"
            ents.append(entity(pname, px, top - 4,
                               RigidBody=body("Dynamic", fixed_rotation=False, damping=0.6,
                                              angular_damping=2.0),
                               BoxCollider=box(30, 8, friction=0.9, density=0.6),
                               Sprite=sprite("art/plank.png", 32, 8, layer=6),
                               Joint={"type": "pin", "connectedTo": prev,
                                      "anchor": [-15.0, 0.0],
                                      "connectedAnchor": [15.0 if i > 0 else 2.0, 0.0],
                                      "collideConnected": False, "useLimits": False,
                                      "lower": -45.0, "upper": 45.0, "motor": False,
                                      "motorSpeed": 0.0, "maxMotorForce": 0.0, "length": 0.0,
                                      "stiffness": 0.0, "damping": 0.0, "axis": [0.0, 1.0]}))
            prev = pname
            chain.append(pname)
        ents.append(entity(right_name, x1 * TILE + 2, top - 4,
                           RigidBody=body("Static"), BoxCollider=box(4, 8),
                           Joint={"type": "pin", "connectedTo": prev, "anchor": [-2.0, 0.0],
                                  "connectedAnchor": [15.0, 0.0], "collideConnected": False,
                                  "useLimits": False, "lower": -45.0, "upper": 45.0,
                                  "motor": False, "motorSpeed": 0.0, "maxMotorForce": 0.0,
                                  "length": 0.0, "stiffness": 0.0, "damping": 0.0,
                                  "axis": [0.0, 1.0]}))
        chain.append(right_name)
        ents.append(entity(f"{name}_Halat", 0, 0,
                           Line2D=line([(0, 0), (1, 0)], width=2.5, color=(0.55, 0.4, 0.25, 1),
                                       layer=7),
                           Script=script("Rope", chain=",".join(chain), lift=(0.0, 5.0))))
        for xx in range(x0 + 1, x1):
            self.no_decor.add((xx, y))
        return ents

    def make_trigger(self, x, y, event, half=(48, 160), toast=""):
        return entity(self.uid("Tetik"), self.cx(x), self.cy(y),
                      Script=script("Trigger", event=event, half=(float(half[0]), float(half[1])),
                                    toast=toast))

    def make_rising_lava(self, x0, x1, start_row, stop_row, speed=70.0):
        w = (x1 - x0 + 1) * TILE
        h = 1400.0
        top = self.floor_y(start_row) + TILE
        cx = (x0 + x1 + 1) * TILE / 2
        kids = []
        for i, lx in enumerate(range(0, int(w), 220)):
            kids.append(entity(f"Isik{i + 1}", -w / 2 + lx + 110, h / 2 + 20,
                               Light2D=light((1.0, 0.42, 0.12), 1.5, 300, falloff=1.0)))
        kids.append(entity("Kor", 0, h / 2, GPUParticles=gpu_particles(
            amount=120, lifetime=2.0, shape="box", extents=(w / 2, 4), direction=90, spread=25,
            speed=(40, 120), gravity=(0, 30), size=(5, 0), c0=(1, 0.85, 0.35, 1),
            c1=(1, 0.2, 0.05, 0), preprocess=2.0, layer=14, seed=99)))
        kids.append(entity("Titreme", 0, h / 2 + 70, Sprite=sprite(
            "art/water.png", w, 160, layer=13, color=(1, 1, 1, 1), nearest=False),
            ShaderMaterial=shader("shaders/isi_titremesi.shader", {"siddet": 0.006},
                                  {"gurultu": "shaders/gurultu.png"})))
        stop_y = self.floor_y(stop_row) + TILE - h / 2
        # Bir nesnede tek script: yükselme kökte, öldürücü temas çocukta.
        kids.append(entity("Temas", 0, 0, Script=script("Hazard", half=(w / 2, h / 2 - 8),
                                                        offset=(0.0, -2.0), respawn=False,
                                                        lethal=True)))
        return entity("YukselenLav", cx, top - h / 2, children=kids,
                      Sprite=sprite("art/lava.png", w, h, layer=15, unshaded=True, nearest=False),
                      ShaderMaterial=shader("shaders/lav.shader", {"dalga": 8.0},
                                            {"gurultu": "shaders/gurultu.png"}),
                      Script=script("RisingLava", trigger="lav", speed=float(speed),
                                    stopY=float(stop_y)))

    # ── Önizleme ───────────────────────────────────────────────────────
    def preview(self, path):
        from pixel import write_png
        s = 6
        img = np.zeros((self.h * s, self.w * s, 4), dtype=np.uint8)
        img[:, :] = (14, 16, 26, 255)
        for y in range(self.h):
            for x in range(self.w):
                if self.grid[y, x]:
                    img[y * s:(y + 1) * s, x * s:(x + 1) * s] = (70, 78, 100, 255)
        colors = {"player": (80, 220, 255), "spark": (255, 220, 80), "ember": (255, 110, 40),
                  "torch": (255, 160, 60), "shade": (200, 80, 255), "beetle": (120, 255, 200),
                  "crate": (180, 120, 60), "spring": (255, 90, 90), "falling": (200, 200, 200),
                  "hint": (120, 140, 255), "spikes": (240, 240, 255), "beacon": (255, 255, 255),
                  "water": (40, 120, 200), "lava": (255, 80, 20), "oneway": (160, 120, 80),
                  "plate": (60, 255, 200), "door": (150, 150, 220), "mover": (100, 255, 255),
                  "pendulum": (255, 60, 60), "bridge": (190, 130, 70), "trigger": (255, 0, 255),
                  "rising_lava": (255, 60, 0), "shaft": (90, 90, 120)}
        for kind, x, y, kw in self.items:
            c = colors.get(kind, (255, 0, 0)) + (255,)
            if kind in ("spikes",):
                x1 = kw.get("x1", x)
                img[y * s + s // 2:(y + 1) * s, x * s:(x1 + 1) * s] = c
            elif kind in ("water", "lava"):
                x0, y0 = x, y
                x1, y1 = kw["x1"], kw["y1"]
                img[y0 * s:(y1 + 1) * s, x0 * s:(x1 + 1) * s] = c
            elif kind == "oneway":
                img[y * s:y * s + 2, x * s:(kw["x1"] + 1) * s] = c
            elif kind == "bridge":
                img[y * s + s - 2:(y + 1) * s, (x + 1) * s:kw["x1"] * s] = c
            elif kind == "mover":
                img[y * s:y * s + 3, x * s:(x + 3) * s] = c
                ox, oy = x, y
                for dx, dy in kw["path"]:
                    img[(oy + dy) * s:(oy + dy) * s + 2, (ox + dx) * s:(ox + dx + 3) * s] = (60, 160, 160, 255)
            elif kind == "falling":
                img[y * s:y * s + 3, x * s:(x + 2) * s] = c
            else:
                img[y * s + 1:(y + 1) * s - 1, x * s + 1:(x + 1) * s - 1] = c
        write_png(path, img)


def hud(title_key, sub_key):
    """Bölüm sahnelerinin ortak arayüzü."""
    flames = []
    for i in range(1, 4):
        full = ui(f"Alev{i}Dolu", full_rect(mouse="ignore"), UIImage=image("art/ui_flame.png"))
        flames.append(ui(f"Alev{i}", rect(min_size=(34, 40), mouse="ignore"), children=[full],
                         UIImage=image("art/ui_flame_empty.png")))
    flame_box = ui("AlevKutu", rect((0, 1), (0, 1), (22, -70), (160, -22), mouse="ignore"),
                   children=flames, UIContainer=container("hbox", 6, align="begin"))
    spark_box = ui("KivilcimKutu", rect((0, 1), (0, 1), (24, -112), (220, -78), mouse="ignore"),
                   children=[
                       ui("KivilcimSimge", rect(min_size=(26, 26), mouse="ignore"),
                          UIImage=image("art/ui_spark.png")),
                       ui("KivilcimSayi", rect(min_size=(120, 30), mouse="ignore"),
                          UILabel=label("0 / 0", 28, (1.0, 0.88, 0.55, 1), h="begin")),
                   ], UIContainer=container("hbox", 8, align="begin"))
    title = ui("BolumAdi", anchored((0.5, 1), (900, 70), (0, -120), mouse="ignore"),
               UILabel=label(title_key, 46, (1.0, 0.86, 0.58, 0)))
    sub = ui("BolumAlt", anchored((0.5, 1), (900, 40), (0, -168), mouse="ignore"),
             UILabel=label(sub_key, 26, (0.82, 0.85, 0.98, 0)))
    toast = ui("Bildirim", anchored((0.5, 0), (900, 40), (0, 80), mouse="ignore"),
               UILabel=label("", 24, (1.0, 0.9, 0.7, 0)))
    curtain = ui("Perde", full_rect(mouse="ignore"),
                 UIPanel={"style": style((0, 0, 0, 0), (0, 0, 0, 0), 0, 0)})
    result_items = [
        ui("SonucBaslik", rect(min_size=(460, 56)), UILabel=label("SONUC_BASLIK", 38, (1.0, 0.85, 0.5, 1))),
        ui("SonucSure", rect(min_size=(460, 34)), UILabel=label("", 24)),
        ui("SonucKivilcim", rect(min_size=(460, 34)), UILabel=label("", 24)),
        ui("SonucOlum", rect(min_size=(460, 34)), UILabel=label("", 24)),
        ui("SonucDevam", rect(min_size=(260, 54), autofocus=True), UIButton=button("DEVAM")),
    ]
    results = ui("SonucPanel", anchored((0.5, 0.5), (560, 380), visible=False), children=[
        ui("SonucKutu", full_rect(24), children=result_items, UIContainer=container("vbox", 14))
    ], UIPanel={"style": style()})
    root = ui("HUD", full_rect(mouse="ignore"), children=[flame_box, spark_box, title, sub, toast])
    return [root, curtain, results]


def write_scene(root, file, data):
    with open(os.path.join(root, file), "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
        f.write("\n")
