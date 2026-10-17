#!/usr/bin/env python3
"""Paketlenmiş uygulama için script SDK'sı üretir.

Derleme klasöründeki script_sdk.txt (CMake'in yazdığı, mutlak yollu) okunur;
script'lerin include edebileceği bütün başlıkların kapanışı derleyicinin
bağımlılık çıktısıyla (-M -MG) bulunur ve yalnız onlar <out>/include altına,
kendi include köküne göre göreli yollarıyla kopyalanır. Sonra <out>/script_sdk.txt
aynı tanım ve bayraklarla, "include include" (göreli) olarak yazılır.

    python3 tools/make_script_sdk.py --sdk build/mac-dist/script_sdk.txt --out <engine>/sdk
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ENGINE_DIRS = ["Core", "ECS", "Renderer", "Scene", "Systems", "Physics", "Audio", "Assets"]
ENGINE_TOP = ["Engine.h", "Application.h"]
# Script'ler editörü ve ImGui'yi görmez (oyun çalıştırıcısında yoklar).
FORBIDDEN_DIRS = {"Editor", "imgui"}


def parse_sdk(path):
    sdk = {"version": "", "std": "c++17", "target": "", "arch": [], "include": [],
           "system": [], "define": [], "option": [], "link": [], "lib": []}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            key, _, value = line.partition(" ")
            if not value:
                continue
            if key in ("version", "std", "target"):
                sdk[key] = value
            elif key in sdk:
                sdk[key].append(value)
    return sdk


def dep_tokens(text):
    """-M çıktısındaki yolları (kaçışlı boşluklar dahil) çözer."""
    text = text.replace("\\\n", " ")
    tokens, cur, i = [], "", 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text) and text[i + 1] in " #\\":
            cur += text[i + 1]
            i += 2
            continue
        if c.isspace():
            if cur:
                tokens.append(cur)
                cur = ""
        else:
            cur += c
        i += 1
    if cur:
        tokens.append(cur)
    return [t for t in tokens if not t.endswith(":")]


def main():
    # Windows'ta çıktı yönlendirilince konsol kodlaması cp1252 olur; Türkçe
    # iletiler (başlık, →) yazılamayıp betik düşmesin.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdk", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--cxx", default="clang++")
    args = ap.parse_args()

    sdk = parse_sdk(args.sdk)
    src_root = sdk["include"][0]
    roots = [os.path.realpath(p) for p in sdk["include"] + sdk["system"]]

    # Script'lerin görebileceği bütün motor başlıkları + Engine.h.
    headers = list(ENGINE_TOP)
    for d in ENGINE_DIRS:
        for base, _, files in os.walk(os.path.join(src_root, d)):
            for name in files:
                if name.endswith((".h", ".hpp", ".inl")):
                    rel = os.path.relpath(os.path.join(base, name), src_root)
                    # Backend'e özel (GL/Vulkan) başlıklar bu dağıtımda yok.
                    if "RHI/GLDevice" in rel or "RHI/VulkanDevice" in rel:
                        continue
                    headers.append(rel.replace(os.sep, "/"))

    deps = None
    cxx = shutil.which(args.cxx)
    if cxx:
        with tempfile.TemporaryDirectory() as tmp:
            tu = os.path.join(tmp, "sdk_probe.cpp")
            with open(tu, "w", encoding="utf-8") as f:
                for h in headers:
                    f.write(f'#include "{h}"\n')
            cmd = [cxx, "-std=" + sdk["std"], "-x", "c++", "-M", "-MG", tu]
            cmd += ["-D" + d for d in sdk["define"]]
            cmd += ["-I" + p for p in sdk["include"]]
            for p in sdk["system"]:
                cmd += ["-isystem", p]
            if sdk["target"]:
                cmd.append("-mmacosx-version-min=" + sdk["target"])
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode == 0:
                deps = dep_tokens(res.stdout)
            else:
                sys.stderr.write(res.stderr[-2000:])
                print("uyarı: başlık kapanışı çıkarılamadı; başlık klasörleri tümüyle kopyalanacak")
    if deps is None:
        # Yedek yol (ör. Windows'ta clang yok): motor başlıkları ve sistem
        # köklerindeki bütün başlıklar.
        deps = [os.path.join(src_root, h) for h in headers]
        for r in sdk["system"]:
            for base, dirs, files in os.walk(r):
                dirs[:] = [d for d in dirs if d not in FORBIDDEN_DIRS]
                for name in files:
                    if name.endswith((".h", ".hpp", ".hxx", ".inl", ".ipp")):
                        deps.append(os.path.join(base, name))

    out_inc = os.path.join(args.out, "include")
    if os.path.isdir(args.out):
        shutil.rmtree(args.out)
    os.makedirs(out_inc)

    # Her include kökü SDK'da kendi klasörüne yansıtılır; iç içe kökler (ör.
    # deps/include ve deps/include/SDL2) dıştakinin alt klasörü olur. Böylece
    # hem <SDL2/SDL.h> hem "SDL_stdinc.h" yazımları aynen çözülür.
    def inside(child, parent):
        c, p = os.path.normcase(child), os.path.normcase(parent)
        return c == p or c.startswith(p + os.sep)
    engine = roots[0]
    systems = roots[len(sdk["include"]):]
    # Dış sistem kökleri (başka bir sistem kökünün içinde olmayanlar) kendi
    # klasörüne yansıtılır; iç içe kökler (deps/include/SDL2) onun alt klasörü.
    outer = [r for r in systems if not any(o != r and inside(r, o) for o in systems)]
    names, used = {}, {"engine"}
    for r in outer:
        base = "deps" if os.path.basename(r) == "include" else (os.path.basename(r) or "inc")
        name, n = base, 2
        while name in used:
            name, n = f"{base}{n}", n + 1
        used.add(name)
        names[r] = name
    mapped = [("include", "include/engine")]
    for r in systems:
        o = next(x for x in outer if inside(r, x))
        rel = os.path.relpath(r, o)
        mapped.append(("system", "include/" + names[o] +
                       ("" if rel == "." else "/" + rel.replace(os.sep, "/"))))

    copied = 0
    for dep in deps:
        real = os.path.realpath(dep)
        if not os.path.isfile(real) or real.endswith("sdk_probe.cpp"):
            continue
        o = next((x for x in outer if inside(real, x)), None)
        if o is not None:
            dst = os.path.join(out_inc, names[o], os.path.relpath(real, o))
        elif inside(real, engine):
            dst = os.path.join(out_inc, "engine", os.path.relpath(real, engine))
        else:
            continue   # Xcode / CommandLineTools sistem başlıkları kopyalanmaz
        parts = set(os.path.relpath(dst, out_inc).split(os.sep)[1:])
        if parts & FORBIDDEN_DIRS:
            sys.exit(f"hata: script SDK'sına editör/ImGui başlığı giriyor: {real}")
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(real, dst)
        copied += 1

    with open(os.path.join(args.out, "script_sdk.txt"), "w", encoding="utf-8") as f:
        f.write("# MyEngine script SDK (paketlenmiş uygulama)\n")
        f.write(f"version {sdk['version']}\n")
        f.write(f"std {sdk['std']}\n")
        if sdk["target"]:
            f.write(f"target {sdk['target']}\n")
        for a in sdk["arch"]:
            f.write(f"arch {a}\n")
        for key, path in mapped:
            f.write(f"{key} {path}\n")
        for d in sdk["define"]:
            f.write(f"define {d}\n")
        for o in sdk["option"]:
            f.write(f"option {o}\n")
        for l in sdk["link"]:
            f.write(f"link {l}\n")
        # Windows: motorun ve bağımlılıkların içe aktarım kütüphaneleri sdk/lib altına.
        if sdk["lib"]:
            os.makedirs(os.path.join(args.out, "lib"), exist_ok=True)
        for lib in sdk["lib"]:
            name = os.path.basename(lib)
            shutil.copy2(lib, os.path.join(args.out, "lib", name))
            f.write(f"lib lib/{name}\n")
    print(f"script SDK: {copied} başlık → {args.out}")


if __name__ == "__main__":
    main()
