#!/usr/bin/env python3
"""Reproducible render evidence, using only Python's standard library.

python3 tools/render_suite.py --out bench/results/render-quick --baseline build/render-baseline/MyEngineRenderBench
python3 tools/render_suite.py --profile smoke --out build/render-smoke --frames 120 --seconds 0 --reps 1 --warmup-seconds 0
python3 tools/render_suite.py --report bench/results/render-proof

Every requested backend/round must succeed. Captures are separate deterministic
runs; timing includes a GPU drain but no image readback or disk output. The
primary comparison set is fixed before measurement, including slow results.
"""
import argparse
import hashlib
import gzip
import shutil
import json
import math
import os
from pathlib import Path
import platform
import random
import re
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
SCENARIOS = "empty static scaled rotated moving sparse multitex tilemap tileedit particles text debug hierarchy overdraw litlayers lights glow shapes ui overdraw1 ysort churn lightgrid lightoverlap".split()
QUICK_LIMITS = dict(frames=360, seconds=1.0, warmup=60, warmup_seconds=.2, reps=3, pause=0.0, max_seconds=300.0)
EXTENDED_LIMITS = dict(frames=1200, seconds=10.0, warmup=120, warmup_seconds=2.0, reps=6, pause=2.0, max_seconds=0.0)


def defaults_for(profile):
    if profile in {"smoke","coverage"}:
        return dict(frames=120, seconds=0.0, warmup=30, warmup_seconds=0.0, reps=1, pause=0.0, max_seconds=120.0)
    return dict(QUICK_LIMITS if profile in {"quick", "gpu"} else EXTENDED_LIMITS)


def measurement_state():
    """Sample changing conditions only; hardware/git discovery belongs outside timing loops."""
    data = {"date": time.strftime("%Y-%m-%dT%H:%M:%S%z")}
    if sys.platform == "darwin":
        data["power"] = command_text(["pmset", "-g", "batt"])
        data["low_power"] = "\n".join(line for line in command_text(["pmset", "-g"]).splitlines() if "lowpowermode" in line)
        data["thermal_state"] = command_text(["osascript", "-l", "JavaScript", "-e", 'ObjC.import("Foundation"); $.NSProcessInfo.processInfo.thermalState'])
    return data


def execute(args, cwd=ROOT, env=None, timeout=300):
    return subprocess.run([str(a) for a in args], cwd=cwd, env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)


def sha256(path):
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else hashlib.sha256(stream.read()).hexdigest()


def command_text(args):
    try:
        result = execute(args, timeout=30)
        return (result.stdout + result.stderr).strip()
    except (OSError, subprocess.TimeoutExpired) as error:
        return "unavailable: " + str(error)


def environment():
    data = {"date": time.strftime("%Y-%m-%dT%H:%M:%S%z"), "system": platform.platform(),
            "machine": platform.machine(), "python": sys.version,
            "commit": command_text(["git", "rev-parse", "HEAD"]),
            "dirty_status": command_text(["git", "status", "--short"])}
    data["driver_environment"] = {key: value for key, value in os.environ.items()
                                  if key.startswith("MVK_CONFIG_") or key in {
                                      "MYENGINE_WORKERS", "MYENGINE_FUSED_BLOOM", "MYENGINE_POST_VERSIONS", "MYENGINE_Y_SORT", "MYENGINE_TILED_LIGHTS", "MYENGINE_BINDLESS", "MYENGINE_VK_SOLID_TEXTURE", "MYENGINE_VK_HALF_IO", "MYENGINE_VK_TIMESTAMP_INTERVAL", "MYENGINE_VK_FRAMES_IN_FLIGHT", "MYENGINE_FRAMES_IN_FLIGHT", "MYENGINE_GPU_TIMESTAMPS", "MYENGINE_GPU_ORDER", "MYENGINE_GL_RANGE_UPLOADS", "MYENGINE_VK_BUFFER_POOL", "MYENGINE_VK_DEVICE_LOCAL_STREAMS",
                                      "VK_DRIVER_FILES", "VK_ICD_FILENAMES", "SDL_VULKAN_LIBRARY"}}
    # Include only hardware facts, never hardware serial numbers or UUIDs.
    if sys.platform == "darwin":
        for key, args in {
            "cpu": ["sysctl", "-n", "machdep.cpu.brand_string"], "model": ["sysctl", "-n", "hw.model"],
            "memory_bytes": ["sysctl", "-n", "hw.memsize"], "os": ["sw_vers"],
            "power": ["pmset", "-g", "batt"], "low_power": ["pmset", "-g"], "thermal": ["pmset", "-g", "therm"],
            "thermal_state": ["osascript", "-l", "JavaScript", "-e", 'ObjC.import("Foundation"); $.NSProcessInfo.processInfo.thermalState']}.items():
            value = command_text(args)
            data[key] = "\n".join(line for line in value.splitlines() if "lowpowermode" in line) if key == "low_power" else value
    else:
        data["thermal"] = "unavailable: record platform-specific thermal/power controls externally"
    return data


def stable_power_error(state):
    """Power budget check shared by nominal and sustained thermal protocols."""
    if sys.platform != "darwin": return None
    if "AC Power" not in state.get("power", ""):
        return "controlled measurements require AC power"
    # Some adapters/transitions report AC while the battery is still draining.
    # That state cannot provide the same sustained power budget as stable AC.
    if re.search(r"\bdischarging\b", state.get("power", ""), re.IGNORECASE):
        return "controlled measurements reject a discharging battery, including while AC is reported"
    if not re.search(r"\blowpowermode\s+0\b", state.get("low_power", "")):
        return "controlled measurements require low power mode disabled"
    return None


