"""Son Fener ekranları: Menü, Duraklatma, Son; çeviri tablosu ve girdi haritası."""
import json
import os

import prefabs
from level_kit import THEME_ENV, write_scene
from scene_kit import (anchored, anim_player, button, checkbox, clip, container, entity,
                       full_rect, gpu_particles, label, light, line, rect, scene, script, slider,
                       sprite, sprite_anim, style, text, track, ui)

WARM = (1.0, 0.78, 0.48)


def ground_strip(name, x, y, cols, rows, theme="cave", seed=5):
    import random
    rng = random.Random(seed)
    tiles = []
    for r in range(rows):
        for c in range(cols):
            tiles.append(15 if r == 0 else 17 + rng.randint(0, 7))
    tm = {"tilesetPath": f"art/tiles_{theme}.png", "tilesetColumns": 8, "tilesetRows": 6,
          "width": cols, "height": rows, "cellSize": 32.0, "tiles": tiles, "layer": 5,
          "tint": [1.0, 1.0, 1.0, 1.0], "generateColliders": False, "filter": "nearest",
          "castShadows": True}
    return entity(name, x, y, Tilemap=tm)


def lit_torch(name, x, y):
    return entity(name, x, y, children=[
        entity("Kaide", 0, -22, Sprite=sprite("art/torch.png", 16, 32, layer=6)),
        entity("Alev", 0, 2, Sprite=sprite("art/flame.png", 16, 24, layer=7, frames=4, unshaded=True),
               SpriteAnimation=sprite_anim(4, 10)),
        entity("Hale", 0, 2, Sprite=sprite("art/glow.png", 120, 120, layer=6, blend="add",
                                           unshaded=True, nearest=False, color=(1, 0.6, 0.28, 0.35))),
    ], Light2D=light((1.0, 0.62, 0.32), 1.2, 340, falloff=1.2, shadows=True))


def keeper(name, x, y, flip=False):
    """Menüde bekleyen fener bekçisi (oyuncunun görselleri, script'siz)."""
    lantern_x = -15 if flip else 15
    return entity(name, x, y, children=[
        entity("Gorsel", 0, 4, Sprite=sprite("art/player.png", 48, 48, layer=10, frames=15, flip_x=flip),
               SpriteAnimation=sprite_anim(15, 1.4, count=2)),
        entity("Fener", lantern_x, -1, Sprite=sprite("art/lantern.png", 16, 22, layer=11, unshaded=True),
               Light2D=light(WARM, 1.0, 260, falloff=1.3, shadows=True), children=[
                   entity("Hale", 0, 0, Sprite=sprite("art/glow.png", 150, 150, layer=9, blend="add",
                                                      unshaded=True, nearest=False,
                                                      color=(1, 0.72, 0.38, 0.22)))]),
        entity("Atki", 0, 0, Line2D=line([(-3 if not flip else 3, 9), (-9 if not flip else 9, 6),
                                          (-14 if not flip else 14, 7), (-19 if not flip else 19, 4)],
                                         width=3.5, color=(1, 0.62, 0.22, 1),
                                         end_color=(0.7, 0.43, 0.15, 0.9), layer=9)),
    ])


def eyes(name, x, y, period, delay):
    keys = [(0, (1, 1, 1, 0)), (delay, (1, 1, 1, 0), "Out"), (delay + 0.4, (1, 1, 1, 1)),
            (delay + period, (1, 1, 1, 1), "In"), (delay + period + 0.15, (1, 1, 1, 0)),
            (delay + period + 0.3, (1, 1, 1, 1), "In"), (delay + period + 1.2, (1, 1, 1, 1), "In"),
            (delay + period + 1.6, (1, 1, 1, 0))]
    length = delay + period + 3.0
    c = clip("goz", length, [track("", "sprite.color", keys)], loop="loop")
    return entity(name, x, y, Sprite=sprite("art/shade_eyes.png", 48, 48, layer=8, blend="add",
                                            unshaded=True, color=(1, 1, 1, 0)),
                  AnimationPlayer=anim_player([c], autoplay="goz"))


