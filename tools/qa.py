#!/usr/bin/env python3
"""Reproducible engine QA. Missing checks are BLOCKED, never PASS.

Run against an already-built CMake directory. Full profile includes 18 minutes
of fuzzing and a 30-minute runtime soak per selected backend. Use --stages to
resume individual stages into a NEW output directory; partial runs are labelled.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import signal
import subprocess
import sys
import time
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[1]
STAGES = ("headless", "gpu", "editor", "export", "fuzz", "soak")
ERRORS = re.compile(r"ERROR: (?:AddressSanitizer|LeakSanitizer)|AddressSanitizer:DEADLYSIGNAL|runtime error:|"
                    r"Validation Error:|\[ERROR\]\s*Vulkan validation:|failed assertion|"
                    r"Assertion[^\n]*failed|Assertion failure|"
                    r"(?:Metal|Shader) (?:API |GPU )?Validation [Ee]rror")


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for data in iter(lambda: f.read(1024 * 1024), b""):
            h.update(data)
    return h.hexdigest()


def source_state():
    def git(*args):
        return subprocess.check_output(["git", "-C", str(ROOT), *args])
    files = git("ls-files", "--cached", "--others", "--exclude-standard", "-z").split(b"\0")
    hashes = {}
    for raw in sorted(set(files)):
        if not raw:
            continue
        rel = os.fsdecode(raw)
        if rel.startswith(("build/", "bench/results/", "dist/", "export/")) or "__pycache__" in rel:
            continue
        if rel.startswith("docs/") or rel.endswith(".md"):
            continue  # reports/documentation do not participate in the compiled source identity
        path = ROOT / rel
        hashes[rel] = digest(path) if path.is_file() else "deleted"
    return {"head": git("rev-parse", "HEAD").decode().strip(),
            "status": git("status", "--short", "--untracked-files=no").decode(),
            "sha256": hashlib.sha256(json.dumps(hashes, sort_keys=True).encode()).hexdigest(),
            "files": hashes}


def stop_process(process):
    if process.poll() is not None:
        return
    if os.name == "nt":
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)], capture_output=True)
    else:
        os.killpg(process.pid, signal.SIGTERM)
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
    process.wait(timeout=10)


def resident_kib(pid):
    """Resident memory, sampled outside the frame loop (not an FPS metric)."""
    try:
        if os.name != "nt":
            result = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True, timeout=5)
            return int(result.stdout.strip()) if result.returncode == 0 else None
        import ctypes
        from ctypes import wintypes
        class Counters(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
                (name, ctypes.c_size_t) for name in ("peak", "working", "paged_peak", "paged", "nonpaged_peak", "nonpaged", "pagefile", "pagefile_peak")]
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        handle = kernel.OpenProcess(0x410, False, pid)
        if not handle:
            return None
        try:
            info = Counters()
            info.cb = ctypes.sizeof(info)
            api = ctypes.WinDLL("psapi").GetProcessMemoryInfo
            api.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
            return info.working // 1024 if api(handle, ctypes.byref(info), info.cb) else None
        finally:
            kernel.CloseHandle(handle)
    except (OSError, ValueError, subprocess.SubprocessError):
        return None


class Run:
    def __init__(self, out, metadata):
        self.out = out
        self.metadata = metadata
        self.tests = []

    def save(self):
        result = dict(self.metadata, tests=self.tests,
                      passed_requested_checks=bool(self.tests) and all(t["status"] == "PASS" for t in self.tests))
        temporary = self.out / "results.json.tmp"
        temporary.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        temporary.replace(self.out / "results.json")
        lines = ["# MyEngine QA", "", f"Profile: {self.metadata['profile']}",
                 f"Complete full profile: {self.metadata.get('complete', False)}", "",
                 "| Check | Status | Evidence |", "|---|---|---|"]
        for test in self.tests:
            log = test.get("log", "")
            lines.append(f"| {test['name']} | {test['status']} | [{log}]({log}) {test.get('detail', '')} |")
        (self.out / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")

    def record(self, name, status, detail):
        self.tests.append({"name": name, "status": status, "detail": detail})
        self.save()
        print(name, status, detail, flush=True)

    def command(self, name, command, *, env=None, cwd=ROOT, timeout=180, marker=None, files=(), strict_errors=False, expected_returncode=0):
        command = [str(arg) for arg in command]
        log = self.out / (re.sub(r"[^a-zA-Z0-9_.-]", "-", name) + ".log")
        test = {"name": name, "command": command, "cwd": str(cwd), "log": log.name,
                "status": "RUNNING", "timeout_seconds": timeout, "expected_returncode": expected_returncode}
        self.tests.append(test)
        self.save()
        start = time.monotonic()
        process = None
        try:
            with log.open("w", encoding="utf-8") as output:
                process = subprocess.Popen(command, cwd=cwd, env=env, stdout=output, stderr=subprocess.STDOUT,
                                           start_new_session=os.name != "nt")
                heartbeat = start + 45
                while process.poll() is None:
                    if time.monotonic() - start > timeout:
                        stop_process(process)
                        raise subprocess.TimeoutExpired(command, timeout)
                    if time.monotonic() > heartbeat:
                        rss = resident_kib(process.pid)
                        if rss is not None:
                            test.setdefault("rss_samples_kib", []).append({"seconds": round(time.monotonic() - start, 1), "kib": rss})
                            self.save()
                        print(name, f"running {time.monotonic() - start:.0f}s", flush=True)
                        heartbeat += 45
                    time.sleep(.1)
            text = log.read_text(encoding="utf-8", errors="replace")
            ok = process.returncode == expected_returncode and not ERRORS.search(text)
            if strict_errors and "[ERROR]" in text:
                ok = False
                test["detail"] = "unexpected engine error in log"
            if marker and marker not in text:
                ok = False
                test["detail"] = "completion marker missing: " + marker
            if any(not Path(p).is_file() for p in files):
                ok = False
                test["detail"] = "required output missing"
            test.update(status="PASS" if ok else "FAIL", returncode=process.returncode)
        except FileNotFoundError as error:
            test.update(status="BLOCKED", detail=str(error))
        except subprocess.TimeoutExpired:
            test.update(status="FAIL", detail="process timeout; child processes terminated")
        except BaseException:
            if process:
                stop_process(process)
            test.update(status="FAIL", detail="interrupted")
            raise
        finally:
            test["seconds"] = round(time.monotonic() - start, 3)
            self.save()
            print(name, test["status"], flush=True)
        return test["status"] == "PASS"


def executable(build, name):
    suffix = ".exe" if os.name == "nt" else ""
    candidates = [build / (name + suffix), build / (name + ".app") / "Contents/MacOS" / name]
    return next((p for p in candidates if p.is_file()), candidates[0])


def binary_directory(build, cache, config):
    # A leftover Debug/ directory is not evidence of a multi-config generator.
    multi = re.search(r"^CMAKE_CONFIGURATION_TYPES:[^=]+=.+$", cache, re.MULTILINE)
    return build / config if multi else build


def copy_project(out, name, tag):
    target = out / "projects" / tag / "Örnek Proje"
    shutil.copytree(ROOT / "templates" / name, target,
                    ignore=shutil.ignore_patterns(".myengine", "build", "export", "*.dylib", "*.dll"))
    return target


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--profile", choices=["smoke", "full"], default="smoke")
    parser.add_argument("--backends", nargs="+", choices=["opengl", "metal", "vulkan"])
    parser.add_argument("--stages", nargs="+", choices=STAGES)
    parser.add_argument("--config", default="Debug", help="multi-config CMake configuration")
    parser.add_argument("--fuzz-seconds", type=int, default=120)
    parser.add_argument("--soak-seconds", type=int, default=1800)
    parser.add_argument("--play-cycles", type=int, default=100)
    args = parser.parse_args(argv)
    if args.fuzz_seconds < 1 or args.soak_seconds < 1 or args.play_cycles < 0:
        parser.error("durations must be positive and cycles nonnegative")
    build = args.build.resolve()
    out = (args.out or ROOT / "build/qa" / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")).resolve()
    if (out / "results.json").exists():
        parser.error("output already contains a run; choose a new --out")
    out.mkdir(parents=True, exist_ok=True)
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8")
    binary_dir = binary_directory(build, cache, args.config)
    cached_config = re.search(r"^CMAKE_BUILD_TYPE:[^=]+=(.+)$", cache, re.MULTILINE)
    configuration = args.config if binary_dir != build or not cached_config else cached_config.group(1)
    compiled = [b for b in ("opengl", "metal", "vulkan") if f"MYENGINE_ENABLE_{b.upper()}:BOOL=ON" in cache]
    backends = list(dict.fromkeys(args.backends or compiled))
    stages = args.stages or (list(STAGES) if args.profile == "full" else ["headless", "gpu", "export"])
    metadata = {"profile": args.profile, "stages": stages, "backends": backends, "complete": False,
                "platform": platform.platform(), "build": str(build), "config": configuration,
                "source": source_state(), "cache_sha256": digest(build / "CMakeCache.txt"),
                "started_utc": datetime.now(timezone.utc).isoformat(),
                "limits": {"fuzz_seconds": args.fuzz_seconds, "soak_seconds": args.soak_seconds,
                           "play_cycles": args.play_cycles}}
    run = Run(out, metadata)
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(("MYENGINE_", "MVK_CONFIG_")) or key in ("MTL_DEBUG_LAYER", "MTL_SHADER_VALIDATION"):
            del env[key]
    env.update(MYENGINE_USER_ROOT=str(out / "user"), MYENGINE_EDITOR_NO_PERSIST="1",
               MYENGINE_PIPELINE_CACHE_DIR=str(out / "pipeline-cache"), MYENGINE_MUTE="1", MYENGINE_NO_ERROR_DIALOGS="1")
    sanitized = "MYENGINE_ENABLE_SANITIZERS:BOOL=ON" in cache
    if sanitized:
        env["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=1:strict_string_checks=1:detect_stack_use_after_return=1"
        env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
        # Only Apple's external PDF lexer is exempted; engine code remains instrumented.
        if sys.platform == "darwin":
            env["ASAN_OPTIONS"] += ':suppressions="' + str(ROOT / "tests/asan-macos.supp") + '"'
    else:
        env.pop("ASAN_OPTIONS", None)
        env.pop("UBSAN_OPTIONS", None)
    metadata["environment"] = {k: v for k, v in env.items() if k.startswith(("MYENGINE_", "ASAN_", "UBSAN_"))}
    bins = [p for p in binary_dir.glob("MyEngine*") if p.is_file() and p.suffix not in (".pdb", ".lib", ".exp")]
    editor = executable(binary_dir, "MyEngine")
    if editor.is_file():
        bins.append(editor)
    metadata["binary_sha256"] = {str(p): digest(p) for p in bins}
    run.save()
    try:
        if "headless" in stages:
            run.command("ctest", ["ctest", "--test-dir", build, "-C", configuration, "--output-on-failure",
                                  "--no-tests=error", "--parallel", "1"], env=env, timeout=1800)
        if "editor" in stages and sys.platform == "darwin":
            run.command("native-close-menu", [executable(binary_dir, "MyEngineNativeMenuChecks")], env=env)
        if "gpu" in stages and "opengl" in backends and os.name != "nt":
            run.command("opengl-incomplete-startup", [executable(binary_dir, "MyEngineGLInitFailureChecks")], env=env)
        if not backends and any(s in stages for s in ("gpu", "editor", "export", "soak")):
            run.record("backends", "BLOCKED", "no compiled backend")
        for backend in backends:
            if backend not in compiled:
                run.record(backend, "BLOCKED", "requested backend not compiled")
                continue
            graphics_env = dict(env, MYENGINE_RHI=backend)
            if backend == "metal":
                graphics_env.update(MTL_DEBUG_LAYER="1", MTL_SHADER_VALIDATION="1")
            if backend == "vulkan":
                graphics_env.update(MYENGINE_VK_VALIDATION="1", VK_LAYER_VALIDATE_SYNC="1")
                layers = Path("/opt/homebrew/share/vulkan/explicit_layer.d")
                if layers.is_dir():
                    graphics_env.setdefault("VK_LAYER_PATH", str(layers))
            if "gpu" in stages:
                # The unsanitized parity runner below already executes strict
                # correctness with validation. Sanitizer builds use this path
                # instead, since they intentionally omit that parity runner.
                if sanitized:
                    run.command(backend + "-correctness", [executable(binary_dir, "MyEngineRenderTests"), backend],
                                env=graphics_env, timeout=300)
                run.command(backend + "-window", [executable(binary_dir, "MyEngineRuntimeWindowChecks")], env=graphics_env)
            if "editor" in stages:
                for template in ("empty", "sonfener"):
                    for size in ("1600x1000", "1000x700"):
                        tag = f"{backend}-{template}-{size}"
                        project = copy_project(out, template, tag)
                        cycle_count = args.play_cycles if template == "sonfener" and size == "1600x1000" else 0
                        shot = out / (tag + ".png")
                        sweep_env = dict(graphics_env, MYENGINE_PROJECT=str(project), MYENGINE_WINDOW_SIZE=size,
                                         MYENGINE_EDITOR_SWEEP="1", MYENGINE_EDITOR_TRUST_ANSWER="trust",
                                         MYENGINE_EDITOR_PLAY_CYCLES=str(cycle_count), MYENGINE_SCREENSHOT=str(shot),
                                         MYENGINE_SCREENSHOT_FRAME="120")
                        run.command(tag, [editor], env=sweep_env, cwd=project, timeout=900, marker="[TARAMA] bitti", files=[shot], strict_errors=True)
            if "export" in stages:
                for template in ("empty", "sonfener"):
                    tag = f"export-{backend}-{template}"
                    project = copy_project(out, template, tag)
                    if template == "empty":
                        # Empty template deliberately has no scene. Create the minimum camera scene in its COPY.
                        shutil.copyfile(ROOT / "tests/golden/editor/scene_empty.json", project / "Main.json")
                        config = json.loads((project / "project.json").read_text(encoding="utf-8"))
                        config["startScene"] = "Main.json"
                    else:
                        config = json.loads((project / "project.json").read_text(encoding="utf-8"))
                    config.setdefault("game", {})["renderer"] = backend
                    (project / "project.json").write_text(json.dumps(config, ensure_ascii=False), encoding="utf-8")
                    destination = out / "exports" / tag
                    if run.command(tag, [editor, "--export", project, "--out", destination, "--name", "QA", "--no-zip"],
                                   env=env, timeout=600, strict_errors=True):
                        game = destination / "QA.app/Contents/MacOS/QA" if sys.platform == "darwin" else destination / "QA" / ("QA.exe" if os.name == "nt" else "QA")
                        shot = out / (tag + ".png")
                        game_env = dict(graphics_env, MYENGINE_SCREENSHOT=str(shot), MYENGINE_SCREENSHOT_FRAME="120", MYENGINE_SCREENSHOT_EXIT="1")
                        run.command(tag + "-launch", [game], env=game_env, cwd=out, timeout=90, files=[shot], strict_errors=True)
                        if template == "sonfener":
                            module = (destination / "QA.app/Contents/Frameworks/GameScripts.dylib" if sys.platform == "darwin"
                                      else game.parent / ("GameScripts.dll" if os.name == "nt" else "GameScripts.so"))
                            if module.is_file():
                                backup = module.with_suffix(module.suffix + ".backup")
                                module.rename(backup)
                                try:
                                    module.write_bytes(b"deliberately corrupt native module")
                                    run.command(tag + "-bad-module", [game], env=graphics_env, cwd=out, timeout=30,
                                                expected_returncode=1, marker="Script modülü yüklenemedi")
                                finally:
                                    module.unlink(missing_ok=True)
                                    backup.rename(module)
            if "soak" in stages:
                project = copy_project(out, "sonfener", backend + "-soak")
                # Long stability runs use production defaults. GPU/shader
                # validation is exercised separately by the correctness stage;
                # its instrumentation has a large memory/CPU cost on macOS.
                soak_env = dict(env, MYENGINE_RHI=backend)
                run.command(backend + "-soak", [executable(binary_dir, "MyEngineRuntimeSoak"), backend,
                                               args.soak_seconds, project], env=soak_env, cwd=project,
                            timeout=args.soak_seconds + 120, marker="PASS soak complete", strict_errors=True)
        if "gpu" in stages and not sanitized:
            run.command("gpu-parity", [sys.executable, ROOT / "tools/render_checks.py", "--build", binary_dir,
                                      "--out", out / "render", "--validation", "--vulkan-faults",
                                      "--backends", *backends], env=env, timeout=600)
        if "fuzz" in stages:
            for target, corpus in (("scene", [ROOT / "tests/fuzz/corpus/scene", ROOT / "tests/golden", ROOT / "templates/sonfener"]),
                                   ("pak", []), ("project", [ROOT / "templates/empty/project.json", ROOT / "templates/sonfener/project.json"])):
                for seed in (7, 42, 1337):
                    run.command(f"fuzz-{target}-{seed}", [executable(binary_dir, "MyEngineFuzz_" + target),
                                "--seconds", args.fuzz_seconds, "--seed", seed, "--keep-last", out / f"fuzz-{target}-{seed}.bin", *corpus],
                                env=env, timeout=args.fuzz_seconds + 30)
            if not sanitized:
                run.record("fuzz-instrumentation", "BLOCKED", "ASan/UBSan build required for full fuzz acceptance")
        current = source_state()
        run.record("source-unchanged", "PASS" if current["sha256"] == metadata["source"]["sha256"] else "FAIL",
                   "source SHA256 before/after")
        unchanged = all(Path(p).is_file() and digest(Path(p)) == h for p, h in metadata["binary_sha256"].items())
        run.record("binaries-unchanged", "PASS" if unchanged else "FAIL", "binary SHA256 before/after")
        metadata["complete"] = (args.profile == "full" and set(stages) == set(STAGES) and
                                args.fuzz_seconds >= 120 and args.soak_seconds >= 1800 and args.play_cycles >= 100 and
                                all(t["status"] == "PASS" for t in run.tests))
        run.save()
        return 0 if all(t["status"] == "PASS" for t in run.tests) else 1
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        run.record("runner", "BLOCKED", str(error))
        return 1


if __name__ == "__main__":
    sys.exit(main())
