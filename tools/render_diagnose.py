#!/usr/bin/env python3
"""Describe measured phase changes in a consolidated before/after render run.

Phase deltas are observations, not causal proof. GPU duration is never inverted
into FPS: throughput comes from the benchmark's GPU-drained frame average.
"""
import argparse
import json
from pathlib import Path
import statistics

from render_performance import regression
from render_suite import comparable

PHASES = {
    "update_p50_ms":"game update", "cache_p50_ms":"sprite polling/preparation",
    "order_p50_ms":"CPU ordering", "pack_p50_ms":"packing",
    "upload_p50_ms":"upload calls", "encode_p50_ms":"draw encoding",
    "slot_wait_p50_ms":"frame-slot wait", "submit_p50_ms":"submit",
    "gpu_p50_ms":"GPU command duration",
}


def diagnose(out):
    rows=[json.loads(line) for line in (out/"runs.jsonl").read_text().splitlines() if line.strip()]
    meta=json.loads((out/"environment.json").read_text())
    items=[]
    lines=["# Before/after render diagnosis", "",
           "Phase medians overlap in the CPU/GPU pipeline; their sums are not total frame time.",
           "Observed phase increases identify follow-up measurements, not causation by themselves.", "",
           "| Case | Backend | FPS before → after | Speed ratio | Main observed phase increase |", "|---|---|---:|---:|---|"]
    for case in meta["cases"]:
        group=[row for row in rows if row["case"]==case["key"]]
        for backend in ("opengl","metal","vulkan"):
            pairs=comparable(group,"baseline-"+backend,"current-"+backend)
            if len(pairs)<3: continue
            before=statistics.mean(a for a,b in pairs);after=statistics.mean(b for a,b in pairs)
            changes={}
            for field,label in PHASES.items():
                # Old binaries can lack diagnostics; missing is not zero.
                phase_rows=[row for row in group if row["configuration"] in {"baseline-"+backend,"current-"+backend}]
                if not phase_rows or any(row["result"].get(field) is None for row in phase_rows): continue
                phase_pairs=comparable(group,"baseline-"+backend,"current-"+backend,field)
                if phase_pairs and all(a>=0 and b>=0 for a,b in phase_pairs):
                    changes[label]=statistics.median(b-a for a,b in phase_pairs)
            metrics={metric:regression(comparable(group,"baseline-"+backend,"current-"+backend,metric))
                     for metric in ("frame_avg_ms","frame_p95_ms","frame_p99_ms")}
            current=[row["result"] for row in group if row["configuration"]=="current-"+backend]
            old=[row["result"] for row in group if row["configuration"]=="baseline-"+backend]
            transfers={}
            for key in ("upload_bytes","transform_bytes","appearance_bytes","buffer_allocations","device_memory_allocations","gpu_order_draws"):
                if current and old and all(key in value for value in current+old):
                    transfers[key]={"before_per_frame":statistics.median(value[key]/value["frames"] for value in old),
                                    "after_per_frame":statistics.median(value[key]/value["frames"] for value in current)}
            rising=sorted(((label,delta) for label,delta in changes.items() if delta>0),key=lambda value:value[1],reverse=True)
            main=", ".join(f"{label} +{delta:.4f} ms" for label,delta in rising[:2]) or "no measured increase"
            lines.append(f"| {case['key']} | {backend} | {1000/before:.0f} → {1000/after:.0f} | {before/after:.3f}× | {main} |")
            items.append({"case":case["key"],"backend":backend,"before_fps":1000/before,"after_fps":1000/after,
                          "ratio":before/after,"phase_deltas_ms":changes,"regressions":metrics,"transfers":transfers})
    blocking=[item for item in items if any(value and value["failed"] for value in item["regressions"].values())]
    lines += ["", f"Detected regression groups: {len(blocking)}.", ""]
    for item in blocking:
        lines += ["## "+item["case"]+" / "+item["backend"], "",
                  "Regressing metrics: "+", ".join(key for key,value in item["regressions"].items() if value and value["failed"])+".",
                  "Observed phase deltas: "+json.dumps(item["phase_deltas_ms"],sort_keys=True),
                  "Transfer changes: "+json.dumps(item["transfers"],sort_keys=True), ""]
    (out/"diagnosis.json").write_text(json.dumps(items,indent=2))
    (out/"diagnosis.md").write_text("\n".join(lines))
    return items


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument("out",type=Path)
    args=parser.parse_args();diagnose(args.out.resolve())