def controlled_power_error(state):
    error=stable_power_error(state)
    if error or sys.platform != "darwin": return error
    # Fair pressure already changed throughput substantially in the same-binary
    # Metal control experiment. AC alone is insufficient; every recorded timing
    # boundary must be nominal, and an unavailable state is not proof of that.
    if state.get("thermal_state") != "0":
        return "controlled measurements require nominal thermal pressure (state 0)"
    return None


def record_measurement_state(path, run, phase):
    state=measurement_state()
    error=controlled_power_error(state)
    with Path(path).open("a") as stream:
        stream.write(json.dumps({"run":run,"phase":phase,"conditions_error":error,**state})+"\n")
    if error: raise RuntimeError(error+" "+phase+" "+run)
    return state


def experiment_environment(base, configuration, overrides):
    result=base.copy()
    if configuration.startswith("baseline-"): result.update(overrides)
    return result

def parse_experiment_overrides(values):
    allowed={"MYENGINE_TILED_LIGHTS", "MYENGINE_BINDLESS", "MYENGINE_VK_SOLID_TEXTURE", "MYENGINE_VK_HALF_IO", "MYENGINE_VK_TIMESTAMP_INTERVAL", "MYENGINE_VK_FRAMES_IN_FLIGHT", "MYENGINE_FRAMES_IN_FLIGHT", "MYENGINE_GPU_TIMESTAMPS", "MYENGINE_GPU_ORDER", "MYENGINE_GL_RANGE_UPLOADS", "MYENGINE_VK_BUFFER_POOL", "MYENGINE_VK_DEVICE_LOCAL_STREAMS","MYENGINE_Y_SORT","MYENGINE_FUSED_BLOOM","MYENGINE_POST_VERSIONS"}
    allowed.update({"MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS","MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS","MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS","MYENGINE_VK_INDEXED_MODE","MYENGINE_VK_DESCRIPTOR_MODE","MYENGINE_VK_SPRITE_COLOR","MYENGINE_VK_SOLID_SPRITES","MYENGINE_VK_RETAINED_PACKET_CAP","MYENGINE_VK_NO_SYNC2"})
    allowed.update({"MYENGINE_METAL_API","MYENGINE_METAL_SPRITE_PATH","MYENGINE_METAL_SPRITE_FETCH","MYENGINE_METAL_BLOOM","MYENGINE_METAL_TRANSFERS"})
    result={}
    for value in values:
        key,sep,setting=value.partition("=")
        if not sep or key not in allowed or not setting: raise ValueError("invalid benchmark toggle: "+value)
        result[key]=setting
    return result


def case(scenario, count=10000, size=(1280, 720), present=False, primary=True, scene=None):
    return {"scenario": scenario, "count": count, "width": size[0], "height": size[1],
            "present": present, "primary": primary, "scene": scene,
            "key": f"{scenario}-{count}-{size[0]}x{size[1]}-{'window' if present else 'offscreen'}"}


def image_tolerance(scenario, left, right):
    if scenario in {"lights", "litlayers", "lightgrid", "lightoverlap"}: return 2
    # The frozen GL/Metal SDF text outputs already differ by up to 2/255;
    # the current Metal text capture is bit-identical to its frozen baseline.
    cross_backend = left.split("-", 1)[1] != right.split("-", 1)[1]
    return 2 if scenario == "text" and cross_backend else 1


def cases_for(profile):
    if profile == "quick":
        # Fixed before measurement: three CPU/visibility and three GPU/state
        # workloads. The moving case cannot be dropped from the quick gate.
        return [case(sc, 100000 if sc in {"static", "moving", "sparse"} else 10000)
                for sc in "static moving sparse multitex lights glow".split()]
    if profile == "gpu":
        return [case("pan",10000),case("pan",100000),case("pan",100000,present=True,primary=False)]
    if profile == "coverage":
        # A short exploration/quality matrix, separate from the fixed six-case
        # performance gate. Includes odd HDR sizes and real presentation.
        return ([case(sc,primary=False) for sc in SCENARIOS]+[case("pan",100000,primary=False),
            case("glow",size=(1279,719),primary=False),case("ui",present=True,primary=False),
            case("glow",present=True,primary=False)])
    if profile == "smoke":
        return [case(sc) for sc in SCENARIOS]
    primary = [case(sc, 100000 if sc in {"static", "moving", "sparse"} else 10000)
               for sc in "static moving sparse multitex tilemap tileedit text lights glow overdraw".split()]
    secondary = [case(sc, present=True, primary=False) for sc in ("static", "ui", "glow")]
    secondary += [case(sc, size=(1920, 1080), primary=False) for sc in ("lights", "glow", "overdraw")]
    if profile == "full":
        existing = {c["key"] for c in primary + secondary}
        for sc in SCENARIOS:
            for present in (False, True):
                c = case(sc, present=present, primary=False)
                if c["key"] not in existing:
                    secondary.append(c); existing.add(c["key"])
        for sc in ("static", "scaled", "rotated", "moving", "sparse", "multitex", "hierarchy"):
            c = case(sc, 100000, primary=False)
            if c["key"] not in existing: secondary.append(c)
    return primary + secondary


def bootstrap_ratio(ratios, samples=10000):
    """Paired round bootstrap in log space; whole rounds are the resampling unit."""
    if not ratios or any(not math.isfinite(v) or v <= 0 for v in ratios):
        raise ValueError("speed ratios must be finite and positive")
    logs = [math.log(v) for v in ratios]
    center = math.exp(statistics.mean(logs))
    if len(logs) < 2: return center, None, None
    rng = random.Random(20261022)
    estimates = sorted(math.exp(statistics.mean(rng.choices(logs, k=len(logs)))) for _ in range(samples))
    return center, estimates[int(.025 * (samples - 1))], estimates[int(.975 * (samples - 1))]


