#!/usr/bin/env python3
"""Script API başvuru belgesi (C5.4): docs/API.md'yi başlık yorumlarından üretir.

    python3 tools/make_api_doc.py           # docs/API.md'yi yazar
    python3 tools/make_api_doc.py --check   # belge başlıklarla uyuşmuyorsa 1 döner (ctest api_doc)

Script'lerin gördüğü başlıklardan (Engine.h'ın içerdikleri) genel bölümdeki
işlev bildirimleri, hemen üstlerindeki // yorumlarıyla birlikte alınır; satır
içi gövdeler atlanır. "// ── Başlık ──" satırları alt başlık olur. Belgeyi elle
düzenlemeyin: başlıktaki yorumu düzeltip betiği çalıştırın.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "API.md")

# (başlık, belgede gösterilecek kapsamlar; boş = dosyadaki bütün genel kapsamlar)
HEADERS = [
    ("Gameplay/Script.h", ["Script"]),
    ("Scene/ScriptProperties.h", ["ScriptProperties"]),
    ("Platform/Input.h", ["Input"]),
    ("Platform/InputMap.h", ["InputMap"]),
    ("Scene/Scene.h", ["Entity"]),
    ("Runtime/SceneManager.h", ["SceneManager"]),
    ("Scene/GameData.h", ["GameData"]),
    ("Scene/Settings.h", ["Settings"]),
    ("Scene/EventBus.h", []),
    ("Scene/Timers.h", []),
    ("Scene/TweenManager.h", []),
    ("Physics/PhysicsQuery.h", []),
    ("Physics/PhysicsHelpers.h", []),
    ("Audio/AudioEngine.h", ["AudioEngine"]),
    ("Core/Random.h", ["Random"]),
    ("Core/MathUtils.h", []),
    ("Core/Localization.h", ["Localization"]),
    ("Core/BackgroundTasks.h", []),
]

POLICY = """\
## Sürüm ve kararlılık politikası

Script SDK'sı motorla aynı sürüm numarasını taşır (`MAJOR.MINOR.PATCH`, bkz.
`ProjectSettings::engineVersion()`). Kural, bu belgede listelenen ve
`<Engine.h>` ile gelen her şey içindir:

- **PATCH** (5.1.0 → 5.1.1): yalnız hata düzeltmesi. API değişmez; derlenmiş
  script modülü yeniden derlenmeden çalışmaya devam eder.
- **MINOR** (5.1 → 5.2): yalnız ekleme (yeni işlev, bileşen, alan, olay).
  Mevcut script'ler kaynak olarak değişmeden derlenir. Bileşen ya da `Script`
  düzeni değiştiyse modülün yeniden derlenmesi gerekir: motor eski modülü
  `myengine_module_abi` denetimiyle reddeder ve editör kaynakları kendiliğinden
  yeniden derler (`ModuleAbi::kInterfaceRevision`).
- **MAJOR** (5 → 6): bir şey kaldırılabilir ya da adı değişebilir. Önce en az
  bir MINOR sürüm boyunca eski ad yönlendirici olarak kalır ve
  `[[deprecated("yerine ...")]]` ile işaretlenir; CHANGELOG'da taşıma notu
  verilir. Eski include yolları (`ECS/Script.h`, `ECS/Components.h`,
  `Core/Input.h`) 5.x boyunca çalışır.
- **Dosya biçimleri:** sahne, prefab ve `project.json` okuyucuları eski
  biçimleri her zaman okur ve yeni biçimde yazar; daha yeni bir motorla
  kaydedilmiş proje açılınca uyarılır.
- Bu belgede olmayan başlıklar (editör, `Renderer/RHI`, sistemlerin iç işleri)
  iç ayrıntıdır; MINOR sürümde de değişebilir.
