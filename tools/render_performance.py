#!/usr/bin/env python3
"""Paired render experiments with fixed trajectories and explicit progress gates.

Screening is diagnostic. Integrated acceptance requires six paired rounds,
the full matrix, image checks and measured aggregate progress without regressions.
The per-scene 25% target is reported independently.
"""
import argparse
import gzip
import json
import math
import os
from pathlib import Path
import statistics
import time

import render_suite as suite

CORE = [(s, 100000 if s in {"static", "moving", "sparse"} else 10000)
        for s in "static moving sparse multitex lights glow".split()]
WIDE = CORE + [("moving_multitex", 10000), ("ysort", 50000), ("pan", 100000),
               ("ui", 10000), ("tilemap", 10000), ("tileedit", 10000)]


def regression(pairs):
    """No absolute-time exemption: a 10% loss at 0.1 ms is still a loss."""
    if len(pairs) < 3 or any(a <= 0 or b <= 0 for a, b in pairs):
        return None
    ratio, low, high = suite.bootstrap_ratio([b / a for a, b in pairs])
    return {"ratio": ratio, "ci95": [low, high],
            "delta_ms": statistics.median(b - a for a, b in pairs), "failed": low > 1.05}


def performance_target(pairs):
    if len(pairs) < 6:
        return {"passed": False, "reason": "six paired rounds required"}
    ratio, low, high = suite.bootstrap_ratio([a / b for a, b in pairs])
    return {"ratio": ratio, "ci95": [low, high], "passed": low >= 1.25}


def configurations(stage, baseline):
    current = lambda backend, env={}: {"backend": backend, "env": env, "binary": "current"}
    if stage == "memory":
        return {f"vulkan-pool-{enabled}":current("vulkan",{"MYENGINE_VK_BUFFER_POOL":str(enabled)}) for enabled in (0,1)}
    if stage in {"depth", "submit", "bloom"}:
        result = {"opengl": current("opengl"), "metal": current("metal")}
        for depth in (1, 2, 3):
            if stage == "depth":
                result[f"metal-{depth}"] = current("metal", {"MYENGINE_FRAMES_IN_FLIGHT": str(depth)})
            for asynchronous in ((0, 1) if stage != "depth" else (0,)):
                env = {"MYENGINE_FRAMES_IN_FLIGHT": str(depth),
                       "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS": str(1 - asynchronous)}
                if stage != "bloom":
                    result[f"vulkan-{depth}-async{asynchronous}"] = current("vulkan", env)
                else:
                    for fused, versions in ((0, 0), (1, 0), (0, 1), (1, 1)):
                        result[f"vulkan-{depth}-async{asynchronous}-f{fused}-v{versions}"] = current("vulkan", {
                            **env, "MYENGINE_FUSED_BLOOM": str(fused), "MYENGINE_POST_VERSIONS": str(versions)})
        return result
    result = {"current-" + backend: current(backend) for backend in ("opengl", "metal", "vulkan")}
    if baseline:
        result.update({"baseline-" + backend: {"backend": backend, "env": {}, "binary": "baseline"}
                       for backend in ("opengl", "metal", "vulkan")})
    return result


def candidate_options(configs,options):
    return {name:{**cfg,'env':{**cfg['env'],**(options if cfg['binary']=='current' else {})}}
            for name,cfg in configs.items()}


def matrix(stage):
    if stage == "memory": return [suite.case("churn",20000),suite.case("moving",100000),suite.case("ysort",50000)]
    if stage == "bloom": return [suite.case("glow")]
    if stage in {"depth", "submit", "core"}: return [suite.case(s, n) for s, n in CORE]
    cases = [suite.case(s, n, (w, h)) for w, h in ((1280, 720), (1920, 1080)) for s, n in WIDE]
    for level in ("Level1", "Level3"):
        for size in ((1280, 720), (1920, 1080)):
            c = suite.case("scene", size=size, scene=f"Templates/sonfener/{level}.json")
            c["key"] = level + "-" + c["key"]
            cases.append(c)
    return cases


def image_comparisons(configs, scenario):
    """The complete required image graph, independent of successful captures."""
    if not configs:
        return []
    reference = "current-opengl" if "current-opengl" in configs else next(iter(configs))
    comparisons = {}
    for config, cfg in configs.items():
        backend = cfg["backend"]
        first = next(name for name in configs if configs[name]["backend"] == backend)
        candidates = []
        if config != reference:
            tolerance = (0 if configs[reference]["backend"] == backend else
                         suite.image_tolerance(scenario, "current-" + configs[reference]["backend"], "current-" + backend))
            candidates.append((reference, tolerance))
        if config != first:
            candidates.append((first, 0))
        before = "baseline-" + backend
        if config.startswith("current-") and before in configs:
            candidates.append((before, 0))
        for ref, tolerance in candidates:
            key = (*sorted((ref, config)), tolerance)
            comparisons.setdefault(key, (ref, config, tolerance))
    return list(comparisons.values())


