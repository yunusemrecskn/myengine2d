#!/usr/bin/env python3
"""Oyun tarafı saflık denetimi (Faz B4, docs/BUYUK_PLAN.md).

Dışa aktarılan oyunun çalıştırıcısı editörü ve ImGui'yi taşımaz; script
SDK'sı da onların başlıklarını içermez. CTest'te `game_purity` olarak koşar.

    check_player.py --player <MyEnginePlayer> [--sdk <script_sdk.txt> --out <klasör>]
"""
import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Mangled adlarda da geçen parçalar (ör. _ZN5ImGui..., 9EditorApp).
FORBIDDEN_SYMBOLS = ("imgui", "EditorApp", "InspectorPanel", "ScriptBuilder", "GameExporter")


def check_player(path):
    nm = shutil.which("nm") or shutil.which("llvm-nm")
    if not nm:
        print("nm bulunamadı; çalıştırıcı sembol denetimi atlandı")
        return True
    res = subprocess.run([nm, path], capture_output=True, text=True, errors="replace")
    if res.returncode != 0:
        print(res.stderr)
        return False
    bad = [l for l in res.stdout.splitlines()
           if any(f.lower() in l.lower() for f in FORBIDDEN_SYMBOLS)]
    for l in bad[:20]:
        print("YASAK SEMBOL:", l)
    print(f"Oyun çalıştırıcısı: {len(bad)} editör/ImGui sembolü")
    return not bad


def check_sdk(sdk, out):
    # make_script_sdk.py editör/ImGui başlığı kopyalayacak olursa kendisi hata verir.
    res = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "make_script_sdk.py"),
                          "--sdk", sdk, "--out", out])
    if res.returncode != 0:
        return False
    for base, dirs, _ in os.walk(os.path.join(out, "include")):
        for d in dirs:
            if d in ("Editor", "imgui"):
                print("YASAK KLASÖR:", os.path.join(base, d))
                return False
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--player", required=True)
    ap.add_argument("--sdk")
    ap.add_argument("--out")
    args = ap.parse_args()
    ok = check_player(args.player)
    if args.sdk and args.out:
        ok = check_sdk(args.sdk, args.out) and ok
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
