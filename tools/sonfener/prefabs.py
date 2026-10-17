"""Son Fener prefab'ları (templates/sonfener/prefabs/*.prefab.json)."""
import json
import os

from scene_kit import (L_ENEMY, L_PLAYER, SOLIDS, body, box, capsule, character, circle, emitter,
                       entity, gpu_particles, light, line, script, shader, sprite, sprite_anim)

WARM = (1.0, 0.78, 0.48)


def player():
    visual = entity("Gorsel", 0, 4, Sprite=sprite("art/player.png", 48, 48, layer=10, frames=15),
                    ShaderMaterial=shader("shaders/vurus_parlamasi.shader", {"miktar": 0.0}))
    halo = entity("Hale", 0, 0, Sprite=sprite("art/glow.png", 150, 150, layer=9,
                                              color=(1.0, 0.72, 0.38, 0.22), blend="add",
                                              unshaded=True, nearest=False))
    lantern = entity("Fener", 15, -1, children=[halo],
                     Sprite=sprite("art/lantern.png", 16, 22, layer=11, unshaded=True),
                     Light2D=light(WARM, 1.5, 330, falloff=1.0, height=40, shadows=True,
                                   softness=2.5))
    scarf = entity("Atki", 0, 0, Line2D=line([(0, 9), (-4, 9), (-8, 9), (-12, 9), (-16, 9), (-20, 9)],
                                             width=3.5, color=(1, 0.62, 0.22, 1),
                                             end_color=(0.7, 0.43, 0.15, 0.9), layer=9))
    trail = entity("Iz", 0, 0, ParticleEmitter=emitter(
        rate=110, max_particles=160, radius=7, life=(0.18, 0.32), vel_min=(-20, -20),
        vel_max=(20, 20), gravity=0, size=(7, 0), c0=(1, 0.72, 0.32, 0.85),
        c1=(0.55, 0.3, 0.95, 0), layer=9, blend="add", unshaded=True, emitting=False))
    dust = entity("Toz", 0, 0, ParticleEmitter=emitter(
        rate=0, max_particles=96, radius=6, life=(0.25, 0.5), vel_min=(-70, 10), vel_max=(70, 70),
        gravity=-160, size=(5, 0), c0=(0.72, 0.7, 0.78, 0.7), c1=(0.5, 0.5, 0.6, 0), layer=11,
        emitting=False))
    return entity("Player", children=[visual, lantern, scarf, trail, dust], groups=["player"],
                  RigidBody=body("Kinematic"),
                  CapsuleCollider=capsule(9, 40, category=L_PLAYER, mask=SOLIDS),
                  CharacterBody=character(1.0, 6.0, 0.6),
                  Script=script("Player"))


def spark():
    halo = entity("Hale", 0, 0, Sprite=sprite("art/glow.png", 44, 44, layer=7,
                                              color=(1.0, 0.8, 0.35, 0.35), blend="add",
                                              unshaded=True, nearest=False))
    return entity("Kivilcim", children=[halo],
                  Sprite=sprite("art/spark.png", 16, 16, layer=8, frames=4, blend="add",
                                unshaded=True, color=(1, 0.96, 0.75, 1)),
                  SpriteAnimation=sprite_anim(4, 7), Script=script("Spark"))


def ember():
    halo = entity("Hale", 0, 0, Sprite=sprite("art/glow.png", 80, 80, layer=7,
                                              color=(1.0, 0.45, 0.15, 0.4), blend="add",
                                              unshaded=True, nearest=False))
    return entity("Kor", children=[halo],
                  Sprite=sprite("art/ember.png", 20, 24, layer=8, frames=4, unshaded=True),
                  SpriteAnimation=sprite_anim(4, 9),
                  Light2D=light((1.0, 0.5, 0.2), 0.9, 110, falloff=1.4),
                  Script=script("Ember"))


