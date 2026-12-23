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
        "warnings": errors.count("WARNING:"),
        "max_other_jobs": max(int(jobs) for _, jobs in loads),
        **summarize(rows, fps),
    }, rows


def check(prefix, fps):
    report = []
    groups = {"enhanced": [], "forward_plus": []}
    for i, enhanced in enumerate((True, False, False, True), 1):
        base = f"{prefix}-{i}"
        try:
            info, rows = inspect_run(base, enhanced, fps)
        except (ValueError, OSError, KeyError) as exc:
            raise ValueError(f"{base}: {exc}") from exc
        report.append(info)
        groups[info["mode"]].extend(rows)
    require(len({(r["revision"], r["gpu"], r["frames"]) for r in report}) == 1, "mismatched builds, GPUs or frame counts")
    return {"target_fps": fps, "runs": report, "pooled": {k: summarize(v, fps) for k, v in groups.items()}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", help="Path prefix before -1 through -4")
    parser.add_argument("--target-fps", type=float, default=60)
    args = parser.parse_args()
    if not math.isfinite(args.target_fps) or args.target_fps <= 0:
        parser.error("Expected a positive frame rate")
    try:
        print(json.dumps(check(args.prefix, args.target_fps), indent=2))
    except ValueError as error:
        parser.error(str(error))
