"""Son Fener — sahne JSON'u kurmak için küçük yardımcılar.

Motorun sahne biçimi (Scene/SceneSerializer.cpp) ile birebir: bileşen adları,
alan adları ve birimler (piksel, derece). Yalnız varsayılandan farklı alanlar
yazılır; okuyucu eksik alanları varsayılanla doldurur.
"""

FONT = "fonts/PixelifySans.ttf"   # OFL 1.1 piksel yazı tipi (Türkçe karakterli)
TILE = 32

# Çarpışma katmanları (Scene/Components/Components.h → CollisionLayer)
L_DEFAULT, L_PLAYER, L_ENEMY, L_PICKUP, L_GROUND = 1, 2, 4, 8, 16
SOLIDS = L_DEFAULT | L_GROUND


def transform(x=0.0, y=0.0, rot=0.0, sx=1.0, sy=1.0):
    return {"position": [float(x), float(y), 0.0], "rotation": [0.0, 0.0, float(rot)],
            "scale": [float(sx), float(sy), 1.0]}


def entity(name, x=0.0, y=0.0, children=None, groups=None, **components):
    e = {"Tag": {"name": name}, "Transform": transform(x, y)}
    for k, v in components.items():
        if v is not None:
            e[k] = v
    if groups:
        e["Groups"] = list(groups)
    if children:
        e["Children"] = list(children)
    return e


def sprite(path, w, h, layer=0, color=(1, 1, 1, 1), frames=1, frame=0, blend=None,
           unshaded=False, flip_x=False, flip_y=False, nearest=True, wrap=None, tiling=None):
    s = {"texturePath": path, "size": [float(w), float(h)], "color": [float(c) for c in color],
         "layer": layer}
    if frames > 1:
        s["uvOffset"] = [frame / frames, 0.0]
        s["uvSize"] = [1.0 / frames, 1.0]
    if blend:
        s["blend"] = blend
    if unshaded:
        s["unshaded"] = True
    if flip_x:
        s["flipX"] = True
    if flip_y:
        s["flipY"] = True
    if nearest:
        s["filter"] = "nearest"
    if wrap:
        s["wrap"] = wrap
    if tiling:
        s["tiling"] = [float(tiling[0]), float(tiling[1])]
    return s


def sprite_anim(frames, fps, loop=True, playing=True, count=None):
    return {"frameCount": count or frames, "columns": frames, "rows": 1, "fps": float(fps),
            "loop": loop, "playing": playing, "currentFrame": 0}


def light(color=(1, 1, 1), energy=1.0, radius=256, falloff=1.0, height=48, shadows=False,
          softness=2.0, enabled=True):
    return {"color": [float(c) for c in color], "energy": float(energy), "radius": float(radius),
            "falloff": float(falloff), "height": float(height), "shadows": shadows,
            "shadowSoftness": float(softness), "enabled": enabled}


def body(kind="Static", fixed_rotation=True, gravity=1.0, damping=0.0, angular_damping=0.05,
         bullet=False):
    return {"type": kind, "fixedRotation": fixed_rotation, "gravityScale": float(gravity),
            "linearDamping": float(damping), "angularDamping": float(angular_damping),
            "bullet": bullet, "canSleep": True}


def box(w, h, offset=(0, 0), category=L_DEFAULT, mask=0xFFFF, friction=0.6, density=1.0,
        sensor=False, one_way=False, restitution=0.0):
    b = {"size": [float(w), float(h)], "offset": [float(offset[0]), float(offset[1])],
         "category": category, "mask": mask, "friction": float(friction), "density": float(density),
         "isSensor": sensor, "restitution": float(restitution)}
    if one_way:
        b["oneWay"] = True
    return b


def circle(r, category=L_DEFAULT, mask=0xFFFF, density=1.0):
    return {"radius": float(r), "offset": [0.0, 0.0], "category": category, "mask": mask,
            "friction": 0.4, "density": float(density), "isSensor": False, "restitution": 0.0}


def capsule(radius, height, offset=(0, 0), category=L_DEFAULT, mask=0xFFFF):
    return {"radius": float(radius), "height": float(height), "horizontal": False,
            "offset": [float(offset[0]), float(offset[1])], "category": category, "mask": mask,
            "friction": 0.0, "density": 1.0, "isSensor": False, "restitution": 0.0}


def character(gravity=1.0, snap=6.0, push=0.5, max_angle=46.0):
    return {"gravityScale": float(gravity), "floorSnap": float(snap), "pushForce": float(push),
            "floorMaxAngle": float(max_angle), "stopOnSlope": True}


def script(name, **props):
    s = {"name": name}
    if props:
        out = {}
        for k, v in props.items():
            if isinstance(v, tuple):
                v = [float(x) for x in v]
            out[k] = v
        s["properties"] = out
    return s