def image_coverage(meta, images):
    expected = {(case["key"], *sorted((left, right)), tolerance)
                for case in meta["cases"]
                for left, right, tolerance in image_comparisons(meta["configurations"], case["scenario"])}
    actual = []
    malformed = 0
    for entry in images:
        try:
            if not isinstance(entry["passed"], bool) or not isinstance(entry["tolerance"], int):
                raise ValueError("invalid image result")
            actual.append((entry["case"], *sorted((entry["left"], entry["right"])), entry["tolerance"]))
        except (KeyError, TypeError, ValueError):
            malformed += 1
    found = set(actual)
    return {"complete": bool(expected) and not malformed and found == expected and len(actual) == len(expected),
            "expected": len(expected), "actual": len(images), "malformed": malformed,
            "missing": len(expected - found), "unexpected": len(found - expected),
            "duplicates": len(actual) - len(found)}


def summarize(out):
    meta = json.loads((out / "environment.json").read_text())
    rows = [json.loads(line) for line in (out / "runs.jsonl").read_text().splitlines()]
    images = json.loads((out / "images.json").read_text())
    coverage = image_coverage(meta, images)
    configs = meta["configurations"]
    same_backend_images = [i for i in images if isinstance(i, dict) and i.get("left") in configs and i.get("right") in configs
                           and configs[i["left"]]["backend"] == configs[i["right"]]["backend"]]
    baseline_pairs = {(case["key"], "baseline-" + backend, "current-" + backend)
                      for case in meta["cases"] for backend in ("opengl", "metal", "vulkan")
                      if "baseline-" + backend in configs and "current-" + backend in configs}
    passed_baselines = {(i.get("case"), *sorted((i.get("left", ""), i.get("right", ""))))
                        for i in same_backend_images if i.get("passed") is True and i.get("tolerance") == 0}
    summary = {"accepted": False, "cases": {}, "regressions": [], "image_coverage": coverage,
               "images_passed": coverage["complete"] and all(isinstance(i,dict) and i.get("passed") is True for i in images),
               "preserves_baseline_images":coverage["complete"] and bool(baseline_pairs) and baseline_pairs <= passed_baselines}
    expected={(case["key"],config,rep) for case in meta["cases"] for config in meta["configurations"] for rep in range(meta["reps"])}
    actual={(r["case"],r["configuration"],r["round"]) for r in rows}
    complete = actual==expected and len(rows)==len(expected)
    long_enough = all(r["result"]["frames"] * r["result"]["frame_avg_ms"] >= 10000 for r in rows)
    lines = ["# Render performance", "", "FPS includes GPU completion. Identical frame counts and trajectories per case.", ""]
    targets = []
    for c in meta["cases"]:
        group = [r for r in rows if r["case"] == c["key"]]
        values = {}
        for config in meta["configurations"]:
            results = [r["result"] for r in group if r["configuration"] == config]
            if not results: continue
            values[config] = {"fps": 1000 / statistics.mean(r["frame_avg_ms"] for r in results),
                              "p95_ms": statistics.median(r["frame_p95_ms"] for r in results),
                              "p99_ms": statistics.median(r["frame_p99_ms"] for r in results)}
        for backend in ("opengl", "metal", "vulkan"):
            for metric in ("frame_avg_ms", "frame_p95_ms", "frame_p99_ms"):
                pairs = suite.comparable(group, "baseline-" + backend, "current-" + backend, metric)
                result = regression(pairs)
                if result and result["failed"]:
                    summary["regressions"].append({"case": c["key"], "backend": backend, "metric": metric, **result})
            if backend != "opengl":
                target = performance_target(suite.comparable(group, "current-opengl", "current-" + backend))
                values[backend + "_vs_gl"] = target
                targets.append(target["passed"])
        summary["cases"][c["key"]] = values
        lines += ["## " + c["key"], "", "| Configuration | FPS | p95 ms | p99 ms |", "|---|---:|---:|---:|"]
        lines += [f"| {k} | {v['fps']:.0f} | {v['p95_ms']:.4f} | {v['p99_ms']:.4f} |" for k, v in values.items() if "fps" in v]
        lines.append("")
    progress=[]
    for rep in range(meta["reps"]):
        gains=[]
        for case in meta["cases"]:
            group=[r for r in rows if r["case"]==case["key"] and r["round"]==rep]
            for backend in ("opengl","metal","vulkan"):
                pairs=suite.comparable(group,"baseline-"+backend,"current-"+backend)
                if pairs: gains.append(pairs[0][0]/pairs[0][1])
        if gains: progress.append(math.exp(statistics.mean(math.log(gain) for gain in gains)))
    if len(progress)>=3:
        ratio,low,high=suite.bootstrap_ratio(progress)
        summary["progress"]={"ratio":ratio,"ci95":[low,high],"passed":low>1}
    else: summary["progress"]={"passed":False,"reason":"three paired rounds required"}
    summary["complete"] = complete
    summary["target_25_achieved"]=complete and summary["images_passed"] and bool(targets) and all(targets)
    summary["long_protocol"]=long_enough and meta["seconds"]>=10 and meta["warmup_seconds"]>=2
    full_cases = {case["key"] for case in matrix(meta["stage"])}
    required_configs = {prefix + backend for prefix in ("baseline-", "current-") for backend in ("opengl", "metal", "vulkan")}
    full_coverage = ({case["key"] for case in meta["cases"]} == full_cases and len(meta["cases"]) == len(full_cases)
                     and required_configs == set(configs)
                     and all(configs[name]["backend"] == name.split("-", 1)[1]
                             and configs[name]["binary"] == ("baseline" if name.startswith("baseline-") else "current")
                             for name in required_configs if name in configs))
    summary["accepted"] = (complete and meta["stage"] in {"integrated","proof"} and meta["full_matrix"] and full_coverage and meta["reps"] >= 6
                            and summary["long_protocol"] and summary["images_passed"]
                            and bool(meta["baseline_sha256"]) and summary["preserves_baseline_images"]
                            and bool(images) and not summary["regressions"] and summary["progress"]["passed"])
    lines += [f"Progress acceptance: **{summary['accepted']}**. Per-scene 25% target: **{summary['target_25_achieved']}**.",
              "Aggregate before/after progress: "+json.dumps(summary["progress"]),
              "Image coverage: "+json.dumps(coverage),
              f"Baseline images preserved: {summary['preserves_baseline_images']}. All cross-backend images passed: {summary['images_passed']}. Regressions: {len(summary['regressions'])}.",
              "Paired 95% confidence lower bound must be >= 1.25 in EVERY primary case."]
    (out / "summary.json").write_text(json.dumps(summary, indent=2))
    (out / "report.md").write_text("\n".join(lines))
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", choices=["depth", "submit", "bloom", "memory", "core", "integrated", "proof"], default="core")
    parser.add_argument("--bench", type=Path, default=suite.ROOT / "build/mac-release/MyEngineRenderBench")
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--reps", type=int)
    parser.add_argument("--seconds", type=float)
    parser.add_argument("--scenes", nargs="+")
    parser.add_argument("--configs", nargs="+")
    parser.add_argument("--require-acceptance", action="store_true")
    parser.add_argument("--current-option",action="append",default=[],help="apply KEY=VALUE only to candidate configurations")
    args = parser.parse_args()
    try: options=suite.parse_experiment_overrides(args.current_option)
    except ValueError as error: parser.error(str(error))
    args.bench=args.bench.resolve()
    if args.baseline: args.baseline=args.baseline.resolve()
    out = args.out.resolve()
    if (out / "runs.jsonl").exists(): parser.error("output already contains measurements; use a new directory")
    out.mkdir(parents=True, exist_ok=True)
    for name in ("logs", "raw", "shots"): (out / name).mkdir(exist_ok=True)
    reps = args.reps or (6 if args.stage=="proof" else 3)
    seconds = args.seconds if args.seconds is not None else (10 if args.stage == "proof" else 1)
    if reps < 1 or seconds <= 0: parser.error("positive repetitions and duration required")
    warmup = 2 if args.stage == "proof" else .2
    cases = matrix(args.stage)
    if args.scenes: cases = [c for c in cases if c["scenario"] in args.scenes]
    configs = candidate_options(configurations(args.stage,args.baseline),options)
    if args.configs: configs = {k: v for k, v in configs.items() if k in args.configs}
    if not cases or not configs: parser.error("empty matrix")
    base = os.environ.copy()
    for key in list(base):
        if key.startswith(("MYENGINE_", "MVK_CONFIG_", "MTL_DEBUG", "MTL_SHADER_VALIDATION")): base.pop(key)
    base["MYENGINE_PIPELINE_CACHE_DIR"] = str(out / "pipeline-cache")
    metadata = suite.environment()
    error = suite.controlled_power_error(metadata)
    if error: raise RuntimeError(error)
    meta = {"stage": args.stage, "cases": cases, "configurations": configs, "reps": reps, "seconds": seconds,
            "conditions_protocol":"per-run AC/non-discharging/low-power-off/nominal-thermal-v1",
            "warmup_seconds": warmup, "full_matrix": not args.scenes and not args.configs,
            "environment": metadata, "binary_sha256": suite.sha256(args.bench),
            "baseline_sha256": suite.sha256(args.baseline) if args.baseline else None,
            "protocol": "dynamic cases: identical frame count; proven static cases: identical unchanging frame with equal duration; drain included; full instrumentation"}
    (out / "environment.json").write_text(json.dumps(meta, indent=2))
    images = []
    (out / "images.json").write_text("[]")
    (out / "runs.jsonl").touch()

    def run(c, config, tag, frames, duration=0, capture=False):
        cfg = configs[config]
        binary = args.baseline if cfg["binary"] == "baseline" else args.bench
        env = {**base, **cfg["env"]}
        cmd = [binary, cfg["backend"], "--only", c["scenario"], "--count", c["count"],
               "--width", c["width"], "--height", c["height"], "--frames", frames,
               "--seconds", duration, "--warmup", 60, "--warmup-seconds", warmup]
        cwd=suite.ROOT
        if c.get("scene"):
            scene=(suite.ROOT/c["scene"]).resolve()
            cmd += ["--scene",scene]
            cwd=scene.parent # serialized texture/font/prefab paths are project relative
        if c.get("present"): cmd += ["--window"]
        if capture: cmd += ["--shots", out / "shots" / tag]
        elif duration == 0: cmd += ["--raw", out / "raw" / (tag + ".csv")]
        suite.record_measurement_state(out / "states.jsonl",tag,"before")
        result = suite.execute(cmd, cwd=cwd, env=env, timeout=max(120, seconds * 30))
        (out / "logs" / (tag + ".log")).write_text(result.stdout + "\nSTDERR\n" + result.stderr)
        suite.record_measurement_state(out / "states.jsonl",tag,"after")
        data = [json.loads(line[5:]) for line in result.stdout.splitlines() if line.startswith("JSON ")]
        if result.returncode or len(data) != 1 or data[0]["backend"] != cfg["backend"] or "| Release" not in result.stdout:
            raise RuntimeError("invalid run: " + tag)
        if not capture and duration == 0 and data[0]["frames"] != frames: raise RuntimeError("trajectory length changed")
        raw = out / "raw" / (tag + ".csv")
        if raw.exists():
            with gzip.open(str(raw) + ".gz", "wb") as target: target.write(raw.read_bytes())
            raw.unlink()
        return data[0]

    for c in cases:
        key = c["key"]
        captures = {}
        for config in configs:
            tag = key + "-" + config + "-image"
            run(c, config, tag, 60, capture=True)
            captures[config] = out / "shots" / tag / (c["scenario"] + ".png")
        for ref, config, tolerance in image_comparisons(configs, c["scenario"]):
            result = suite.execute([args.bench, "compare", captures[ref], captures[config], tolerance,
                                    out / "shots" / (key + "-" + ref + "-" + config + "-diff.png")])
            images.append({"case": key, "left": ref, "right": config, "tolerance": tolerance,
                           "passed": result.returncode == 0, "detail": result.stdout})
        (out / "images.json").write_text(json.dumps(images, indent=2))
        calibration={config:run(c,config,key+"-"+config+"-calibrate",120,.2) for config in configs}
        rates={config:1000/value["frame_avg_ms"] for config,value in calibration.items()}
        static=(c["scenario"] in {"static","sparse","multitex","lights","glow","tilemap","ui"} and
                all(value.get("workload_static",True) for value in calibration.values()))
        # Static frames are identical, so equal duration is fair without making
        # GL render 20x more elapsed seconds. Motion keeps one shared trajectory.
        frames={config:max(360,math.ceil((rates[config] if static else max(rates.values()))*seconds*1.25)) for config in configs}
        for rep in range(reps):
            names = list(configs)
            offset = rep % len(names)
            names = names[offset:] + names[:offset]
            if rep % 2: names.reverse()
            for config in names:
                result = run(c, config, f"{key}-{config}-{rep}", frames[config])
                with (out / "runs.jsonl").open("a") as stream:
                    stream.write(json.dumps({"case": key, "configuration": config, "round": rep, "result": result}) + "\n")
                print(key, rep, config, round(1000 / result["frame_avg_ms"]), "FPS", flush=True)
    if suite.sha256(args.bench)!=meta["binary_sha256"] or (args.baseline and suite.sha256(args.baseline)!=meta["baseline_sha256"]):
        raise RuntimeError("benchmark binary changed during measurement")
    summary = summarize(out)
    print("Complete:", summary["complete"], "Accepted:", summary["accepted"], flush=True)
    return 0 if summary["accepted"] or not args.require_acceptance else 1


if __name__ == "__main__":
    raise SystemExit(main())