def comparable(rows, left, right, metric="frame_avg_ms"):
    a = {r["round"]: r["result"][metric] for r in rows if r["configuration"] == left}
    b = {r["round"]: r["result"][metric] for r in rows if r["configuration"] == right}
    return [(a[i], b[i]) for i in sorted(a.keys() & b.keys()) if a[i] is not None and b[i] is not None]


def report(out):
    metadata = json.loads((out / "environment.json").read_text())
    plan = metadata["plan"]
    rows = [json.loads(line) for line in (out / "runs.jsonl").read_text().splitlines() if line.strip()] if (out / "runs.jsonl").exists() else []
    failures = json.loads((out / "failures.json").read_text()) if (out / "failures.json").exists() else []
    required = len(plan["cases"]) * len(plan["configurations"]) * plan["reps"]
    expected = {(c["key"], config, rep) for c in plan["cases"] for config in plan["configurations"] for rep in range(plan["reps"])}
    identities = {(r["case"], r["configuration"], r["round"]) for r in rows}
    tracked_rows=[json.loads(line) for line in (out/"tracked.jsonl").read_text().splitlines() if line.strip()] if (out/"tracked.jsonl").exists() else []
    tracked_expected={(c["key"],"current-"+b,rep) for c in plan.get("tracked_cases",[]) for b in plan["backends"] for rep in range(plan["reps"])}
    tracked_identities={(r["case"],r["configuration"],r["round"]) for r in tracked_rows}
    complete = (identities == expected and len(rows) == required and not failures and
                tracked_identities==tracked_expected and len(tracked_rows)==len(tracked_expected))
    protocol = plan["reps"] >= 6 and plan["frames"] >= 1200 and plan["seconds"] >= 10 and plan["warmup"] >= 120 and plan["warmup_seconds"] >= 2
    quick_protocol = (plan.get("profile") == "quick" and plan["reps"] >= 3 and plan["frames"] >= 360
                      and plan["seconds"] >= 1 and plan["warmup"] >= 60 and plan["warmup_seconds"] >= .2)
    broad_gate=plan.get("acceptance_version",1)>=3
    full_case_set={c["key"] for c in cases_for("quick")} <= {c["key"] for c in plan["cases"]}
    eligible = (protocol or quick_protocol) and (not broad_gate or full_case_set)
    protocol_text = ("uzun ölçüm planı" if protocol else "kısa karşılaştırma: 3+ tekrar; uzun süreli kararlılık testi değildir"
                     if quick_protocol else "kısa tanı koşusu; kabul kararı verilmez")
    lines = ["# Render performansı ve doğruluk raporu", "",
             f"Durum: **{'tamamlandı' if complete else 'eksik / başarısız'}**; {len(rows)}/{required} koşu.",
             f"Protokol: **{protocol_text}**. Koşulların uygulanması yukarıdaki tamamlanma durumuna bağlıdır.", "",
             "Kare ortalaması GPU kuyruğunun tamamlanmasını içerir; ekran görüntüsü ve dosya yazımı süreye dahil değildir.",
             "GPU süreleri yalnız tamamlanan karelerden bir kez toplanır. `gpu_samples` örnek kapsamını gösterir.",
             "Metal ve macOS Vulkan/MoltenVK sonuçları bu cihaz içindir; yerel Windows/Linux Vulkan sonucu değildir.", "",
             "## Yeni sürüm: backend karşılaştırması", "",
             "| Senaryo | OpenGL ms | Metal ms | Vulkan ms | GL / Metal | GL / Vulkan |",
             "|---|---:|---:|---:|---:|---:|"]
    if plan.get("baseline_environment"):
        lines[5:5]=["Özellik A/B deneyi: baseline koşularına `"+json.dumps(plan["baseline_environment"],sort_keys=True)+"` uygulanır. Binary SHA değerleri ortam kaydındadır; aynı binary kullanımı önceki sürüm karşılaştırması sayılmaz.", ""]
    for c in plan["cases"]:
        group = [r for r in rows if r["case"] == c["key"]]
        def med(config, metric="frame_avg_ms"):
            v = [r["result"][metric] for r in group if r["configuration"] == config and r["result"].get(metric) is not None]
            return statistics.median(v) if v else None
        gl, metal, vk = [med("current-" + b) for b in ("opengl", "metal", "vulkan")]
        fmt = lambda v: f"{v:.3f}" if v is not None else "—"
        ratio = lambda a, b: f"{a / b:.2f}×" if a is not None and b else "—"
        lines.append(f"| {c['key']} | {fmt(gl)} | {fmt(metal)} | {fmt(vk)} | {ratio(gl, metal)} | {ratio(gl, vk)} |")
    lines += ["", "## CPU / GPU ve veri aktarımı", "",
              "| Senaryo | Backend | CPU p50 ms | GPU p50 ms | Geometri yükleme KiB/kare | Tampon depolama ayırma/kare | Descriptor yazımı/kare | GPU cull adayı/kare |",
              "|---|---|---:|---:|---:|---:|---:|---:|"]
    for c in plan["cases"]:
        for backend in plan["backends"]:
            group = [r["result"] for r in rows if r["case"] == c["key"] and r["configuration"] == "current-" + backend]
            if not group: continue
            median = lambda key, scale=1: statistics.median(v.get(key,0) / v["frames"] / scale for v in group)
            cpu = statistics.median(v["cpu_p50_ms"] for v in group if "cpu_p50_ms" in v) if any("cpu_p50_ms" in v for v in group) else None
            gpu = [v["gpu_p50_ms"] for v in group if v.get("gpu_p50_ms") is not None]
            cpu_text = f"{cpu:.3f}" if cpu is not None else "—"
            gpu_text = f"{statistics.median(gpu):.3f}" if gpu else "—"
            lines.append(f"| {c['key']} | {backend} | {cpu_text} | {gpu_text} | {median('upload_bytes',1024):.1f} | {median('buffer_allocations'):.3f} | {median('descriptor_writes'):.3f} | {median('gpu_cull_candidates'):.0f} |")
    lines += ["", "## Önceden sabitlenen ana grup", "",
              "Ana gruptaki senaryolara eşit ağırlık verilir. Her tur için hız oranlarının geometrik ortalaması alınır; %95 aralık, tur bloklarını 10.000 kez yeniden örnekleyerek hesaplanır.", ""]
    aggregates = {}
    primary = [c for c in plan["cases"] if c["primary"]]
    comparisons = [("current-opengl", "current-" + b) for b in ("metal", "vulkan")]
    comparisons += [("baseline-" + b, "current-" + b) for b in plan["backends"] if "baseline-" + b in plan["configurations"]]
    for left, right in comparisons:
        round_ratios = []
        for rep in range(plan["reps"]):
            ratios = []
            for c in primary:
                values = {r["configuration"]: r["result"]["frame_avg_ms"] for r in rows if r["case"] == c["key"] and r["round"] == rep}
                if left in values and right in values: ratios.append(values[left] / values[right])
            if ratios and len(ratios) == len(primary): round_ratios.append(math.exp(statistics.mean(map(math.log, ratios))))
        if not round_ratios: continue
        center, lo, hi = bootstrap_ratio(round_ratios)
        label = "hedef karşılandı" if lo is not None and lo > 1 and center >= 1.2 else "belirgin üstünlük hedefi karşılanmadı"
        if not complete or len(round_ratios) != plan["reps"] or not eligible: label = "ön sonuç; kabul kararı verilmez"
        aggregates[left + "/" + right] = {"ratio": center, "ci95": [lo, hi], "status": label}
        interval = f"[{lo:.2f}, {hi:.2f}]" if lo is not None else "yetersiz tekrar"
        lines.append(f"- {left} / {right}: **{center:.2f}×**, %95 aralık {interval}; {label}.")
    lines += ["", "## p95 / p99 gerileme denetimi", "",
              "En az üç eşleşmiş tekrarda, aynı backend'in önceki sürümüne göre medyan artış hem %5'i hem 0,1 ms'yi aşar ve turların en az %80'inde tekrarlanırsa engelleyici gerileme olarak işaretlenir. Daha az tekrar gerileme kararı için yeterli değildir.", ""]
    regressions = []
    regression_checks = 0
    for c in plan["cases"]:
        group = [r for r in rows if r["case"] == c["key"]]
        for backend in plan["backends"]:
            for metric in (("frame_avg_ms","frame_p95_ms","frame_p99_ms") if broad_gate else ("frame_p95_ms","frame_p99_ms")):
                pairs = comparable(group, "baseline-" + backend, "current-" + backend, metric)
                if len(pairs) < 3: continue
                regression_checks += 1
                delta = statistics.median(b - a for a, b in pairs)
                factor = statistics.median(b / a for a, b in pairs)
                limit=.05 if metric=="frame_avg_ms" else .1
                repeated = sum(b > a * 1.05 and b - a > limit for a, b in pairs) >= math.ceil(.8 * len(pairs))
                if delta > limit and factor > 1.05 and repeated:
                    regressions.append({"case": c["key"], "backend": backend, "metric": metric, "delta_ms": delta, "factor": factor})
                    lines.append(f"- **Gerileme:** {c['key']}, {backend}, {metric}: +{delta:.3f} ms ({factor:.2f}×).")
    if not regression_checks:
        lines.append("- Önceki sürümle üç eşleşmiş tekrar yok; gerileme denetimi yapılmadı.")
    elif not regressions:
        lines.append("- Ölçülen eşleşmiş koşularda bu eşiği aşan tekrarlanabilir gerileme bulunmadı.")
    targets = [aggregates.get("current-opengl/current-" + b)
               for b in plan["backends"] if b in {"metal", "vulkan"}]
    # A fast average must not hide the motion workload requested for this
    # change. Keep its per-backend result and paired uncertainty visible.
    motion_targets = {}
    for c in plan["cases"]:
        if c["scenario"] != "moving": continue
        group = [r for r in rows if r["case"] == c["key"]]
        for backend in plan["backends"]:
            if backend not in {"metal", "vulkan"} or "current-opengl" not in plan["configurations"]: continue
            pairs = comparable(group, "current-opengl", "current-" + backend)
            if not pairs: continue
            center, lo, hi = bootstrap_ratio([a / b for a, b in pairs])
            passed = len(pairs) >= 3 and lo is not None and lo > 1
            motion_targets[c["key"] + "/" + backend] = {"ratio": center, "ci95": [lo,hi], "passed": passed}
            lines.append(f"- Hareketli sahne / {backend}: {center:.2f}×; üç+ tekrarda güven aralığıyla önde: {'evet' if passed else 'kanıtlanmadı'}.")
    case_targets={}
    if broad_gate:
        lines += ["", "## Her ana sahne için kabul", "", "Alt sınır 1,10×; tasarım hedefi 1,25×. Üç+ eşleşmiş tekrar ve %95 aralık alt ucunun 1,00× üzerinde olması gerekir.", "",
                  "| Senaryo | Backend | Eşleşmiş hız | %95 aralık | Alt sınır | Tasarım hedefi |", "|---|---|---:|---|---|---|"]
        for c in primary:
            group=[r for r in rows if r["case"]==c["key"]]
            for backend in plan["backends"]:
                if backend not in {"metal","vulkan"}: continue
                pairs=comparable(group,"current-opengl","current-"+backend)
                if len(pairs)!=plan["reps"] or len(pairs)<3: continue
                center,lo,hi=bootstrap_ratio([a/b for a,b in pairs])
                minimum=center>=1.10 and lo is not None and lo>1
                design=center>=1.25 and lo is not None and lo>1
                case_targets[c["key"]+"/"+backend]={"ratio":center,"ci95":[lo,hi],"minimum_passed":minimum,"design_passed":design}
                lines.append(f"| {c['key']} | {backend} | {center:.3f}× | [{lo:.3f}, {hi:.3f}] | {'geçti' if minimum else 'geçmedi'} | {'ulaşıldı' if design else 'ulaşılmadı'} |")
        lines += ["",f"Bildirimli ek koşular: {len(tracked_rows)}/{len(tracked_expected)}. Bu sonuçlar ana Compatibility karşılaştırmasına karıştırılmaz."]
        for c in plan.get("tracked_cases",[]):
            for b in plan["backends"]:
                values=[r["result"]["frame_avg_ms"] for r in tracked_rows if r["case"]==c["key"] and r["configuration"]=="current-"+b]
                if values: lines.append(f"- Tracked {c['key']} / {b}: {statistics.median(values):.3f} ms.")
    design_achieved=False
    accepted = None
    if complete and eligible and targets and all(t is not None for t in targets):
        accepted = (not regressions and all(t["ratio"] >= 1.2 and t["ci95"][0] is not None and t["ci95"][0] > 1 for t in targets)
                    and all(t["passed"] for t in motion_targets.values()))
    if broad_gate and accepted is not None:
        required_targets=len(primary)*sum(b in {"metal","vulkan"} for b in plan["backends"])
        accepted=accepted and len(case_targets)==required_targets and all(t["minimum_passed"] for t in case_targets.values())
        design_achieved=accepted and all(t["design_passed"] for t in case_targets.values()) and all(t["ratio"]>=2 for t in targets)
    tier="design_target" if design_achieved else "minimum" if accepted is True else "below_minimum" if accepted is False else "incomplete"
    acceptance = "geçti" if accepted is True else "hedef / gerileme koşulları karşılanmadı" if accepted is False else "karar verilmedi (kısa, eksik veya backend karşılaştırması kapsam dışı)"
    lines[4:4] = [f"Performans kabulü: **{acceptance}**."]
    if broad_gate: lines[5:5]=[f"Seviye: **{tier}**; 2× genel / her sahnede 1,25× tasarım hedefi ayrıca değerlendirilir."]
    lines += ["", "## Doğruluk ve ortam", "", "- Görüntü karşılaştırmaları: `images.json`; ham kareler: `raw/`; her koşunun günlüğü: `logs/`.",
              "- Derleme kimliği, binary SHA-256, kaynak farkı ve güç/termal kayıtları: `environment.json`, `source.patch`, `states.jsonl`.",
              "- Termal durum okunamıyorsa **bilinmiyor** kabul edilir; uyarı yokmuş gibi yorumlanmaz."]
    for f in failures: lines.append("- **Başarısız:** " + f["error"])
    (out / "report.md").write_text("\n".join(lines) + "\n")
    summary = {"complete": complete, "long_protocol": protocol, "quick_protocol": quick_protocol,
               "acceptance_scope": "extended" if protocol else "quick" if quick_protocol else "diagnostic",
               "accepted": accepted, "performance_tier":tier, "design_achieved":design_achieved, "case_targets":case_targets,
               "tracked_runs":len(tracked_rows), "aggregates": aggregates, "motion_targets": motion_targets,
               "regressions": regressions, "regression_checks": regression_checks, "failures": failures}
    (out / "summary.json").write_text(json.dumps(summary, indent=2))
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--build", type=Path, default=ROOT / "build/mac-release")
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--baseline-env", action="append",default=[],metavar="KEY=VALUE",help="recorded baseline-only renderer toggle; requires --baseline")
    parser.add_argument("--backends", nargs="+", choices=["opengl", "metal", "vulkan"])
    parser.add_argument("--profile", choices=["quick", "smoke", "coverage", "proof", "full", "gpu"], default="quick")
    parser.add_argument("--scenarios", nargs="+", choices=SCENARIOS + ["pan"])
    parser.add_argument("--count",type=int,help="override sprite count for a focused experiment; changes the recorded case keys")
    parser.add_argument("--offscreen-only", action="store_true")
    parser.add_argument("--culling", choices=["auto", "cpu", "gpu", "coarse"], default="auto", help="controlled culling-path experiment")
    parser.add_argument("--frames", type=int)
    parser.add_argument("--seconds", type=float)
    parser.add_argument("--warmup", type=int)
    parser.add_argument("--warmup-seconds", type=float)
    parser.add_argument("--reps", type=int)
    parser.add_argument("--pause", type=float)
    parser.add_argument("--max-seconds", type=float, help="wall-clock budget; quick defaults to 300; 0 disables")
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--no-tracked", action="store_true", help="omit supplementary tracked cases")
    parser.add_argument("--require-acceptance", action="store_true", help="exit nonzero unless the full performance gate passes")
    args = parser.parse_args()
    for key, value in defaults_for(args.profile).items():
        if getattr(args, key) is None: setattr(args, key, value)
    if args.report:
        summary = report(args.report.resolve()); print(json.dumps(summary, indent=2))
        return 0 if (summary["accepted"] is True if args.require_acceptance else summary["complete"]) else 1
    if not args.out: parser.error("--out is required")
    if args.count is not None and args.count<1: parser.error("--count must be positive")
    if min(args.frames, args.reps) < 1 or args.warmup < 0 or any(not math.isfinite(v) or v < 0 for v in (args.seconds, args.warmup_seconds, args.pause, args.max_seconds)):
        parser.error("invalid measurement limits")
    bench = (args.build / ("MyEngineRenderBench.exe" if os.name == "nt" else "MyEngineRenderBench")).resolve()
    baseline = args.baseline.resolve() if args.baseline else None
    try: baseline_overrides=parse_experiment_overrides(args.baseline_env)
    except ValueError as error: parser.error(str(error))
    if baseline_overrides and not baseline: parser.error("--baseline-env requires --baseline")
    if not bench.is_file() or (baseline and not baseline.is_file()): parser.error("benchmark binary missing")
    listing = execute([bench, "--list-backends"])
    available = [line for line in listing.stdout.splitlines() if line in {"opengl", "metal", "vulkan"}]
    if listing.returncode or not available: raise RuntimeError("cannot discover compiled backends")
    backends = args.backends or available
    if any(b not in available for b in backends): parser.error("a requested backend is not compiled")
    selected = [c for c in cases_for(args.profile)
                if (not args.scenarios or c["scenario"] in args.scenarios) and (not args.offscreen_only or not c["present"])]
    if args.count is not None:
        selected=[case(c["scenario"],args.count,(c["width"],c["height"]),c["present"],c["primary"],c["scene"]) for c in selected]
    configurations = {"current-" + b: str(bench) for b in backends}
    if baseline: configurations.update({"baseline-" + b: str(baseline) for b in backends})
    if not selected: parser.error("no scenarios selected")
    plan = {"cases": selected, "configurations": list(configurations), "backends": backends,
            "reps": args.reps, "frames": args.frames, "seconds": args.seconds,
            "warmup": args.warmup, "warmup_seconds": args.warmup_seconds, "profile": args.profile,
            "image_tolerance_version": 2, "culling": args.culling, "pause_seconds": args.pause,
            "time_budget_seconds": args.max_seconds, "capture_frames": 16 if args.profile in {"quick","coverage"} else 120,
            "acceptance_version":4,"conditions_protocol":"per-run AC/non-discharging/low-power-off/nominal-thermal-v1",
            "tracked_cases":[c for c in selected if c["scenario"] in {"static","moving"}] if args.profile=="quick" and not args.scenarios and not args.no_tracked else []}
    plan["baseline_environment"]=baseline_overrides
    out = args.out.resolve(); out.mkdir(parents=True, exist_ok=True)
    for d in ("logs", "raw", "shots"): (out / d).mkdir(exist_ok=True)
    metadata_path = out / "environment.json"
    binaries = {key: {"path": path, "sha256": sha256(path)} for key, path in configurations.items()}
    input_paths = [ROOT / "Assets/fonts/Inter.ttf"] + [ROOT / c["scene"] for c in selected if c["scene"]]
    if any(c["scenario"] in {"text", "ui"} for c in selected) and not input_paths[0].is_file():
        parser.error("text/UI benchmark font is missing: " + str(input_paths[0]))
    inputs = {str(path.relative_to(ROOT)): sha256(path) for path in input_paths if path.is_file()}
    if metadata_path.exists():
        if not args.resume: parser.error("output already contains a run; use --resume or a new directory")
        old = json.loads(metadata_path.read_text())
        if old["plan"] != plan or old["binaries"] != binaries: parser.error("cannot resume with changed binaries or protocol")
        if old.get("input_sha256") != inputs: parser.error("cannot resume with changed input assets")
        current = environment()
        if any(old.get(key) != current.get(key) for key in ("system", "machine", "cpu", "model", "memory_bytes", "driver_environment")):
            parser.error("cannot resume on changed hardware, OS or driver controls")
    else:
        metadata = environment(); metadata.update({"plan": plan, "binaries": binaries, "input_sha256": inputs})
        power_error = controlled_power_error(metadata)
        if power_error: raise RuntimeError(power_error)
        if sys.platform == "darwin":
            metadata["vulkan_loader"] = str(Path("/opt/homebrew/lib/libvulkan.dylib").resolve())
            metadata["moltenvk"] = str(Path("/opt/homebrew/lib/libMoltenVK.dylib").resolve())
        cache = args.build / "CMakeCache.txt"
        if cache.is_file():
            metadata["build_flags"] = [line for line in cache.read_text().splitlines() if line.startswith(("CMAKE_BUILD_TYPE:", "CMAKE_CXX_COMPILER:", "CMAKE_CXX_FLAGS", "MYENGINE_ENABLE_"))]
        metadata_path.write_text(json.dumps(metadata, indent=2))
        (out / "source.patch").write_text(command_text(["git", "diff", "--", "Engine", "tests", "tools", "Apps", "Editor", "CMakeLists.txt"]))
        # A source diff cannot contain untracked additions; preserve those sources too.
        untracked = execute(["git", "ls-files", "--others", "--exclude-standard", "Engine", "tests", "tools"]).stdout.splitlines()
        sources = {path: (ROOT / path).read_text() for path in untracked if (ROOT / path).suffix in {".cpp", ".h", ".comp", ".py", ".sh"}}
        (out / "untracked-sources.json").write_text(json.dumps(sources, indent=2))
    env = os.environ.copy()
    for key in ("MYENGINE_RHI", "MYENGINE_RENDER_REFERENCE", "MYENGINE_GPU_CULLING", "MYENGINE_VK_VALIDATION", "MTL_DEBUG_LAYER", "MTL_SHADER_VALIDATION", "MYENGINE_VK_NO_FLOAT16"):
        env.pop(key, None)
    env["MYENGINE_PIPELINE_CACHE_DIR"] = str(out / "pipeline-cache")
    if args.culling != "auto": env["MYENGINE_GPU_CULLING"] = {"cpu":"0", "gpu":"1", "coarse":"2"}[args.culling]
    failures = []
    deadline = time.monotonic() + args.max_seconds if args.max_seconds else None
    print(f"{args.profile}: {len(selected)} scenarios × {len(configurations)} configurations × {args.reps} rounds; "
          f"wall budget {args.max_seconds:g}s (0=unlimited)", flush=True)
    def run(binary, backend, c, frames, timed, log, raw=None, shots=None, update_mode="compatibility", configuration="current"):
        cmd = [binary, backend, "--only", c["scenario"], "--count", str(c["count"]), "--frames", str(frames),
               "--width", str(c["width"]), "--height", str(c["height"]), "--warmup", str(args.warmup),
               "--warmup-seconds", str(args.warmup_seconds if timed else 0), "--seconds", str(args.seconds if timed else 0)]
        if Path(binary).resolve()==bench: cmd += ["--render-updates",update_mode]
        if c["present"]: cmd.append("--window")
        if raw: cmd += ["--raw", str(raw)]
        if shots: cmd += ["--shots", str(shots)]
        timeout = max(300, args.seconds * 30)
        if deadline is not None:
            remaining = deadline - time.monotonic()
            if remaining <= 0: raise RuntimeError("measurement time budget exhausted; incomplete, no acceptance")
            timeout = min(timeout, remaining)
        result = execute(cmd, env=experiment_environment(env,configuration,baseline_overrides), timeout=timeout)
        log.write_text(result.stdout + "\nSTDERR\n" + result.stderr)
        parsed = [json.loads(line[5:]) for line in result.stdout.splitlines() if line.startswith("JSON ")]
        if result.returncode or len(parsed) != 1: raise RuntimeError(f"{backend}/{c['key']}: exit {result.returncode}; see {log.name}")
        value = parsed[0]
        if value["backend"] != backend or value["frames"] < frames or value["width"] != c["width"] or value["height"] != c["height"]:
            raise RuntimeError("backend/frame/dimensions mismatch: " + str(log))
        if "| Release" not in result.stdout: raise RuntimeError("timings require a Release binary: " + str(log))
        return value
    images_path = out / "images.json"
    images = json.loads(images_path.read_text()) if images_path.exists() else []
    if not images:
        for c in selected:
            produced = {}
            for config, binary in configurations.items():
                backend = config.split("-", 1)[1]
                destination = out / "shots" / c["key"] / config
                destination.mkdir(parents=True, exist_ok=True)
                try:
                    run(binary, backend, c, plan["capture_frames"], False, out / "logs" / f"capture-{c['key']}-{config}.log", shots=destination,configuration=config)
                except (RuntimeError, subprocess.TimeoutExpired) as error:
                    failures.append({"error": str(error), "stage": "capture"})
                    (out / "failures.json").write_text(json.dumps(failures, indent=2)); report(out); raise
                produced[config] = destination / (c["scenario"] + ".png")
            pairs = [("current-opengl", "current-" + b) for b in backends if b != "opengl" and "current-opengl" in produced]
            pairs += [("baseline-" + b, "current-" + b) for b in backends if "baseline-" + b in produced]
            for left, right in pairs:
                tolerance = image_tolerance(c["scenario"], left, right)
                diff = out / "shots" / c["key"] / f"diff-{left}-{right}.png"
                comparison = execute([bench, "compare", produced[left], produced[right], str(tolerance), diff], env=env)
                record = {"case": c["key"], "left": left, "right": right, "tolerance": tolerance,
                          "passed": comparison.returncode == 0, "detail": comparison.stdout.strip()}
                images.append(record)
                if comparison.returncode: failures.append({"error": "image mismatch: " + c["key"] + " " + left + "/" + right})
            print("capture", c["key"], flush=True)
        images_path.write_text(json.dumps(images, indent=2))
    else:
        failures += [{"error": "image mismatch: " + r["case"]} for r in images if not r["passed"]]
    if failures:
        (out / "failures.json").write_text(json.dumps(failures, indent=2)); report(out); return 1
    existing = set()
    if (out / "runs.jsonl").exists():
        existing = {(r["case"], r["configuration"], r["round"]) for r in map(json.loads, (out / "runs.jsonl").read_text().splitlines())}
    configs = list(configurations)
    # A cyclic balanced order gives every configuration every position once in six rounds.
    n = len(configs)
    base = [0] + [j for pair in zip(range(1, (n + 1) // 2), range(n - 1, n // 2, -1)) for j in pair]
    base += [i for i in range(n) if i not in base]
    for rep in range(args.reps):
        for ci, c in enumerate(selected):
            order = [configs[(i + rep + ci) % n] for i in base]
            for position, config in enumerate(order):
                identity = (c["key"], config, rep)
                if identity in existing: continue
                backend = config.split("-", 1)[1]
                stem = f"{c['key']}-{config}-{rep}"
                state_before = measurement_state()
                start = time.time()
                try:
                    power_error = controlled_power_error(state_before)
                    if power_error: raise RuntimeError(power_error + " before " + stem)
                    value = run(configurations[config], backend, c, args.frames, True,
                                out / "logs" / (stem + ".log"), raw=out / "raw" / (stem + ".csv"),configuration=config)
                    state_after = measurement_state()
                    state = {"case": c["key"], "configuration": config, "round": rep,
                             "before": state_before, "after": state_after}
                    with (out / "states.jsonl").open("a") as stream: stream.write(json.dumps(state) + "\n")
                    power_error = controlled_power_error(state_after)
                    if power_error: raise RuntimeError(power_error + " after " + stem)
                except (RuntimeError, subprocess.TimeoutExpired) as error:
                    failures.append({"error": str(error), "case": c["key"], "configuration": config, "round": rep})
                    (out / "failures.json").write_text(json.dumps(failures, indent=2)); report(out); raise
                # Compress after the benchmark exits; compression never enters timing.
                raw = out / "raw" / (stem + ".csv")
                with raw.open("rb") as source, gzip.open(str(raw) + ".gz", "wb", compresslevel=1) as destination:
                    shutil.copyfileobj(source, destination)
                raw.unlink()
                row = {"case": c["key"], "configuration": config, "round": rep, "position": position,
                       "started": start, "elapsed_seconds": time.time() - start, "result": value}
                with (out / "runs.jsonl").open("a") as stream: stream.write(json.dumps(row) + "\n")
                print(f"round {rep+1}/{args.reps} {config} {c['key']}: {value['frame_avg_ms']:.3f} ms; p99 {value['frame_p99_ms']:.3f}", flush=True)
                time.sleep(args.pause)
    tracked_existing=set()
    if (out/"tracked.jsonl").exists():
        tracked_existing={(r["case"],r["configuration"],r["round"]) for r in map(json.loads,(out/"tracked.jsonl").read_text().splitlines())}
    try:
        for ci,c in enumerate(plan["tracked_cases"]):
            for backend in backends:
                destination=out/"shots"/c["key"]/("tracked-"+backend);destination.mkdir(parents=True,exist_ok=True)
                run(bench,backend,c,plan["capture_frames"],False,out/"logs"/f"capture-tracked-{c['key']}-{backend}.log",shots=destination,update_mode="tracked")
                comparison=execute([bench,"compare",out/"shots"/c["key"]/("current-"+backend)/(c["scenario"]+".png"),destination/(c["scenario"]+".png"),"0"])
                images.append({"case":c["key"],"left":"current-"+backend,"right":"tracked-"+backend,"tolerance":0,"passed":comparison.returncode==0,"detail":comparison.stdout})
                if comparison.returncode: raise RuntimeError("tracked image mismatch: "+c["key"]+"/"+backend)
            images_path.write_text(json.dumps(images,indent=2))
            for rep in range(args.reps):
                order=backends[(rep+ci)%len(backends):]+backends[:(rep+ci)%len(backends)]
                for position,backend in enumerate(order):
                    identity=(c["key"],"current-"+backend,rep)
                    if identity in tracked_existing: continue
                    stem=f"tracked-{c['key']}-{backend}-{rep}"
                    before=measurement_state();error=controlled_power_error(before)
                    if error: raise RuntimeError(error)
                    started=time.time()
                    value=run(bench,backend,c,args.frames,True,out/"logs"/(stem+".log"),raw=out/"raw"/(stem+".csv"),update_mode="tracked")
                    after=measurement_state()
                    with (out/"states.jsonl").open("a") as stream: stream.write(json.dumps({"case":c["key"],"configuration":"tracked-"+backend,"round":rep,"before":before,"after":after})+"\n")
                    error=controlled_power_error(after)
                    if error: raise RuntimeError(error)
                    raw=out/"raw"/(stem+".csv")
                    with raw.open("rb") as source,gzip.open(str(raw)+".gz","wb",compresslevel=1) as target: shutil.copyfileobj(source,target)
                    raw.unlink()
                    row={"case":c["key"],"configuration":"current-"+backend,"round":rep,"position":position,"started":started,"elapsed_seconds":time.time()-started,"result":value}
                    with (out/"tracked.jsonl").open("a") as stream: stream.write(json.dumps(row)+"\n")
                    print(f"tracked {rep+1}/{args.reps} {backend} {c['key']}: {value['frame_avg_ms']:.3f} ms",flush=True)
    except (RuntimeError,subprocess.TimeoutExpired) as error:
        failures.append({"error":str(error),"stage":"tracked"});(out/"failures.json").write_text(json.dumps(failures,indent=2));report(out);raise
    (out / "failures.json").write_text(json.dumps(failures, indent=2))
    if any(sha256(configurations[key]) != binaries[key]["sha256"] for key in configurations):
        failures.append({"error": "a benchmark binary changed during measurement"})
        (out / "failures.json").write_text(json.dumps(failures, indent=2))
    if any(not (ROOT / path).is_file() or sha256(ROOT / path) != digest for path, digest in inputs.items()):
        failures.append({"error": "an input asset changed during measurement"})
        (out / "failures.json").write_text(json.dumps(failures, indent=2))
    summary = report(out)
    print(json.dumps(summary, indent=2))
    return 0 if (summary["accepted"] is True if args.require_acceptance else summary["complete"]) else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (RuntimeError, OSError, subprocess.TimeoutExpired) as error:
        print("RENDER SUITE FAILED:", error, file=sys.stderr); sys.exit(1)
