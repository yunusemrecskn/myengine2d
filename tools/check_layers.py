#!/usr/bin/env python3
"""Katman kuralı denetimi (Faz B, docs/BUYUK_PLAN.md).

Motorun kaynakları katmanlara ayrılır; bir dosya yalnız kendi katmanını ve
ALTINDAKİLERİ include edebilir:

    Core < Platform < RHI < Renderer, Audio < Assets < Scene < Physics
         < Systems < SceneRender < Gameplay < Runtime < Api < Editor < Apps

Api = kullanıcı script'lerinin cephesi: Engine/Engine.h ve Engine/Gameplay/Script.h.
Her katmanı görür (sahne geçişi, fizik, ses…); motor kodu onları include etmez.

Renderer ile Audio aynı seviyededir ama birbirini bilmez. Üçüncü taraf:
ImGui yalnız Editor/Apps'te, SDL Core'da ve Platform'un altındaki hiçbir
katmanda kullanılmaz.

Klasör = katman: Engine/<Katman>/ (B5). Cephe başlıkları (Engine.h, Script.h)
Api katmanıdır; Editor/ ve main.cpp (Apps) motorun üstündedir. Eski yollardaki
yönlendirici başlıklar (COMPAT) denetlenmez, motor ve editör kodu onları
include edemez.

Kipler:
    check_layers.py             rapor: taban çizgisinde (tools/layers_baseline.txt)
                                olmayan YENİ ihlal varsa hata (çıkış 1)
    check_layers.py --update    taban çizgisini bugünkü ihlallerle yazar
    check_layers.py --strict    her ihlal hatadır (B7'den sonra)
    check_layers.py --list      bütün ihlalleri yazar
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE = os.path.join(ROOT, "tools", "layers_baseline.txt")

RANK = {
    "Core": 0, "Platform": 1, "RHI": 2, "Renderer": 3, "Audio": 3, "Assets": 4,
    "Scene": 5, "Physics": 6, "Systems": 7, "SceneRender": 8, "Gameplay": 9,
    "Runtime": 10, "Api": 11, "Editor": 12, "Apps": 13,
}

# Sıralamanın izin verdiği ama planın yasakladığı bağımlılıklar (B7):
# fizik çizimi bilmez (çokgen ayrıştırma Core'a, tilemap çarpıştırıcısı fiziğe taşınır).
FORBIDDEN = {("Physics", "Renderer"), ("Physics", "RHI")}

ENGINE = os.path.join(ROOT, "Engine")
# v5.0 yönlendiricileri: yalnız kullanıcı script'leri için (5.x boyunca).
API_FILES = {"Engine/Engine.h", "Engine/Gameplay/Script.h"}
COMPAT = {"Engine/ECS/Script.h", "Engine/ECS/Components.h", "Engine/Core/Input.h",
          "Engine/Scene/SceneManager.h"}
EXTENSIONS = (".h", ".hpp", ".cpp", ".mm", ".inl")


def layer_of(rel):
    """Depo köküne göreli yol ('/' ayraçlı) → katman adı; motor dışıysa None."""
    if rel in COMPAT:
        return None
    if rel in API_FILES:
        return "Api"
    parts = rel.split("/")
    if rel == "main.cpp":
        return "Apps"
    if parts[0] == "Editor":
        return "Editor"
    if parts[0] != "Engine" or len(parts) < 2:
        return None
    if len(parts) == 2:
        return None
    return parts[1] if parts[1] in RANK else None


def resolve(target):
    """Include yolu → depo köküne göreli dosya (Engine/ kökü önce); yoksa None."""
    for base, prefix in ((ENGINE, "Engine/"), (ROOT, "")):
        if os.path.isfile(os.path.join(base, target)):
            return prefix + target
    return None


INCLUDE = re.compile(r'^\s*#\s*(?:include|import)\s*([<"])([^>"]+)[>"]')


def third_party_violation(layer, target):
    name = target.replace("\\", "/")
    if "imgui" in name.lower() and layer not in ("Editor", "Apps"):
        return "imgui"
    if name.startswith("SDL") and RANK[layer] < RANK["Platform"]:
        return "SDL"
    return None


def collect():
    files = []
    for d in ("Engine", "Editor"):
        for base, _, names in os.walk(os.path.join(ROOT, d)):
            for n in names:
                if n.endswith(EXTENSIONS):
                    files.append(os.path.relpath(os.path.join(base, n), ROOT).replace(os.sep, "/"))
    if os.path.exists(os.path.join(ROOT, "main.cpp")):
        files.append("main.cpp")
    return sorted(files)


def violations():
    found = set()
    for rel in collect():
        layer = layer_of(rel)
        if layer is None:
            continue
        with open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace") as fh:
            for line in fh:
                m = INCLUDE.match(line)
                if not m:
                    continue
                target = m.group(2)
                tp = third_party_violation(layer, target)
                if tp:
                    found.add(f"{rel} -> {target}  [{layer} uses {tp}]")
                    continue
                if m.group(1) != '"':
                    continue
                resolved = resolve(target)
                if resolved in COMPAT:
                    found.add(f"{rel} -> {target}  [{layer} uses compat forwarder]")
                    continue
                target_layer = layer_of(resolved) if resolved else None
                if target_layer is None:
                    continue
                if (layer, target_layer) not in FORBIDDEN and (
                        target_layer == layer or RANK[target_layer] < RANK[layer]):
                    continue
                found.add(f"{rel} -> {target}  [{layer} -> {target_layer}]")
    return found


def main(argv):
    current = violations()
    if "--list" in argv:
        for v in sorted(current):
            print(v)
        print(f"{len(current)} ihlal")
        return 0
    if "--update" in argv:
        with open(BASELINE, "w", encoding="utf-8") as fh:
            fh.write("# tools/check_layers.py --update ile üretilir: bugünkü katman ihlalleri.\n")
            fh.write("# Faz B bu listeyi boşaltır; yeni ihlal eklenemez.\n")
            for v in sorted(current):
                fh.write(v + "\n")
        print(f"Taban çizgisi yazıldı: {len(current)} ihlal")
        return 0
    if "--strict" in argv:
        for v in sorted(current):
            print("İHLAL:", v)
        return 1 if current else 0
    baseline = set()
    if os.path.exists(BASELINE):
        with open(BASELINE, encoding="utf-8") as fh:
            baseline = {l.rstrip("\n") for l in fh if l.strip() and not l.startswith("#")}
    new = sorted(current - baseline)
    fixed = sorted(baseline - current)
    for v in new:
        print("YENİ İHLAL:", v)
    if fixed:
        print(f"{len(fixed)} ihlal giderildi; taban çizgisini güncelleyin: tools/check_layers.py --update")
    print(f"Katman denetimi: {len(current)} ihlal (taban çizgisi {len(baseline)}), {len(new)} yeni")
    return 1 if new else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