"""

SECTION = re.compile(r"^//\s*─+\s*(.+?)\s*─*\s*$")
SCOPE = re.compile(r"^(?:template\s*<[^>]*>\s*)?(class|struct|namespace)\s+(?:MYENGINE_API\s+)?([A-Za-z_]\w*)\b[^;]*$")
ACCESS = re.compile(r"^(public|private|protected)\s*:")
SKIP_DECL = re.compile(r"^(#|using\b|friend\b|static_assert\b|typedef\b|template\s*<[^>]*>\s*$|namespace\b)")


def strip_strings(line):
    """Ayraç sayımı için dizgi ve karakter sabitlerini boşaltır."""
    line = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
    line = re.sub(r"'(?:\\.|[^'\\])*'", "''", line)
    return line


def code_part(line):
    line = strip_strings(line)
    i = line.find("//")
    return line if i < 0 else line[:i]


def parse(path, wanted):
    """Kapsam adı → [(bölüm, yorum satırları, imza)] (genel bölüm, doğrudan üyeler)."""
    with open(os.path.join(ROOT, "Engine", path), encoding="utf-8") as f:
        lines = f.read().split("\n")
    out = {}
    order = []
    stack = []          # (ad, tür, gövde derinliği, erişim)
    depth = 0
    pending = []        # bildirimin hemen üstündeki yorumlar
    section = None
    in_block_comment = False
    i = 0
    pending_scope = None
    template = ""       # ayrı satırdaki template<...> ön eki
    while i < len(lines):
        raw = lines[i]
        line = raw.strip()
        i += 1
        if in_block_comment:
            if "*/" in line:
                in_block_comment = False
            continue
        if line.startswith("/*"):
            if "*/" not in line:
                in_block_comment = True
            continue
        top = stack[-1] if stack else None
        direct = top is not None and depth == top[2]
        if not line:
            pending = []
            continue
        if line.startswith("//"):
            if direct and top[3] == "public":
                m = SECTION.match(line)
                if m:
                    section = m.group(1)
                    pending = []
                elif not line.startswith("//  ═") and not set(line[2:].strip()) <= set("═─"):
                    pending.append(line[2:].rstrip()[1:] if line[2:3] == " " else line[2:].rstrip())
            continue
        code = code_part(raw)
        m = SCOPE.match(line) if (top is None or direct) else None
        if m and "(" not in line:
            pending_scope = (m.group(2), m.group(1))
            if "{" not in code:
                continue
        if pending_scope and "{" in code:
            name, kind = pending_scope
            pending_scope = None
            template = ""
            if top is not None and top[1] != "namespace":
                name = top[0] + "::" + name   # iç içe tür: TweenManager::Builder
            depth += code.count("{") - code.count("}")
            access = "private" if kind == "class" else "public"
            if top is not None and top[1] != "namespace":
                access = access if top[3] == "public" else "private"
            stack.append((name, kind, depth, access))
            section = None
            pending = []
            continue
        if direct:
            am = ACCESS.match(line)
            if am:
                stack[-1] = (top[0], top[1], top[2], am.group(1))
                pending = []
                continue
        if direct and top[3] == "public" and re.match(r"^template\s*<[^>]*>\s*$", line):
            template = line + " "
            continue
        if direct and top[3] == "public" and "(" in code and not SKIP_DECL.match(line) \
                and not line.startswith(("return", "if", "for", "while", "}", "MYENGINE_")):
            # Bildirimi ";" ya da gövdenin "{"'sine kadar topla; gövdeyi atla.
            sig = [line]
            text = code
            while "{" not in text and ";" not in text and i < len(lines):
                nxt = lines[i].strip()
                i += 1
                sig.append(nxt)
                text = code_part(nxt)
            joined = " ".join(s for s in sig)
            body = 0
            if "{" in text:
                body = text.count("{") - text.count("}")
                cut = code_part(joined)
                joined = cut[:cut.find("{")].rstrip()
                while body > 0 and i < len(lines):
                    c = code_part(lines[i])
                    i += 1
                    body += c.count("{") - c.count("}")
            else:
                joined = code_part(joined).rstrip()
                joined = joined[:joined.rfind(";")].rstrip() if ";" in joined else joined
            joined = re.sub(r"\s+", " ", joined).replace("( ", "(").replace(" )", ")")
            joined = re.sub(r"\s*(override|final)\s*$", "", joined)
            joined = re.sub(r":\s*[A-Za-z_]\w*\s*\(.*$", "", joined) if re.match(r"^[A-Za-z_]\w*\s*\(", joined) else joined
            joined = template + joined.rstrip()
            template = ""
            name = top[0]
            if not wanted or name in wanted:
                if name not in out:
                    out[name] = []
                    order.append(name)
                out[name].append((section, list(pending), joined + ";"))
            pending = []
            continue
        template = ""
        delta = code.count("{") - code.count("}")
        depth += delta
        pending = []
        while stack and depth < stack[-1][2]:
            stack.pop()
            section = None
    return [(n, out[n]) for n in order]


def render():
    parts = [
        "# Script API başvurusu",
        "",
        "> Bu dosya `tools/make_api_doc.py` ile başlık yorumlarından üretilir; elle düzenlemeyin.",
        "> Script'ler yalnız `#include <Engine.h>` yazar; buradaki her şey oradan gelir.",
        "> Kullanım örnekleri ve kavramlar: [README](../README.md), mimari: [MIMARI.md](MIMARI.md).",
        "",
        POLICY,
        "## İçindekiler",
        "",
    ]
    body = []
    merged = {}   # aynı adlı kapsamlar (Physics iki başlıkta) tek bölümde
    order = []
    for path, wanted in HEADERS:
        for name, members in parse(path, wanted):
            if name not in merged:
                merged[name] = ([], [])
                order.append(name)
            merged[name][0].append(path)
            merged[name][1].extend(members)
    for name in order:
        paths, members = merged[name]
        if True:
            anchor = re.sub(r"[^a-z0-9-]", "", name.lower())
            files = ", ".join(f"`{p}`" for p in paths)
            parts.append(f"- [{name}](#{anchor}) — {files} ({len(members)})")
            body.append(f"## {name}")
            body.append("")
            body.append(" · ".join(f"`#include \"{p}\"`" for p in paths) + " (Engine.h içerir)")
            body.append("")
            current = object()
            block = []

            def flush():
                if block:
                    body.append("```cpp")
                    body.extend(block)
                    body.append("```")
                    body.append("")
                    block.clear()

            for section, comments, sig in members:
                if section != current:
                    flush()
                    if section:
                        body.append(f"### {section}")
                        body.append("")
                    current = section
                for c in comments:
                    block.append("// " + c.strip() if c.strip() else "//")
                block.append(sig)
            flush()
    parts.append("")
    return "\n".join(parts + body).rstrip() + "\n"


def main():
    text = render()
    if "--check" in sys.argv:
        try:
            with open(OUT, encoding="utf-8") as f:
                current = f.read()
        except OSError:
            current = ""
        if current != text:
            print("docs/API.md başlıklarla uyuşmuyor: python3 tools/make_api_doc.py")
            return 1
        print("docs/API.md güncel")
        return 0
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print("yazıldı:", os.path.relpath(OUT, ROOT), f"({text.count(chr(10))} satır)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
