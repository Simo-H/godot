# TacticalAI release baseline

Keep enhanced rendering opt-in. This test exercises the cluster layer on selected meshes alongside Forward+ in the same fork executable. The control uses Forward+ alone. Both paths retain the scene materials and native shadows. Selected geometry can use approximations. This test cannot establish equivalent output across all assets.

## Kiln Reach, The Line

Engine b8d60b7157, isolated TacticalAI export 7e68637773, Windows release optimized for speed, Vulkan on RTX 3080, separate rendering thread, fullscreen High at native 2560 by 1440, VSync and MSAA off. Each run had 47 units, seed 2026, 372 to 412 shots and three 600-frame camera cycles after warmup. Captures precede timing. Other graphical Godot windows were absent at sampling times. Up to six other Godot jobs could affect CPU time.

| Run | FPS | Frame p95 (ms) | Median GPU (ms) |
| --- | ---: | ---: | ---: |
| Enhanced 1 | 71.83 | 19.918 | 11.785 |
| Forward+ 2 | 72.07 | 20.463 | 11.652 |
| Forward+ 3 | 73.29 | 18.969 | 11.667 |
| Enhanced 4 | 71.79 | 19.764 | 11.715 |

Pooling 3,600 frames per mode gives 71.81 FPS enhanced and 72.68 FPS Forward+. Within 16.67 ms, the shares were 82.75% and 83.58%. Frame p99 was 27.00 and 29.58 ms respectively. Two trials per mode do not establish a reliable tail improvement. Enhanced activation took 14.01 seconds on the first profile launch and 4.46 seconds on the repeat. OS and driver caches were uncontrolled.

At the same camera position in runs 3 and 4 the mean absolute 8-bit RGB difference in the tower region (2020,60 to 2490,455 exclusive) was 1.29 levels versus 1.24 between the two controls. In the warehouse (870,270 to 1100,505) it was 1.58 versus 1.28. No clear quality gain was established. Water, smoke, markers and live actors vary between battles. Still frames cannot establish temporal stability.

## Check an externally recorded comparison

Run `python cluster_lab/check_line_release.py PATH_PREFIX --target-fps 60` with Python 3.10 or later. The external Line harness must supply four runs in the order above. For each stem from `PATH_PREFIX-1` through `PATH_PREFIX-4` provide the following files.

- `.stdout` with Godot build banner and Line native, capture, result and unload markers
- `.err` with stderr, including any engine warnings
- `.csv` with zero-based frame, wall_ms and gpu_ms columns
- `.png` containing the native capture
- `-load.txt` with periodic samples such as `gui=0 total=6` counting other graphical and total Godot jobs, sampled every five seconds here

A successful check validates the recorded inputs and reports timing statistics. Inspect warnings and captures separately. All four runs unloaded without runtime errors and each logged the experimental separate-thread warning and 14 asset UID fallbacks.

## Comparing renderer builds

Use `--compare-builds` with the checker for an enhanced-only comparison in candidate, control, control, candidate order. Add `--control-first` for the opposite order and `--first N` to select four consecutive runs starting at N. Use the same exported game data, camera path, render settings and frame count. Give each build its own fresh profile, then reuse it on that build's second run. Report first use and repeats separately. A fresh profile can still hit a previously compiled driver shader. Check the actual worker timings before comparing cold runs.

Set `GODOT_CLUSTER_STARTUP_TIMING=1` to see each pipeline build and the staged initialization times. Rigid lighting builds three independent pipelines for shadow pages and cards, probes and diffuse, and final lighting and reflections. The builds overlap, so their sum overstates latency. Set `GODOT_CLUSTER_SPLIT_LIGHTING=0` to use the combined pipeline for diagnosis. Other initialization paths keep the combined pipeline. Run `filter_test.tscn -- --test --staged` for a material graph added after prediction. Staged activation must poll through the replacement builds and match the existing filter, shadow, mip and motion checks.

Use `GODOT_PACING_TRACE=1` on both builds for attribution. The report counts engine iterations of at least 25 ms by longest stage between the native marker and the result. A pre-process event may include multiple physics steps. Physics callback counts are per step and overlap those iterations. CSV intervals are measured between game callbacks and can span parts of two iterations. Counts are diagnostic only, and zero counts without trace output are inconclusive. Run per-node tracing separately.

## Before enabling by default

Repeat on the current game release candidate with other jobs idle. Require frame p95 at or below 16.67 ms, review the worst spikes, and measure first and repeat activation separately. Use controlled replays with moving lights, reflective surfaces and camera cuts to demonstrate a visible benefit without new leaks, ghosting or missing geometry. Verify fallback and scene reloads under memory pressure on supported GPUs.