def bg(theme, scroll=True):
    out = [
        entity("ArkaPlanUzak", 0, 0, Sprite=sprite(f"art/bg_{theme}_far.png", 1280, 760, layer=0,
                                                   unshaded=True, nearest=False),
               Parallax={"scrollScale": [0.0, 0.0], "repeatSize": [1280.0, 0.0],
                         "autoScroll": [-5.0 if scroll else 0.0, 0.0]}),
        entity("ArkaPlanYakin", 0, 0, Sprite=sprite(f"art/bg_{theme}_near.png", 1280, 760, layer=1,
                                                    unshaded=True, nearest=False),
               Parallax={"scrollScale": [0.0, 0.0], "repeatSize": [1280.0, 0.0],
                         "autoScroll": [-14.0 if scroll else 0.0, 0.0]}),
    ]
    return out


def dust(seed=1, amount=90):
    return entity("Toz", 0, 0, GPUParticles=gpu_particles(
        amount=amount, lifetime=8.0, shape="box", extents=(680, 380), direction=90, spread=180,
        speed=(4, 12), gravity=(0, 4), size=(3, 1.5), size_random=0.6,
        c0=(1.0, 0.9, 0.7, 0.55), c1=(0.7, 0.8, 1.0, 0), unshaded=False, preprocess=8.0,
        layer=12, seed=seed))


def camera():
    return entity("Kamera", 0, 0, Camera={"zoom": 1.0, "near": -1.0, "far": 1.0, "primary": True,
                                          "followTag": "", "followOffset": [0.0, 0.0],
                                          "followSmoothing": 0.0, "useLimits": False,
                                          "limits": [-2000.0, -2000.0, 2000.0, 2000.0]})


def menu():
    ents = [camera()] + bg("cave")
    ents.append(ground_strip("Zemin", -672, -232, 42, 5))
    ents.append(lit_torch("Mesale", -330, -192))
    ents.append(keeper("Bekci", -262, -212))
    ents.append(eyes("Gozler1", 420, -150, 2.4, 0.8))
    ents.append(eyes("Gozler2", 540, 30, 3.1, 2.2))
    ents.append(eyes("Gozler3", 300, 120, 2.0, 4.0))
    ents.append(entity("Huzme", -40, 160, Sprite=sprite("art/shaft.png", 260, 700, layer=3,
                                                         blend="add", unshaded=True, nearest=False,
                                                         color=(0.85, 0.9, 1.0, 0.22))))
    ents.append(dust())
    ents.append(entity("Baslik", 0, 236, Text=text("SON FENER", size=112, color=(1.35, 0.9, 0.42, 1),
                                                   layer=13)))
    ents.append(entity("AltBaslik", 0, 160, Text=text("MENU_ALT", size=28,
                                                      color=(0.8, 0.84, 1.0, 0.95), layer=13)))
    buttons = [ui(n, rect(min_size=(320, 56), autofocus=(n == "BtnYeni")), UIButton=button(k))
               for n, k in (("BtnYeni", "MENU_YENI"), ("BtnDevam", "MENU_DEVAM"),
                            ("BtnAyarlar", "MENU_AYARLAR"), ("BtnCikis", "MENU_CIKIS"))]
    ents.append(ui("MenuPanel", anchored((0.5, 0.5), (340, 290), (0, -80)), children=buttons,
                   UIContainer=container("vbox", 14)))
    settings = [
        ui("AyarBaslik", rect(min_size=(440, 50)), UILabel=label("AYARLAR", 34, (1.0, 0.85, 0.5, 1))),
        ui("AyarSesYazi", rect(min_size=(440, 28)), UILabel=label("AYAR_SES", 22, h="begin")),
        ui("SliderSes", rect(min_size=(440, 26)), UISlider=slider(80)),
        ui("AyarMuzikYazi", rect(min_size=(440, 28)), UILabel=label("AYAR_MUZIK", 22, h="begin")),
        ui("SliderMuzik", rect(min_size=(440, 26)), UISlider=slider(70)),
        ui("CheckSarsinti", rect(min_size=(440, 36)), UICheckBox=checkbox("AYAR_SARSINTI")),
        ui("BtnDil", rect(min_size=(440, 50)), UIButton=button("AYAR_DIL", 24)),
        ui("BtnGeri", rect(min_size=(440, 50)), UIButton=button("AYAR_GERI", 24)),
    ]
    ents.append(ui("AyarPanel", anchored((0.5, 0.5), (520, 480), (0, -40), visible=False), children=[
        ui("AyarKutu", full_rect(28), children=settings, UIContainer=container("vbox", 10))
    ], UIPanel={"style": style()}))
    ents.append(ui("Kontroller", anchored((0.5, 0), (1200, 36), (0, 34), mouse="ignore"),
                   UILabel=label("MENU_KONTROL", 20, (0.7, 0.74, 0.9, 0.85))))
    ents.append(entity("MenuYonetici", Script=script("Menu")))
    env = dict(THEME_ENV["cave"])
    env["ambientLight"] = [0.12, 0.13, 0.2]
    return scene("Menu", ents, music="music/menu.mp3", music_volume=0.55, environment=env)


