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

## Before enabling by default

Repeat on the current game release candidate with other jobs idle. Require frame p95 at or below 16.67 ms, review the worst spikes, and measure first and repeat activation separately. Use controlled replays with moving lights, reflective surfaces and camera cuts to demonstrate a visible benefit without new leaks, ghosting or missing geometry. Verify fallback and scene reloads under memory pressure on supported GPUs.