def text(value, size=24, color=(1, 1, 1, 1), layer=12, centered=True, screen=False, anchor=(0, 1),
         unshaded=True):
    t = {"text": value, "fontPath": FONT, "fontSize": float(size),
         "color": [float(c) for c in color], "layer": layer, "scale": 1.0, "centered": centered,
         "screenSpace": screen, "anchor": [float(anchor[0]), float(anchor[1])]}
    if unshaded:
        t["unshaded"] = True
    return t


def emitter(rate=40, max_particles=256, radius=4, life=(0.6, 1.2), vel_min=(-40, 60),
            vel_max=(40, 140), gravity=-300, size=(10, 0), c0=(1, 0.8, 0.2, 1), c1=(1, 0.2, 0, 0),
            layer=8, blend="mix", unshaded=False, emitting=True, texture=""):
    return {"emitting": emitting, "emissionRate": float(rate), "maxParticles": max_particles,
            "spawnRadius": float(radius), "lifeMin": float(life[0]), "lifeMax": float(life[1]),
            "velMin": [float(v) for v in vel_min], "velMax": [float(v) for v in vel_max],
            "gravity": float(gravity), "sizeStart": float(size[0]), "sizeEnd": float(size[1]),
            "colorStart": [float(c) for c in c0], "colorEnd": [float(c) for c in c1],
            "texturePath": texture, "layer": layer, "blend": blend, "unshaded": unshaded,
            "preview": False, "autoDestroy": False}


def gpu_particles(amount=200, lifetime=2.0, shape="point", extents=(8, 8), direction=90.0,
                  spread=30.0, speed=(40, 80), gravity=(0, 0), damping=0.0, size=(6, 0),
                  size_random=0.3, c0=(1, 1, 1, 1), c1=(1, 1, 1, 0), blend="add",
                  unshaded=True, emitting=True, one_shot=False, explosiveness=0.0,
                  preprocess=0.0, layer=9, seed=1, align=False, aspect=1.0, spin=(0, 0)):
    return {"emitting": emitting, "amount": amount, "lifetime": float(lifetime),
            "explosiveness": float(explosiveness), "oneShot": one_shot,
            "preprocess": float(preprocess), "speedScale": 1.0, "seed": seed, "shape": shape,
            "extents": [float(extents[0]), float(extents[1])], "direction": float(direction),
            "spread": float(spread), "speedMin": float(speed[0]), "speedMax": float(speed[1]),
            "gravity": [float(gravity[0]), float(gravity[1])], "damping": float(damping),
            "spinMin": float(spin[0]), "spinMax": float(spin[1]), "alignToVelocity": align,
            "sizeStart": float(size[0]), "sizeEnd": float(size[1]), "sizeRandom": float(size_random),
            "aspect": float(aspect), "colorStart": [float(c) for c in c0],
            "colorEnd": [float(c) for c in c1], "texturePath": "", "layer": layer, "blend": blend,
            "unshaded": unshaded, "preview": False}


def line(points, width=3.0, color=(1, 1, 1, 1), end_color=None, layer=8, unshaded=False,
         joint="round", cap="round"):
    l = {"points": [[float(p[0]), float(p[1])] for p in points], "width": float(width),
         "color": [float(c) for c in color], "layer": layer, "joint": joint,
         "beginCap": cap, "endCap": cap, "closed": False, "blend": "mix", "unshaded": unshaded,
         "texturePath": "", "textureMode": "stretch", "sharpLimit": 2.0}
    if end_color:
        l["gradient"] = True
        l["endColor"] = [float(c) for c in end_color]
    return l


def shader(path, params=None, textures=None):
    m = {"shader": path, "params": params or {}}
    if textures:
        m["textures"] = textures
    return m


def anim_player(clips, autoplay="", speed=1.0):
    return {"autoplay": autoplay, "speed": float(speed), "animations": clips}


def clip(name, length, tracks, loop="none"):
    return {"name": name, "length": float(length), "loop": loop, "tracks": tracks}


def track(target, prop, keys):
    """keys: [(t, value, ease?)] — value sayı ya da liste."""
    out = []
    for k in keys:
        t, v = k[0], k[1]
        vv = list(v) if isinstance(v, (list, tuple)) else [v]
        while len(vv) < 4:
            vv.append(0.0)
        jk = {"t": float(t), "v": [float(x) for x in vv]}
        if len(k) > 2 and k[2]:
            jk["ease"] = k[2].lower()
        out.append(jk)
    return {"target": target, "property": prop, "keys": out}


def event_track(target, events):
    return {"target": target, "events": True, "keys": [{"t": float(t), "name": n} for t, n in events]}


# ── Arayüz ─────────────────────────────────────────────────────────────────
def rect(anchor_min=(0.5, 0.5), anchor_max=None, off_min=(-100, -25), off_max=(100, 25),
         min_size=None, visible=True, mouse=None, autofocus=False, expand_x=False):
    r = {"anchorMin": [float(a) for a in anchor_min],
         "anchorMax": [float(a) for a in (anchor_max or anchor_min)],
         "offsetMin": [float(o) for o in off_min], "offsetMax": [float(o) for o in off_max]}
    if min_size:
        r["minSize"] = [float(m) for m in min_size]
    if not visible:
        r["visible"] = False
    if mouse:
        r["mouseFilter"] = mouse
    if autofocus:
        r["autoFocus"] = True
    if expand_x:
        r["expandX"] = True
    return r