def pause():
    ents = [camera()] + bg("cave", scroll=False)
    ents.append(keeper("Bekci", 0, -150))
    ents.append(ground_strip("Zemin", -672, -174, 42, 6))
    ents.append(dust(3, 60))
    ents.append(ui("Karartma", full_rect(mouse="ignore"),
                   UIPanel={"style": style((0.0, 0.0, 0.02, 0.35), (0, 0, 0, 0), 0, 0)}))
    items = [
        ui("DuraklatBaslik", rect(min_size=(380, 60)), UILabel=label("DURAKLATILDI", 40, (1.0, 0.85, 0.5, 1))),
        ui("BtnDevam", rect(min_size=(320, 54), autofocus=True), UIButton=button("DURAK_DEVAM")),
        ui("BtnBastan", rect(min_size=(320, 54)), UIButton=button("DURAK_BASTAN")),
        ui("BtnMenu", rect(min_size=(320, 54)), UIButton=button("DURAK_MENU")),
    ]
    ents.append(ui("DuraklatPanel", anchored((0.5, 0.5), (420, 340), (0, 60)), children=[
        ui("DuraklatKutu", full_rect(26), children=items, UIContainer=container("vbox", 12))
    ], UIPanel={"style": style()}))
    ents.append(entity("DuraklatYonetici", Script=script("Pause")))
    env = dict(THEME_ENV["cave"])
    env["ambientLight"] = [0.08, 0.09, 0.14]
    return scene("Pause", ents, environment=env)


def ending():
    ents = [camera()] + bg("cave", scroll=True)
    ents.append(ground_strip("Zemin", -672, -232, 42, 5))
    beacon = entity("IsikTasi", 0, -232, children=[
        entity("Kristal", 0, 48, Sprite=sprite("art/beacon_lit.png", 64, 96, layer=7, unshaded=True)),
        entity("Isik", 0, 70, Light2D=light((1.0, 0.82, 0.5), 2.2, 640, falloff=1.1, shadows=True)),
        entity("Huzme", 0, 330, Sprite=sprite("art/shaft.png", 160, 600, layer=3, blend="add",
                                              unshaded=True, nearest=False, color=(1, 0.9, 0.7, 0.5))),
        entity("Kivilcimlar", 0, 90, GPUParticles=gpu_particles(
            amount=120, lifetime=3.0, shape="circle", extents=(20, 20), direction=90, spread=50,
            speed=(30, 90), gravity=(0, 10), size=(4, 0), c0=(1, 0.9, 0.6, 1), c1=(1, 0.5, 0.1, 0),
            preprocess=3.0, layer=12, seed=5)),
    ])
    ents.append(beacon)
    ents.append(keeper("Bekci", -110, -212))
    ents.append(dust(9, 80))
    ents.append(entity("SonYazi", 0, 250, Text=text("SON_BASLIK", size=58, color=(1.4, 1.05, 0.6, 1),
                                                    layer=13)))
    ents.append(entity("SonAlt", 0, 190, Text=text("SON_ALT", size=24, color=(0.8, 0.84, 1.0, 0.95),
                                                   layer=13)))
    items = [
        ui("SonSure", rect(min_size=(420, 34)), UILabel=label("", 24)),
        ui("SonKivilcim", rect(min_size=(420, 34)), UILabel=label("", 24)),
        ui("SonOlum", rect(min_size=(420, 34)), UILabel=label("", 24)),
        ui("BtnSonMenu", rect(min_size=(300, 54)), UIButton=button("SON_MENU")),
    ]
    ents.append(ui("SonPanel", anchored((0.5, 0.5), (480, 270), (300, 40), visible=False), children=[
        ui("SonKutu", full_rect(22), children=items, UIContainer=container("vbox", 12))
    ], UIPanel={"style": style()}))
    ents.append(entity("SonYonetici", Script=script("Ending")))
    env = dict(THEME_ENV["cave"])
    return scene("Ending", ents, music="music/son.mp3", music_volume=0.6, environment=env)


