"""Check a release comparison from the TacticalAI Line benchmark. Python 3.10+."""

import argparse
import csv
import json
import math
from pathlib import Path
import re
import statistics
import struct


def require(condition, message):
    if not condition:
        raise ValueError(message)


def summarize(rows, fps):
    wall, gpu = (sorted(x) for x in zip(*rows))
    n = len(wall)
    return {
        "frames": n,
        "fps": round(1000 / statistics.mean(wall), 2),
        "within_budget_pct": round(100 * sum(t <= 1000 / fps for t in wall) / n, 2),
        "median_ms": round(statistics.median(wall), 3),
        "p95_ms": wall[math.ceil(n * 0.95) - 1],
        "p99_ms": wall[math.ceil(n * 0.99) - 1],
        "worst_ms": wall[-1],
        "gpu_median_ms": round(statistics.median(gpu), 3),
        "gpu_p95_ms": round(gpu[math.ceil(n * 0.95) - 1], 3),
    }


def trace_summary(text):
    """Keep initial loading and teardown out of in-battle stall attribution."""
    startup, marker, measured = text.partition("LINE NATIVE ")
    require(marker and "LINE RESULT " in measured, "missing measurement interval")
    measured = measured.partition("LINE RESULT ")[0]
    activation = re.search(r"LINE ACTIVE after_frames=\d+ ms=([0-9.]+)", startup)
    pipelines = [int(x) for x in re.findall(r"Cluster lighting pipeline: (\d+) us", startup)]
    # Each entry reports the longest stage in one traced >=25 ms engine
    # iteration. The game's CSV samples different boundaries (_process).
    parts = ("pre_process_us", "wait_us", "process_us", "sync_us", "draw_us")
    dominant = dict.fromkeys(parts, 0)
    for event in re.findall(r"^Frame spike .*", measured, re.MULTILINE):
        fields = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", event)}
        require(all(k in fields for k in parts), "incomplete frame trace")
        dominant[max(parts, key=fields.get)] += 1
    return {
        "pacing_trace_observed": any(
            tag in text for tag in ("Frame spike drawn=", "Idle pacing mode=", "Vulkan queue family=")
        ),
        "activation_ms": float(activation[1]) if activation else None,
        "lighting_pipeline_ms": sorted(t / 1000 for t in pipelines),
        "dominant_stage_counts": dominant,
        "fence_spikes": measured.count("Device fence spike "),
        "submit_spikes": measured.count("Vulkan submit spike "),
        "present_spikes": measured.count("Vulkan present spike "),
        "physics_callbacks_over_16ms": sum(
            int(x) > 16000 for x in re.findall(r"^Physics spike .* callbacks_us=(\d+)", measured, re.MULTILINE)
        ),
    }


def inspect_run(base, enhanced, fps):
    def read(suffix):
        return Path(str(base) + suffix).read_text(encoding="utf-8-sig", errors="replace")

    text = read(".stdout")
    errors = read(".err")
    native = next((line for line in text.splitlines() if line.startswith("LINE NATIVE ")), "")
    revision = re.search(r"custom_build\.([a-f0-9]+)", text)
    require(revision and "release=true" in native, "missing release revision")
    for key in ("screen=(2560, 1440)", "viewport=(2560, 1440)", "scale=1.0", "layer=(2560, 1440)"):
        require(f" {key} " in f" {native} ", "expected native 1440p")
    require("GPU=" in native and native.partition("GPU=")[2].partition(" screen=")[0], "missing GPU")
    mode = "native=true active=true baseline=false" if enhanced else "native=false active=false baseline=true"
    require(mode in native, "unexpected renderer")
    require("LINE scene unloaded" in text and "ERROR:" not in errors + text, "runtime error or incomplete unload")
    result = re.search(r"LINE RESULT frames=(\d+).*?peak=(\d+) fired=(\d+).*?native_frames=(\d+)", text)
    require(result, "missing benchmark result")
    n, peak, fired, active = map(int, result.groups())
    require(n > 0 and n == active and peak == 47 and fired > 0, "incomplete native battle")
    require("LINE CAPTURE 0" in text, "missing capture")
    with Path(str(base) + ".png").open("rb") as f:
        header = f.read(24)
    require(header[:8] == b"\x89PNG\r\n\x1a\n" and header[16:] == struct.pack(">II", 2560, 1440), "wrong capture size")
    loads = re.findall(r"gui=(\d+) total=(\d+)", read("-load.txt"))
    require(loads and not any(int(g) for g, _ in loads), "missing or overlapping graphics process samples")
    rows = []
    for row in csv.DictReader(read(".csv").splitlines()):
        pair = float(row["wall_ms"]), float(row["gpu_ms"])
        require(int(row["frame"]) == len(rows) and all(math.isfinite(v) and v > 0 for v in pair), "invalid sample")
        rows.append(pair)
    require(len(rows) == n, "sample count mismatch")
    return {
        "revision": revision[1],
        "gpu": native.partition("GPU=")[2].partition(" screen=")[0],
        "mode": "enhanced" if enhanced else "forward_plus",
        "shots": fired,
        "trace": trace_summary(text),
        "warnings": errors.count("WARNING:"),
        "max_other_jobs": max(int(jobs) for _, jobs in loads),
        **summarize(rows, fps),
    }, rows


def check(prefix, fps, compare_builds=False, first=1, control_first=False):
    require(first > 0, "expected a positive first run number")
    require(compare_builds or not control_first, "--control-first requires --compare-builds")
    report = []
    groups = {"candidate": [], "control": []} if compare_builds else {"enhanced": [], "forward_plus": []}
    for i, outer in enumerate((True, False, False, True), first):
        candidate = outer != control_first
        base = f"{prefix}-{i}"
        try:
            info, rows = inspect_run(base, compare_builds or candidate, fps)
        except (ValueError, OSError, KeyError) as exc:
            raise ValueError(f"{base}: {exc}") from exc
        if compare_builds:
            info["mode"] = "candidate" if candidate else "control"
        report.append(info)
        groups[info["mode"]].extend(rows)
    require(len({(r["gpu"], r["frames"]) for r in report}) == 1, "mismatched GPUs or frame counts")
    revisions = [r["revision"] for r in report]
    if compare_builds:
        require(revisions[0] != revisions[1] and revisions == revisions[::-1], "expected two builds in ABBA order")
    else:
        require(len(set(revisions)) == 1, "mismatched builds")
    return {"target_fps": fps, "runs": report, "pooled": {k: summarize(v, fps) for k, v in groups.items()}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", help="Path prefix before the numbered runs")
    parser.add_argument("--target-fps", type=float, default=60)
    parser.add_argument("--first", type=int, default=1, help="First of four consecutive runs")
    parser.add_argument("--compare-builds", action="store_true", help="Enhanced on candidate, control, control, candidate")
    parser.add_argument("--control-first", action="store_true", help="Run control, candidate, candidate, control instead")
    args = parser.parse_args()
    if not math.isfinite(args.target_fps) or args.target_fps <= 0:
        parser.error("Expected a positive frame rate")
    try:
        print(json.dumps(check(args.prefix, args.target_fps, args.compare_builds, args.first, args.control_first), indent=2))
    except ValueError as error:
        parser.error(str(error))
