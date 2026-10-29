#!/usr/bin/env python3
"""bench_suite.sh çıktısından rapor (report.md): python3 tools/bench_report.py <dizin>

Her senaryo ve motor için bütün koşuların kare süresi (ortalama ms; düşük = hızlı)
dağılımı: en iyi, medyan, en kötü ve değişkenlik (CV). Kat = karşı tarafın medyan
süresi / MyEngine'in medyan süresi (1'den büyük: MyEngine daha hızlı); ayrıca en iyi
koşulara göre kat. "Ayrışma" sütunu iki tarafın bütün koşularının çakışıp
çakışmadığını söyler: MyEngine'in EN KÖTÜ koşusu karşı tarafın EN İYİ koşusundan
iyiyse sonuç gürültüyle açıklanamaz (aynı şekilde tersi).
"""
import csv
import os
import statistics
import sys


def load(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            if r["senaryo"] == "?" or not r["kare_ort_ms"]:
                continue
            rows.append(r)
    return rows


def fnum(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def summarize(values):
    values = sorted(values)
    med = statistics.median(values)
    cv = statistics.pstdev(values) / statistics.mean(values) * 100 if len(values) > 1 else 0.0
    return values[0], med, values[-1], cv


def main():
    out = sys.argv[1]
    rows = load(os.path.join(out, "raw.csv"))
    engines = []
    for r in rows:
        if r["motor"] not in engines:
            engines.append(r["motor"])
    a = "MyEngine"
    b = next(e for e in engines if e != a)
    scenarios = []
    for r in rows:
        if r["senaryo"] not in scenarios:
            scenarios.append(r["senaryo"])
    images = {}
    ip = os.path.join(out, "images.txt")
    if os.path.exists(ip):
        for line in open(ip, encoding="utf-8", errors="replace"):
            parts = line.split(None, 1)
            if len(parts) == 2:
                images[parts[0]] = parts[1].strip()
    env = open(os.path.join(out, "env.txt"), encoding="utf-8", errors="replace").read() if os.path.exists(os.path.join(out, "env.txt")) else ""

    lines = ["# Render ölçümü: MyEngine 2D ↔ " + b, "",
             "Ham veri `raw.csv` (her koşu bir satır), ortam `env.txt`, son kare karşılaştırması `images.txt`.",
             "Süreler kare başına ortalama milisaniyedir (düşük = hızlı); her senaryo her motorda "
             f"{max(int(r['tur']) for r in rows)} kez, sıra her turda değişerek çalıştı.", "",
             "## Ortam", "", "```", env.strip(), "```", "",
             "## Kare süresi (ms, ortalama; tüm koşular)", "",
             f"| Senaryo | MyEngine en iyi / medyan / en kötü | CV | {b} en iyi / medyan / en kötü | CV | Kat (medyan) | Kat (en iyi) | Ayrışma |",
             "|---|---|---:|---|---:|---:|---:|---|"]
    summary = []
    for sc in scenarios:
        va = [fnum(r["kare_ort_ms"]) for r in rows if r["senaryo"] == sc and r["motor"] == a]
        vb = [fnum(r["kare_ort_ms"]) for r in rows if r["senaryo"] == sc and r["motor"] == b]
        va = [v for v in va if v]
        vb = [v for v in vb if v]
        if not va or not vb:
            lines.append(f"| {sc} | {'—' if not va else ''} | | {'—' if not vb else ''} | | | | eksik koşu |")
            continue
        sa, sb = summarize(va), summarize(vb)
        ratio_med = sb[1] / sa[1]
        ratio_best = sb[0] / sa[0]
        if sa[2] < sb[0]:
            sep = f"MyEngine hızlı (tüm koşular)"
        elif sb[2] < sa[0]:
            sep = f"{b} hızlı (tüm koşular)"
        else:
            sep = "çakışıyor (fark gürültü düzeyinde)"
        summary.append((sc, ratio_med, sep))
        lines.append(f"| {sc} | {sa[0]:.3f} / **{sa[1]:.3f}** / {sa[2]:.3f} | {sa[3]:.1f}% | "
                     f"{sb[0]:.3f} / **{sb[1]:.3f}** / {sb[2]:.3f} | {sb[3]:.1f}% | "
                     f"**{ratio_med:.2f}×** | {ratio_best:.2f}× | {sep} |")
    lines += ["", "Kat = " + b + " süresi / MyEngine süresi (1'den büyük: MyEngine daha hızlı). "
              "CV = standart sapma / ortalama (koşular arası tutarlılık).", ""]

    # İkincil ölçüler: medyan kare (p50) ve CPU süresi.
    lines += ["## Medyan kare süresi ve CPU süresi (medyanların medyanı, ms)", "",
              f"| Senaryo | MyEngine kare p50 | {b} kare p50 | MyEngine CPU | {b} CPU | MyEngine güncelleme | {b} güncelleme | MyEngine GPU |",
              "|---|---:|---:|---:|---:|---:|---:|---:|"]
    for sc in scenarios:
        def med(col, eng):
            vals = [fnum(r[col]) for r in rows if r["senaryo"] == sc and r["motor"] == eng]
            vals = [v for v in vals if v is not None]
            return f"{statistics.median(vals):.3f}" if vals else "—"
        lines.append(f"| {sc} | {med('kare_p50_ms', a)} | {med('kare_p50_ms', b)} | {med('cpu_p50_ms', a)} | "
                     f"{med('cpu_p50_ms', b)} | {med('guncelleme_p50_ms', a)} | {med('guncelleme_p50_ms', b)} | "
                     f"{med('gpu_p50_ms', a)} |")
    lines += ["", "CPU: MyEngine'de sahne çiziminin CPU süresi (SceneRenderer); Godot'da render CPU + kare kurulumu. "
              "Güncelleme: fizik senaryolarında adım süresi (MyEngine: Scene::onUpdate; Godot: TIME_PHYSICS_PROCESS). "
              "GPU: MyEngine'in komut tamponu GPU süresi (Godot bu değeri vermiyor).", ""]

    if images:
        lines += ["## Aynı görüntü denetimi (son kare, piksel piksel)", "", "| Senaryo | Sonuç |", "|---|---|"]
        for sc, res in images.items():
            lines.append(f"| {sc} | {res} |")
        lines.append("")

    phys = sorted({sc for sc in scenarios if "@" in sc})
    if phys:
        lines += ["## Fizik senaryoları: son kareler", "",
                  "Fizik çözücüleri farklı olduğu için görüntüler eşit olamaz; son kare yığının kapta kalıp "
                  "kalmadığını gösterir (`shots/a/<senaryo>.png` MyEngine, `shots/b/<senaryo>.png` " + b + "). "
                  "Yalnız iki tarafın da yığını kapta tuttuğu sayıdaki kıyas eşit şartlıdır.", ""]
        for sc in phys:
            lines.append(f"- `{sc}`: shots/a/{sc}.png · shots/b/{sc}.png")
        lines.append("")

    # Termal: koşuların hepsinde uyarı yok mu?
    therm = {r["termal"] for r in rows}
    lines += ["## Termal durum", "",
              "Her koşudan sonra `pmset -g therm` okundu: " +
              ("hiçbir koşuda termal ya da performans uyarısı yok." if therm <= {"uyari yok"} else
               "uyarılar: " + "; ".join(sorted(therm))), ""]
    with open(os.path.join(out, "report.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines[lines.index("## Kare süresi (ms, ortalama; tüm koşular)"):]))


if __name__ == "__main__":
    main()