TRANSLATIONS = [
    ("anahtar", "tr", "en"),
    ("MENU_ALT", "Karanlık derinlerde son bir ışık", "One last light in the deep dark"),
    ("MENU_YENI", "Yeni oyun", "New game"),
    ("MENU_DEVAM", "Devam et", "Continue"),
    ("MENU_AYARLAR", "Ayarlar", "Settings"),
    ("MENU_CIKIS", "Çıkış", "Quit"),
    ("MENU_KONTROL", "Oklar / A D yürü  •  Boşluk zıpla  •  Shift / X atıl  •  Esc duraklat",
     "Arrows / A D move  •  Space jump  •  Shift / X dash  •  Esc pause"),
    ("AYARLAR", "Ayarlar", "Settings"),
    ("AYAR_SES", "Ana ses", "Master volume"),
    ("AYAR_MUZIK", "Müzik", "Music"),
    ("AYAR_SARSINTI", "Ekran sarsıntısı", "Screen shake"),
    ("AYAR_DIL", "Dil: Türkçe", "Language: English"),
    ("AYAR_GERI", "Geri", "Back"),
    ("DURAKLATILDI", "Duraklatıldı", "Paused"),
    ("DURAK_DEVAM", "Devam", "Resume"),
    ("DURAK_BASTAN", "Son meşaleden başla", "Restart from last torch"),
    ("DURAK_MENU", "Ana menü", "Main menu"),
    ("BOLUM1_AD", "Fısıldayan Mağara", "The Whispering Cave"),
    ("BOLUM1_ALT", "Birinci ışık taşı", "The first beacon"),
    ("BOLUM2_AD", "Batık Mabet", "The Sunken Temple"),
    ("BOLUM2_ALT", "İkinci ışık taşı", "The second beacon"),
    ("BOLUM3_AD", "Kor Derinlikleri", "The Ember Depths"),
    ("BOLUM3_ALT", "Son ışık taşı", "The last beacon"),
    ("HINT_YURU", "Ok tuşları ya da A D: yürü", "Arrow keys or A D: move"),
    ("HINT_ZIPLA", "Boşluk: zıpla", "Space: jump"),
    ("HINT_MESALE", "Meşaleye dokun: kontrol noktası", "Touch a torch: checkpoint"),
    ("HINT_YUKSEK", "Basılı tut: daha yükseğe zıpla", "Hold to jump higher"),
    ("HINT_BOCEK", "Böceklerin üstüne zıpla", "Jump on the beetles"),
    ("HINT_DUVAR", "Duvara doğru bas, sonra zıpla: duvardan sek", "Hold toward a wall, then jump"),
    ("HINT_ATIL", "Shift / X: atıl — yön tuşlarıyla 8 yöne", "Shift / X: dash — 8 directions"),
    ("HINT_GOLGE", "Gölgeler ışıktan kaçar. Atılırken çarp: dağılırlar",
     "Shades flee from light. Dash into them to scatter them"),
    ("HINT_YUKARI", "Yukarı + atıl", "Up + dash"),
    ("HINT_SANDIK", "Sandığı plakaya it: kapı açılır", "Push the crate onto the plate"),
    ("HINT_ASANSOR", "Taş platformlar seni taşır", "Stone platforms will carry you"),
    ("HINT_KOPRU", "Köprü sallanır — dikkat", "The bridge sways — careful"),
    ("HINT_SARKAC", "Zamanlamanı bekle", "Wait for your moment"),
    ("HINT_YAY", "Mantarlar seni fırlatır", "Mushrooms launch you"),
    ("HINT_DUSEN", "Çatlak taşlar çöker", "Cracked stones crumble"),
    ("BILDIRIM_MESALE", "Meşale yandı — ilerleme kaydedildi", "Torch lit — progress saved"),
    ("BILDIRIM_KOR", "Kor: bir alev geri geldi", "Ember: a flame restored"),
    ("BILDIRIM_KAC", "Lav yükseliyor — tırman!", "The lava is rising — climb!"),
    ("SONUC_BASLIK", "Işık Taşı yandı!", "The beacon is lit!"),
    ("SONUC_SURE", "Süre: {0}", "Time: {0}"),
    ("SONUC_KIVILCIM", "Kıvılcım: {0} / {1}", "Sparks: {0} / {1}"),
    ("SONUC_OLUM", "Sönme: {0}", "Deaths: {0}"),
    ("DEVAM", "Devam", "Continue"),
    ("SON_BASLIK", "Üç ışık yeniden yandı", "The three lights burn again"),
    ("SON_ALT", "Köyün üstündeki karanlık dağılıyor. Teşekkürler, Fener.",
     "The darkness over the village fades. Thank you, Fener."),
    ("SON_MENU", "Ana menü", "Main menu"),
]


