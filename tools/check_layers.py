#!/usr/bin/env python3
"""Katman kuralı denetimi (Faz B, docs/BUYUK_PLAN.md).

Motorun kaynakları katmanlara ayrılır; bir dosya yalnız kendi katmanını ve
ALTINDAKİLERİ include edebilir:

    Core < RHI < Platform < Renderer, Audio < Assets < Scene < Physics
         < Systems < SceneRender < Gameplay < Runtime < Api < Editor < Apps

Api = kullanıcı script'lerinin cephesi: Engine/Engine.h ve Engine/Gameplay/Script.h.
Her katmanı görür (sahne geçişi, fizik, ses…); motor kodu onları include etmez.

Renderer ile Audio aynı seviyededir ama birbirini bilmez. RHI, Platform'un
altındadır: cihazlar SDL penceresini doğrudan alır, Platform'u bilmez; pencere
(Platform/Window) arka uca göre bayrakla açılıp cihazını kurar. Üçüncü taraf:
ImGui yalnız Editor/Apps'te, SDL Core'da kullanılmaz.

Klasör = katman: Engine/<Katman>/ (B5). Cephe başlıkları (Engine.h, Script.h)
Api katmanıdır; Editor/ ve main.cpp (Apps) motorun üstündedir. Eski yollardaki
yönlendirici başlıklar (COMPAT) denetlenmez, motor ve editör kodu onları
include edemez.

Satır içi statik yasağı (B9d): motor başlıkları (Engine/ altı; script SDK'sına
girer) değiştirilebilir statik veri taşımaz — static/inline değişken ya da satır
içi işlevin yerel statiği. Script modülü ya da DLL başlığı derleyince o verinin
kendi kopyasını alırdı (Random::seed'in motoru etkilememesi gibi, A3). const ve
constexpr olanlar değişmediği için serbesttir.

Kipler:
    check_layers.py --strict    her ihlal hatadır (ctest architecture_layers; B7'den beri)
    check_layers.py --list      bütün ihlalleri yazar
    check_layers.py             --strict ile aynı (taban çizgisi B7'de boşaldı ve kalktı)
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

RANK = {
    "Core": 0, "RHI": 1, "Platform": 2, "Renderer": 3, "Audio": 3, "Assets": 4,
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
    if name.startswith("SDL") and layer == "Core":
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


# static/inline değişken: const/constexpr değilse ve işlev bildirimi değilse.
MUTABLE_STATIC = re.compile(
    r"^\s*(?:static|inline|static\s+inline|inline\s+static|thread_local\s+static|static\s+thread_local)\s+"
    r"(?!constexpr\b)(?!const\b)(?!inline\b)(?!static\b)[^();]*?\b\w+(?:\[[^\]]*\])?\s*(?:=|\{|;)")


def static_violations():
    found = set()
    for rel in collect():
        if not rel.startswith("Engine/") or not rel.endswith((".h", ".hpp", ".inl")) or rel in COMPAT:
            continue
        with open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace") as fh:
            for number, line in enumerate(fh, 1):
                code = line.split("//", 1)[0]
                if MUTABLE_STATIC.match(code) and " operator" not in code:
                    found.add(f"{rel}:{number}: {code.strip()}  [başlıkta değiştirilebilir statik]")
    return found


def main(argv):
    current = violations() | static_violations()
    if "--list" in argv:
        for v in sorted(current):
            print(v)
        print(f"{len(current)} ihlal")
        return 0
    for v in sorted(current):
        print("İHLAL:", v)
    print(f"Katman denetimi: {len(current)} ihlal")
    return 1 if current else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
