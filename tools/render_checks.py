#!/usr/bin/env python3
"""Strict GPU correctness/parity runner; never treats a failing backend as a skip."""
import argparse
import json
import math
import os
import re
from pathlib import Path
import sys
from render_suite import ROOT, execute, sha256


def process_passed(result):
    """A zero exit status does not excuse validation errors during teardown."""
    log=result.stdout+'\n'+result.stderr
    errors=(r'\[ERROR\]\s*Vulkan validation:',r'Validation Error:',
            r'ERROR: AddressSanitizer',r'AddressSanitizer:DEADLYSIGNAL',r'runtime error:',
            r'failed assertion',r'(?:Metal|Shader) (?:API |GPU )?Validation [Ee]rror')
    return result.returncode==0 and not any(re.search(marker,log) for marker in errors)


def sampling_phase_matches(requested, log):
    """A diagnostic must prove the binary applied the requested fixture change."""
    marker = re.search(r"RHI parity UV phase: ([^\s]+)", log)
    try:
        expected = float(requested)
        actual = float(marker.group(1)) if marker else float('nan')
        return math.isfinite(expected) and math.isfinite(actual) and abs(expected) <= .01 and actual == expected
    except (ValueError, OverflowError):
        return False


def acceptance_passed(records):
    # Only cross-API image comparisons in the explicitly selected boundary
    # experiment are observations. Crashes, validation and readback still gate.
    return all(r['passed'] for r in records if not r.get('diagnostic', False))


def boundary_observation(mode, result):
    # Dimension changes and unreadable images are not sampling observations.
    return (mode in ('light', 'shapes', 'shader') and result.returncode == 1
            and re.search(r'^FARKLI .* \| \d+ / 86016 piksel farkli ', result.stdout, re.MULTILINE) is not None)


def vulkan_configuration(log):
    sync=re.search(r'Vulkan runtime:.*synchronization2=(\d+)',log)
    depth=re.search(r'Vulkan frames in flight: (\d+)',log)
    present=re.search(r'Vulkan present completion: ([^\n]+)',log)
    result={'synchronization2':bool(int(sync.group(1))) if sync else None,
            'frame_depth':int(depth.group(1)) if depth else None,
            'present_completion':present.group(1) if present else 'unreported'}

    fields={
        'descriptor_tier':r'Vulkan instance descriptor tier: (\w+)',
        'sprite_color':r'Vulkan ordinary sprite color IO: ([^\n]+)',
        'solid_shader':r'Vulkan minimal solid sprite shader: ([^\n]+)',
        'color_io':r'Vulkan 16-bit color IO: ([^\n]+)',
        'driver':r'Vulkan runtime: .*driver=([^,\n]+)',
        'global_configuration':r'MoltenVK global config: ([^\n]+)',
    }
    for name,pattern in fields.items():
        match=re.search(pattern,log)
        if match:result[name]=match.group(1)
    return result


def metal_configuration(log):
    actual=re.search(r'Metal runtime: api=(\w+), requested=(\w+), depth=(\d+)',log)
    result={'api':actual.group(1) if actual else 'unreported',
            'requested':actual.group(2) if actual else 'unreported',
            'frame_depth':int(actual.group(3)) if actual else None}
    sprite=re.search(r'Metal sprite path: (\w+)',log)
    if sprite:result['sprite_path']=sprite.group(1)
    fetch=re.search(r'Metal sprite fetch: (\w+)',log)
    if fetch:result["sprite_fetch"]=fetch.group(1)
    bloom=re.search(r'Metal bloom path: (\w+)',log)
    if bloom:result['bloom_path']=bloom.group(1)
    transfers=re.search(r'Metal frame transfers: (\w+)',log)
    if transfers:result['frame_transfers']=transfers.group(1)
    compiler=re.search(r'Metal pipeline compiler: (\w+), archive=(\w+)',log)
    if compiler:result['pipeline_compiler']=compiler.group(1);result['archive_initial_state']=compiler.group(2)
    return result