def torch():
    base = entity("Kaide", 0, -22, Sprite=sprite("art/torch.png", 16, 32, layer=6))
    flame = entity("Alev", 0, 2, Sprite=sprite("art/flame.png", 16, 24, layer=7, frames=4,
                                               unshaded=True, color=(1, 1, 1, 0)),
                   SpriteAnimation=sprite_anim(4, 10))
    halo = entity("Hale", 0, 2, Sprite=sprite("art/glow.png", 110, 110, layer=6,
                                              color=(1.0, 0.6, 0.28, 0.0), blend="add",
                                              unshaded=True, nearest=False))
    return entity("Mesale", children=[base, flame, halo],
                  Light2D=light((1.0, 0.62, 0.32), 1.4, 300, falloff=1.0, height=48, shadows=True,
                                softness=2.0, enabled=False),
                  Script=script("Torch"))


def shade():
    eyes = entity("Gozler", 0, 0, Sprite=sprite("art/shade_eyes.png", 48, 48, layer=10,
                                                blend="add", unshaded=True))
    halo = entity("Hale", 0, 3, Sprite=sprite("art/glow.png", 56, 40, layer=9,
                                              color=(1.0, 0.3, 0.8, 0.18), blend="add",
                                              unshaded=True, nearest=False))
    return entity("Golge", children=[halo, eyes],
                  RigidBody=body("Kinematic"),
                  CircleCollider=circle(13, category=L_ENEMY, mask=SOLIDS),
                  CharacterBody=character(0.0, 0.0, 0.0),
                  NavigationAgent={"speed": 105.0, "arriveDistance": 8.0, "repathInterval": 0.35,
                                   "autoMove": True, "followTarget": ""},
                  Sprite=sprite("art/shade.png", 48, 48, layer=9, frames=4),
                  SpriteAnimation=sprite_anim(4, 6),
                  ShaderMaterial=shader("shaders/cozulme.shader",
                                        {"miktar": 0.0, "kenar_rengi": [0.8, 0.4, 1.0, 1.0],
                                         "olcek": 1.5},
                                        {"gurultu": "shaders/gurultu.png"}),
                  Script=script("Shade"))


def beetle():
    return entity("Bocek",
                  RigidBody=body("Kinematic"),
                  BoxCollider=box(34, 20, offset=(0, -6), category=L_ENEMY, mask=SOLIDS),
                  CharacterBody=character(1.0, 6.0, 0.0),
                  Sprite=sprite("art/beetle.png", 48, 32, layer=8, frames=5),
                  SpriteAnimation=sprite_anim(5, 8, count=4),
                  Script=script("Beetle"))


def crate():
    return entity("Sandik", groups=["sandik"],
                  RigidBody=body("Dynamic", fixed_rotation=False, damping=0.3, angular_damping=0.5),
                  BoxCollider=box(30, 30, friction=0.7, density=2.0),
                  Sprite=sprite("art/crate.png", 32, 32, layer=6))


def spring():
    return entity("Yay", Sprite=sprite("art/spring.png", 32, 24, layer=6, frames=2),
                  Script=script("Spring"))


def falling():
    visual = entity("Gorsel", 0, 0, Sprite=sprite("art/falling.png", 64, 16, layer=6))
    return entity("DusenPlatform", children=[visual],
                  RigidBody=body("Kinematic"),
                  BoxCollider=box(62, 14, friction=0.8),
                  Script=script("FallingPlatform"))


ALL = {
    "player": player, "spark": spark, "ember": ember, "torch": torch, "shade": shade,
    "beetle": beetle, "crate": crate, "spring": spring, "falling": falling,
}


def write_all(root):
    out_dir = os.path.join(root, "prefabs")
    os.makedirs(out_dir, exist_ok=True)
    for name, fn in ALL.items():
        e = fn()
        e["Transform"]["position"] = [0.0, 0.0, 0.0]
        with open(os.path.join(out_dir, f"{name}.prefab.json"), "w", encoding="utf-8") as f:
            json.dump({"name": name, "prefab": True, "entities": [e]}, f, ensure_ascii=False, indent=1)
            f.write("\n")


def instance(kind, name, x, y):
    """Sahnede prefab örneği (yalnız ad + dönüşüm)."""
    return {"Tag": {"name": name}, "Prefab": {"source": f"prefabs/{kind}.prefab.json"},
            "Transform": {"position": [float(x), float(y), 0.0], "rotation": [0.0, 0.0, 0.0],
                          "scale": [1.0, 1.0, 1.0]}}