def full_rect(margin=0, **kw):
    return rect((0, 0), (1, 1), (margin, margin), (-margin, -margin), **kw)


def anchored(anchor, size, offset=(0, 0), **kw):
    w, h = size
    return rect(anchor, anchor, (offset[0] - w / 2, offset[1] - h / 2),
                (offset[0] + w / 2, offset[1] + h / 2), **kw)


def style(color=(0.06, 0.07, 0.11, 0.92), border=(1.0, 0.75, 0.4, 0.35), width=2.0, radius=14.0):
    return {"color": [float(c) for c in color], "borderColor": [float(c) for c in border],
            "borderWidth": float(width), "cornerRadius": float(radius)}


def label(value, size=26, color=(1, 0.93, 0.8, 1), h="center", v="center", wrap=False):
    return {"text": value, "fontPath": FONT, "fontSize": float(size),
            "color": [float(c) for c in color], "hAlign": h, "vAlign": v, "wrap": wrap}


BUTTON_TEXT = (1.0, 0.93, 0.8, 1.0)


def button(value, size=26):
    return {"text": value, "fontPath": FONT, "fontSize": float(size),
            "textColor": list(BUTTON_TEXT),
            "normal": style((0.11, 0.12, 0.18, 0.95), (1.0, 0.75, 0.4, 0.22), 2, 12),
            "hover": style((0.19, 0.17, 0.22, 0.98), (1.0, 0.78, 0.42, 0.6), 2, 12),
            "pressed": style((0.30, 0.21, 0.13, 1.0), (1.0, 0.8, 0.45, 0.9), 2, 12),
            "disabledStyle": style((0.08, 0.08, 0.11, 0.7), (1, 1, 1, 0.06), 2, 12),
            "focusColor": [1.0, 0.72, 0.32, 1.0], "disabled": False,
            "toggleMode": False, "toggled": False}


def container(kind="vbox", spacing=12, padding=(0, 0, 0, 0), align="center", columns=2):
    return {"type": kind, "spacing": float(spacing), "padding": [float(p) for p in padding],
            "align": align, "columns": columns}


def slider(value=80, lo=0, hi=100, step=5):
    return {"value": float(value), "min": float(lo), "max": float(hi), "step": float(step),
            "trackColor": [0.2, 0.2, 0.28, 1.0], "fillColor": [1.0, 0.68, 0.3, 1.0],
            "knobColor": [1.0, 0.92, 0.78, 1.0], "disabled": False}


def checkbox(value, checked=True, size=24):
    return {"text": value, "fontPath": FONT, "fontSize": float(size), "checked": checked,
            "textColor": list(BUTTON_TEXT), "boxColor": [0.16, 0.16, 0.22, 1.0],
            "checkColor": [1.0, 0.72, 0.32, 1.0], "disabled": False}


def image(path, color=(1, 1, 1, 1), keep_aspect=True):
    return {"texturePath": path, "color": [float(c) for c in color], "keepAspect": keep_aspect}


def ui(name, rect_, children=None, **components):
    e = {"Tag": {"name": name}, "Transform": transform(), "UIRect": rect_}
    e.update({k: v for k, v in components.items() if v is not None})
    if children:
        e["Children"] = list(children)
    return e


def scene(name, entities, gravity=(0, -1800), music="", music_volume=0.5, environment=None,
          navigation=None, overlay=False):
    s = {"gravity": [float(gravity[0]), float(gravity[1])], "music": music,
         "musicVolume": float(music_volume)}
    if environment:
        s["environment"] = environment
    if navigation:
        s["navigation"] = navigation
    if overlay:   # üst katman: altındaki sahne donuk görünür (Scene.h SceneSettings::overlay)
        s["overlay"] = True
    return {"name": name, "entities": entities, "settings": s}


def environment(background, ambient, glow=0.8, threshold=0.8, spread=1.2, contrast=1.06,
                saturation=1.08, tint=(1, 1, 1), vignette=0.45, vignette_color=(0, 0, 0.02),
                brightness=1.0):
    return {
        "background": [float(c) for c in background],
        "ambientLight": [float(c) for c in ambient],
        "glow": {"enabled": True, "intensity": float(glow), "threshold": float(threshold),
                 "spread": float(spread)},
        "adjust": {"enabled": True, "brightness": float(brightness), "contrast": float(contrast),
                   "saturation": float(saturation), "tint": [float(c) for c in tint]},
        "vignette": {"enabled": True, "intensity": float(vignette), "smoothness": 0.55,
                     "color": [float(c) for c in vignette_color]},
    }