def translations_csv():
    def q(s):
        return '"' + s.replace('"', '""') + '"' if ("," in s or '"' in s) else s
    return "\n".join(",".join(q(c) for c in row) for row in TRANSLATIONS) + "\n"


# SDL anahtar kodları (SDL_keycode.h)
K = {"space": 32, "esc": 27, "enter": 13, "a": 97, "d": 100, "w": 119, "s": 115, "x": 120,
     "k": 107, "z": 122, "c": 99, "j": 106, "p": 112,
     "right": 1073741903, "left": 1073741904, "down": 1073741905, "up": 1073741906,
     "lshift": 1073742049}
# Gamepad: SDL_GameControllerButton / SDL_GameControllerAxis
PAD = {"a": 0, "b": 1, "x": 2, "y": 3, "start": 6, "lb": 9, "rb": 10, "up": 11, "down": 12,
       "left": 13, "right": 14}


def input_json():
    def key(k, name):
        return {"type": "key", "code": K[k], "name": name}

    def pad(b):
        return {"type": "pad", "code": PAD[b]}

    def axis(a, d):
        return {"type": "axis", "code": a, "direction": d, "deadZone": 0.35}

    actions = {
        "move_left": [key("a", "A"), key("left", "Left"), pad("left"), axis(0, -1.0)],
        "move_right": [key("d", "D"), key("right", "Right"), pad("right"), axis(0, 1.0)],
        "move_up": [key("w", "W"), key("up", "Up"), pad("up"), axis(1, -1.0)],
        "move_down": [key("s", "S"), key("down", "Down"), pad("down"), axis(1, 1.0)],
        "jump": [key("space", "Space"), key("z", "Z"), key("c", "C"), pad("a")],
        "dash": [key("lshift", "Left Shift"), key("x", "X"), key("k", "K"), pad("x"), pad("rb"),
                 {"type": "axis", "code": 5, "direction": 1.0, "deadZone": 0.5}],
        "pause": [key("esc", "Escape"), key("p", "P"), pad("start")],
        "ui_left": [key("left", "Left"), key("a", "A"), pad("left"), axis(0, -1.0)],
        "ui_right": [key("right", "Right"), key("d", "D"), pad("right"), axis(0, 1.0)],
        "ui_up": [key("up", "Up"), key("w", "W"), pad("up"), axis(1, -1.0)],
        "ui_down": [key("down", "Down"), key("s", "S"), pad("down"), axis(1, 1.0)],
        "ui_accept": [key("enter", "Return"), key("space", "Space"), pad("a")],
        "ui_cancel": [key("esc", "Escape"), pad("b")],
    }
    return {"version": 1, "actions": actions}


def write_all(root):
    write_scene(root, "Menu.json", menu())
    write_scene(root, "Pause.json", pause())
    write_scene(root, "Ending.json", ending())
    with open(os.path.join(root, "translations.csv"), "w", encoding="utf-8") as f:
        f.write(translations_csv())
    with open(os.path.join(root, "input.json"), "w", encoding="utf-8") as f:
        json.dump(input_json(), f, ensure_ascii=False, indent=2)
        f.write("\n")
