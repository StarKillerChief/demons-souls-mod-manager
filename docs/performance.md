# Performance: the idle cost of the window

The window should cost next to nothing while the player is just looking at it, on a weak 4-core PC too. The one thing
that moves on its own is the animated fog behind the interface (two cloud layers sliding over the smoke: `fog_a` one
window width to the left in 30 s, `fog_b` to the right in 46 s). It holds still when the window is unfocused or
minimised, when the player turns it off in About, and when Windows "Show animations" is off.

## How it is measured

`desmm-ui.exe --bench <seconds>` (see the comment above `run_bench` in `src/ui/main.cpp`) sets a screen up from fixture
data exactly like a snapshot and then runs **the real loop**: the same sleep (`loop_wait_ms`), the same `App::update`, the
same `FramePainter`/`BackdropPainter`, presented with VSync to a hidden window that is never shown. Nothing real is read
or written; nothing is captured from the screen. It prints one JSON line:

| field | meaning |
|---|---|
| `wall_s`, `cpu_s` | wall time of the loop and process CPU time (user + kernel, `GetProcessTimes`) over the same span |
| `cpu_pct_one_core` | `cpu_s / wall_s`: percent of one core |
| `cpu_pct_machine`, `cpu_pct_allowed_cpus` | the same divided by all logical CPUs / by the CPUs in the affinity mask |
| `frames`, `fps` | frames presented |
| `ui_renders` | how many of them drew every widget again (the costly part; the rest reuse the cached interface texture) |
| `wakeups`, `events` | times the loop woke up; SDL events received (the hidden window gets 7 at start, then none) |
| `paint_ms_avg/max` | wall time to draw and present one frame (the first frame includes loading fonts and pictures) |
| `peak_working_set_mb` | peak memory |