def metal_request_error(options,effective):
    for option,field in [('MYENGINE_METAL_SPRITE_FETCH','sprite_fetch'),('MYENGINE_METAL_BLOOM','bloom_path'),('MYENGINE_METAL_TRANSFERS','frame_transfers')]:
        if option in options and effective.get(field)!=options[option]:return option+': effective path missing or different'
    api=options.get('MYENGINE_METAL_API')
    if api in {'legacy','metal4'} and effective.get('api')!=api:return 'effective Metal API missing or different'
    sprite=options.get('MYENGINE_METAL_SPRITE_PATH')
    if sprite and effective.get('sprite_path')!=('optimized' if sprite=='auto' else sprite):return 'effective Metal sprite path missing or different'
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build/mac-debug")
    parser.add_argument("--out", type=Path, default=ROOT / "build/render-checks")
    parser.add_argument("--backends", nargs="+", choices=["opengl", "metal", "vulkan"])
    parser.add_argument("--validation", action="store_true")
    parser.add_argument("--correctness-only", action="store_true")
    parser.add_argument("--sampling-boundary-diagnostic", action="store_true",
                        help="preserve zero-phase nearest-sampling counterexamples; only cross-API color differences are observational")
    parser.add_argument("--vulkan-faults",action="store_true",help="isolated terminal submission/pool failure tests")
    args = parser.parse_args()
    # Nearest sampling is discontinuous at an exact texel boundary. Use a
    # representable phase (1/32 texel on these 32x32 fixtures), without changing
    # geometry, filters, production shaders or comparison tolerances. Direct
    # MyEngineRhiParity invocations retain the original zero-phase fixture.
    phase = '0' if args.sampling_boundary_diagnostic else os.environ.get('MYENGINE_PARITY_UV_PHASE', '0.0009765625')
    suffix = ".exe" if os.name == "nt" else ""
    bench = (args.build / ("MyEngineRenderBench" + suffix)).resolve()
    parity = (args.build / ("MyEngineRhiParity" + suffix)).resolve()
    correctness = (args.build / ("MyEngineRenderTests" + suffix)).resolve()
    for binary in (bench, parity, correctness):
        if not binary.is_file(): parser.error("missing binary: " + str(binary))
    listing = execute([bench, "--list-backends"])
    available = [line for line in listing.stdout.splitlines() if line in {"metal", "opengl", "vulkan"}]
    backends = args.backends or available
    if listing.returncode or not backends or any(b not in available for b in backends): parser.error("requested backends are not compiled")
    out = args.out.resolve(); out.mkdir(parents=True, exist_ok=True)
    records = []
    hashes = {str(binary): sha256(binary) for binary in (bench,parity,correctness)}
    environments = {}
    unavailable_tests=[]
    for backend in backends:
        env = os.environ.copy()
        env.pop("MYENGINE_RHI", None)
        env['MYENGINE_PARITY_UV_PHASE'] = phase
        env["MYENGINE_PIPELINE_CACHE_DIR"] = str(out / "pipeline-cache")
        if args.validation and backend == "metal":
            env["MTL_DEBUG_LAYER"] = "1"
            env["MTL_SHADER_VALIDATION"] = "1"
        if args.validation and backend == "vulkan":
            env["MYENGINE_VK_VALIDATION"] = "1"
            env["VK_LAYER_VALIDATE_SYNC"] = "1"
            layer = Path("/opt/homebrew/share/vulkan/explicit_layer.d")
            if sys.platform == "darwin" and layer.is_dir(): env.setdefault("VK_LAYER_PATH", str(layer))
        environments[backend] = env
        result = execute([correctness, backend], env=env)
        (out / (backend + "-correctness.log")).write_text(result.stdout + "\nSTDERR\n" + result.stderr)
        passed=process_passed(result)
        effective=(vulkan_configuration(result.stdout+result.stderr) if backend=='vulkan' else
                   metal_configuration(result.stdout+result.stderr) if backend=='metal' else None)
        if backend=="metal" and metal_request_error(env,effective):passed=False
        records.append({"backend":backend,"test":"correctness","passed":passed,"effective_configuration":effective})
        print(backend,"correctness","PASS" if passed else "FAIL",flush=True)
        if args.vulkan_faults and backend=="vulkan":
            faults=["frame.end","frame.reset","frame.submit","queue.submit","descriptor.reset","command.reset","present.queue"]
            if effective and 'maintenance1 fences' in effective['present_completion']: faults+=['present.wait','present.reset']
            else: unavailable_tests+=['present.wait','present.reset']
            for fault in faults:
                result=execute([correctness,backend,fault],env=env,timeout=30)
                (out/(backend+"-fault-"+fault+".log")).write_text(result.stdout+"\nSTDERR\n"+result.stderr)
                passed=process_passed(result)
                records.append({"backend":backend,"test":"fault-"+fault,"passed":passed})
                print(backend,fault,"PASS" if passed else "FAIL",flush=True)
        for mode in (() if args.correctness_only else ("batch", "post", "light", "shapes", "shader", "viewport")):
            image = out / (backend + "-" + mode + ".png")
            result = execute([parity, backend, image, mode], env=env)
            (out / (backend + "-" + mode + ".log")).write_text(result.stdout + "\nSTDERR\n" + result.stderr)
            passed = process_passed(result) and image.is_file()
            passed = passed and sampling_phase_matches(phase, result.stdout + result.stderr)
            records.append({"backend": backend, "test": mode, "passed": passed})
            print(backend, mode, "PASS" if passed else "FAIL", flush=True)
    if not args.correctness_only and all(r["passed"] for r in records) and len(backends) > 1:
        for mode in ("batch", "post", "light", "shapes", "shader", "viewport"):
            for other in backends[1:]:
                result = execute([bench, "compare", out / (backends[0] + "-" + mode + ".png"),
                                  out / (other + "-" + mode + ".png"), "2" if mode == "light" else "1",
                                  out / (other + "-" + mode + "-diff.png")])
                # compare returns 1 for a color mismatch. Any other failure is
                # still fatal, including a missing/corrupt image or tool crash.
                diagnostic = args.sampling_boundary_diagnostic and boundary_observation(mode, result)
                records.append({"backend": other, "reference": backends[0], "test": mode + "-parity", "passed": result.returncode == 0, "diagnostic": diagnostic, "detail": result.stdout})
                label = 'DIFFERENT (boundary observation)' if diagnostic and result.returncode else ('PASS' if result.returncode == 0 else 'FAIL')
                print(other, mode, "parity", label, flush=True)
    options = {key: os.environ[key] for key in ("MYENGINE_PARITY_UV_PHASE", "ASAN_OPTIONS", "UBSAN_OPTIONS", "MYENGINE_METAL_API", "MYENGINE_METAL_SPRITE_PATH", "MYENGINE_METAL_SPRITE_FETCH", "MYENGINE_METAL_BLOOM", "MYENGINE_METAL_TRANSFERS", "MYENGINE_METAL_BARRIER", "MYENGINE_METAL_EAGER_EVENTS", "MYENGINE_VK_FLOAT16", "MYENGINE_VK_NO_FLOAT16", "MYENGINE_VK_FRAMES_IN_FLIGHT", "MYENGINE_FRAMES_IN_FLIGHT", "MYENGINE_GPU_TIMESTAMPS", "MYENGINE_VK_BUFFER_POOL", "MYENGINE_VK_DEVICE_LOCAL_STREAMS", "MYENGINE_GL_RANGE_UPLOADS", "MYENGINE_GPU_ORDER", "MYENGINE_FUSED_BLOOM","MYENGINE_VK_DESCRIPTOR_MODE","MYENGINE_VK_SPRITE_COLOR","MYENGINE_VK_SOLID_SPRITES","MYENGINE_VK_INDEXED_MODE","MYENGINE_VK_RETAINED_PACKET_CAP","MYENGINE_VK_NO_SYNC2","MYENGINE_VK_NO_PRESENT_FENCES","MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS","MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS","MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS") if key in os.environ}
    unchanged=all(binary.is_file() and sha256(binary)==hashes[str(binary)] for binary in (bench,parity,correctness))
    if not unchanged:
        records.append({"backend":"all","test":"binary-provenance","passed":False,
                        "detail":"a test binary changed while the suite was running"})
    options['MYENGINE_PARITY_UV_PHASE'] = phase
    (out / "results.json").write_text(json.dumps({"validation": args.validation, "vulkan_faults":args.vulkan_faults, "correctness_only": args.correctness_only, "sampling_fixture": 'boundary-diagnostic' if args.sampling_boundary_diagnostic else 'stable', "backends": backends, "binary_sha256": hashes, "binaries_unchanged":unchanged,"test_options": options, "unavailable_optional_tests":unavailable_tests,"tests": records}, indent=2))
    return 0 if acceptance_passed(records) else 1


if __name__ == "__main__":
    sys.exit(main())