`python tools/bench_idle.py` runs the matrix (fog on/off x 1280x720/1920x1080 x all CPUs / 4 logical CPUs x Direct3D 11 /
software renderer), 30 s per run. It first waits for a quiet PC (no compiler, no Soulbrandt, no other desmm-ui, load under
15 %) and only ever stops the processes it started. The 4-CPU runs restrict the process to CPUs 0-3 (affinity `0xF`);
that limits parallelism but not per-core speed, so it is a lower bound for a real weak PC. The GPU column is the
Windows counter `GPU Engine(pid_N_*engtype_3D)\Utilization Percentage`, sampled once a second with `typeperf` and
averaged (percent of the GPU's 3D engine).

CTest: `desmm_bench_idle` runs `bench_idle.py --quick` (fog on vs off, 1280x720, 4 CPUs, 20 s each) and fails if the fog
costs more than 2 % of one core over fog off, if the fog did not move, or if a fog frame drew the widgets again. It wants a quiet PC
and takes about a minute, so it is off by default: configure with `-DDESMM_PERF_TESTS=ON`, then
`ctest --preset release -L perf`.

## Results (2026-12-21, owner's PC: 12 logical CPUs, Windows 10, Direct3D 11; library screen, look-alike kit, 30 s runs)

Before: the fog was an RmlUi animation in the stylesheet (`#fog1`/`#fog2` with `@keyframes`), so every fog frame
dirtied the document and the whole interface was drawn again, ten times a second.
After: the fog is drawn by `BackdropPainter` under the cached interface texture; a fog frame is the backdrop plus one
quad, and the widgets are drawn only when they change.

CPU in percent of one core; "4 CPUs" = affinity 0xF. Fog off is the same before and after (the window sleeps).

| renderer | size | CPUs | fog off | fog on, before | fog on, after | widgets drawn in 30 s (before / after) | GPU 3D, fog on (before / after) |
|---|---|---|---|---|---|---|---|
| Direct3D 11 | 1280x720 | all | 0.16 % | 1.20 % | 0.94 % | 302 / 12 | 0.88 % / 0.59 % |
| Direct3D 11 | 1280x720 | 4 | 0.10 % | 1.09 % | 0.99 % | 302 / 12 | 0.95 % / 0.62 % |
| Direct3D 11 | 1920x1080 | all | 0.16 % | 1.15 % | 0.94 % | 302 / 12 | 1.57 % / 0.83 % |
| Direct3D 11 | 1920x1080 | 4 | 0.16 % | 1.51 % | 0.99 % | 302 / 12 | 1.56 % / 0.91 % |
| software | 1280x720 | all | 0.47-0.83 % | 41.3 % (6 fps) | 4.9 % (5 fps) | 178 / 12 | - |
| software | 1280x720 | 4 | 0.73 % | 41.0 % (6 fps) | 4.8 % (5 fps) | 177 / 12 | - |
| software | 1920x1080 | all | 0.88 % | 46.0 % (5.5 fps) | 10.8 % (4.7 fps) | 165 / 12 | - |
| software | 1920x1080 | 4 | 0.83 % | 45.6 % (5.5 fps) | 10.5 % (4.7 fps) | 164 / 12 | - |

Fog off: 3 frames in 30 s (the first picture and the start-up events) and 25-95 wake-ups, all of them timed sleeps
(`SDL_WaitEventTimeout`): no busy-wait. Peak memory: about 54 MB (Direct3D 11), 44-74 MB (software; the window-sized
caches below).

Reading the Direct3D 11 numbers: the cost left with the fog on is about 1 ms of CPU per frame, almost all of it in
`SDL_RenderPresent` and the driver, ten times a second: under 1 % of one core, about 0.25 % of a 4-CPU machine, and the GPU
does a few window-sized quads. Drawing the widgets was only about 0.25 ms of each old frame; the bigger saving is on the
GPU (about 40 % less) and on the software renderer.

The 12 widget redraws left (one every 2.5 s) are not the fog: the "is the game running" poll hands its answer back
through the main-thread queue, and `App::update` marks the document dirty whenever that queue ran anything. That costs
about 0.1 ms each and is the same with the fog off in the real window.

## What changed (and why the look is the same)

- `src/ui/backdrop_painter.{hpp,cpp}`: draws the window colour (`#0a0908`), the smoke (`kit/smoke.png`, stretched to the
  window) and the two fog layers (each twice the window wide, the same speeds and directions as the old keyframes). A
  still fog stands at -20 % / -60 %, where the old `.fogoff` rule put it, so every snapshot is unchanged; pausing now
  freezes the fog where it is instead of jumping back.
- `assets/theme/mm.rcss`, `assets/ui/main.rml`: `#win` no longer paints its own background and the fog elements are gone.
  In RmlUi 6 the z-index -1 fog inside the positioned `#win` was drawn right after `#win`'s background and before
  everything else (an atomic stacking range), which is exactly where the backdrop sits now: under the interface layer.
- `App::update` no longer reports "changed" just because the fog moves (`App::animating()` is only the Play-button pulse);
  the loop repaints while `App::fog_running()`.
- `FramePainter` (in `main.cpp`) is shared by the window, the snapshot driver's bench and `--bench`, and uses the cached
  interface texture on the software renderer too (SDL's surfaces blend premultiplied pixels).
- Software renderer only: the smoke is composed onto the colour once and one period of each fog layer is stretched once at
  the window size (rebuilt on resize), so a frame is one copy and two plain blends; and the fog moves at 5 frames a second
  there instead of 10. The software renderer is only used when no GPU renderer can be created (Direct3D 11/12/9, OpenGL).

Verified: 34 snapshots (library, explore, about, modal-options, setup, empty, error, collections at 1180x780 and 1920x1080,
the direct and the layered path, plus the software renderer direct and layered) are pixel-identical before and after.

## Open

- On the software renderer the moving fog still costs about 5 % (720p) to 11 % (1080p) of one core. Holding the fog still by default there
  (a machine with no GPU) would bring it to under 1 %; that is a product decision (the About switch would say why).

## Why the owner did not see the fog (2026-12-21, wave 3)

Checked on his PC (read only): Windows "Show animations" is on (`SPI_GETCLIENTAREAANIMATION` = 1) and the display scale is 150 %, so the fog was running and the kit
held `fog_a.png` / `fog_b.png`. Three things made it hard to notice: the panes were about 67 % opaque and covered almost the whole window, the clouds were faint (opacity
at most 38 % and 28 %), and they crossed the window in 150 s and 240 s (about 8 px a second at 1080p). Now: the clouds are stronger (55 % and 41 %) and cross in
70 s and 110 s, and the framed panes keep about 70 % opacity (modals are opaque). The About switch and the "Windows animations off" rule are unchanged.


## Wave 4 (fog more visible and faster)

The clouds got more opaque (maxima 205 and 160 of 255, were 140 and 104) and cross the window in 36 s and 56 s (were 70 s and 110 s). The animation is the same
texture slide, so the cost is the same.

Measured 2026-12-21 (`tools/bench_idle.py`, owner's PC, Direct3D 11, library screen, 30 s runs; the PC never got quiet enough (load 16-27 % from other programs) to finish the software-renderer rows, so those were not re-measured): 1280x720 all CPUs fog on 0.73 % / off 0.26 %; 1280x720 4 CPUs 0.94 % / 0.26 %; 1920x1080 all CPUs fog on 1.30 %; widgets drawn 12 times in 30 s (305-310 frames) as before. Before this wave: 0.94-0.99 % fog on. The change is within noise; the fog costs about 0.5-1 % of one core over fog off. The pause switch is now also in the footer ("Névoa: ligada / pausada"), and the Windows rule still wins.

## Fog with gaps (2026-12-23)

The owner still did not read it as fog: `fog_a` had only 2 % clear pixels and `fog_b` 6 %, so sliding them changed almost nothing on screen. Each layer is now separate
banks (about half the picture is clear air), the smoke under it is dimmer, and the layers cross the window in 30 s and 46 s. Kit version 7. Same two textures, same cost per frame.

## Wave 5: the darkening veil

`BackdropPainter` now draws one more full-window rectangle (black, alpha 175) over the colour, smoke and fog layers. It is inside the
same backdrop pass as the fog, so a fog frame is still the backdrop plus one blit of the cached interface; the widgets are not drawn again.
One filled rectangle is a fraction of the cost of one fog layer (no texture read); `desmm_bench_idle` keeps the 2 % limit.
