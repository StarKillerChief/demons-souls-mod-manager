#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Idle cost of the window (the animated fog above all): runs `desmm-ui.exe --bench` over a matrix and prints a table.

    python tools/bench_idle.py [--exe PATH] [--seconds 30] [--out DIR] [--quick] [--json FILE]

Every run uses fixture data and a hidden window that is never shown; nothing is captured from the screen and nothing is
written outside --out (the kit pictures the snapshot driver makes). Each run is at most 60 seconds. The matrix is fog on /
off x 1280x720 / 1920x1080 x all CPUs / 4 logical CPUs (affinity 0xF, the weak-PC case) x Direct3D 11 / software.
--quick runs only fog on vs off at 1280x720 on 4 CPUs (the CTest).

Before the first run the PC must be idle: no compiler, no Soulbrandt, no other desmm-ui. A busy PC is waited for (up to
3 minutes) and then refused. Only the processes this script starts are ever stopped.

GPU: the Windows counter "GPU Engine(pid_N_*engtype_3D)\\Utilization Percentage" is sampled once a second while the
bench runs (typeperf); the column is the average 3D-engine use of this process, in percent of the GPU.
"""
import argparse
import csv
import ctypes
import io
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_EXE = r"C:\BoletariaWork\build\desmm\Release\desmm-ui.exe"
BUSY = ("cl.exe", "link.exe", "ninja.exe", "msbuild.exe", "soulbrandt.exe", "desmm-ui.exe", "rpcs3.exe", "desmm_tests.exe")
NO_WINDOW = 0x08000000  # CREATE_NO_WINDOW: no console window either


def running_images():
    out = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True, stdin=subprocess.DEVNULL,
                         creationflags=NO_WINDOW).stdout
    return [row[0].lower() for row in csv.reader(io.StringIO(out)) if row]


def cpu_load():
    """Whole-machine CPU load over about one second (GetSystemTimes), in percent."""
    k32 = ctypes.windll.kernel32

    def times():
        i, k, u = (ctypes.c_ulonglong(), ctypes.c_ulonglong(), ctypes.c_ulonglong())
        k32.GetSystemTimes(ctypes.byref(i), ctypes.byref(k), ctypes.byref(u))
        return i.value, k.value + u.value

    i0, t0 = times()
    time.sleep(1.0)
    i1, t1 = times()
    total = t1 - t0
    return 0.0 if total <= 0 else 100.0 * (1.0 - (i1 - i0) / total)


def wait_idle(max_wait=180):
    start = time.time()
    while True:
        busy = [p for p in running_images() if p in BUSY]
        load = cpu_load()
        if not busy and load < 15.0:
            return load
        if time.time() - start > max_wait:
            raise SystemExit(f"the PC is busy ({', '.join(busy) or 'load %.0f%%' % load}); not measuring")
        print(f"  waiting: busy={busy} load={load:.0f}%", flush=True)
        time.sleep(10)


def set_affinity(pid, mask):
    k32 = ctypes.windll.kernel32
    PROCESS_SET_INFORMATION, PROCESS_QUERY_INFORMATION = 0x0200, 0x0400
    h = k32.OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, False, pid)
    if not h:
        return False
    ok = bool(k32.SetProcessAffinityMask(h, ctypes.c_size_t(mask)))
    k32.CloseHandle(h)
    return ok


def gpu_sampler(pid, samples):
    path = rf"\GPU Engine(pid_{pid}_*engtype_3D)\Utilization Percentage"
    return subprocess.Popen(["typeperf", path, "-si", "1", "-sc", str(samples)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                            stdin=subprocess.DEVNULL, text=True, creationflags=NO_WINDOW)


def gpu_average(proc):
    try:
        out, _ = proc.communicate(timeout=30)
    except subprocess.TimeoutExpired:
        proc.kill()
        return None
    vals = []
    for row in csv.reader(io.StringIO(out)):
        if len(row) < 2 or row[0].startswith("(PDH") or "\\" in row[1]:
            continue
        try:
            vals.append(sum(float(x) for x in row[1:] if x.strip()))
        except ValueError:
            pass
    return sum(vals) / len(vals) if vals else None


def run_one(exe, out_dir, seconds, size, fog, mask, renderer, screen):
    args = [exe, "--snapshot", os.path.join(out_dir, "bench.png"), "--bench", str(seconds), "--size", size, "--fog", fog,
            "--kit", "fallback", "--screen", screen]
    if renderer == "software":
        args += ["--renderer", "software"]
    proc = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL, text=True,
                            creationflags=NO_WINDOW)
    try:
        if mask and not set_affinity(proc.pid, mask):
            proc.kill()
            raise SystemExit("cannot set the CPU affinity")
        time.sleep(2.0)   # setup; the bench measures only its own loop
        gp = gpu_sampler(proc.pid, max(1, int(seconds) - 3)) if renderer != "software" else None
        out, err = proc.communicate(timeout=seconds + 60)
    except BaseException:
        proc.kill()   # only the process this script started
        raise
    gpu = gpu_average(gp) if gp else None
    if proc.returncode != 0:
        raise SystemExit(f"bench failed (rc {proc.returncode}): {err.strip()[-400:]}")
    line = [l for l in out.splitlines() if l.startswith("{")]
    if not line:
        raise SystemExit(f"no JSON from the bench: {out[-400:]} {err[-400:]}")
    r = json.loads(line[-1])
    r["gpu_3d_pct"] = gpu
    r["fog"] = fog
    r["cpus"] = "4 (0xF)" if mask else "all"
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=DEFAULT_EXE)
    ap.add_argument("--seconds", type=float, default=30)
    ap.add_argument("--out", default=None, help="folder for the kit pictures (default: a temporary folder)")
    ap.add_argument("--quick", action="store_true")
    ap.add_argument("--json", default=None)
    ap.add_argument("--screen", default="library")
    ap.add_argument("--max-fog-pct", type=float, default=None,
                    help="fail if fog-on costs more than this many percent of one core above fog-off (4 CPUs, 1280x720)")
    a = ap.parse_args()
    seconds = min(a.seconds, 55.0)
    out_dir = a.out or tempfile.mkdtemp(prefix="desmm-bench-")
    os.makedirs(out_dir, exist_ok=True)
    if a.quick:
        matrix = [(s, f, m, r) for s in ("1280x720",) for m in (0xF,) for r in ("gpu",) for f in ("on", "off")]
    else:
        matrix = [(s, f, m, r) for r in ("gpu", "software") for s in ("1280x720", "1920x1080") for m in (0, 0xF) for f in ("on", "off")]
    load = wait_idle()
    print(f"PC idle (load {load:.0f}%), {len(matrix)} runs of {seconds:.0f} s, screen {a.screen}", flush=True)
    results = []
    for size, fog, mask, rend in matrix:
        wait_idle()
        r = run_one(a.exe, out_dir, seconds, size, fog, mask, rend, a.screen)
        results.append(r)
        gpu = "-" if r["gpu_3d_pct"] is None else f"{r['gpu_3d_pct']:.2f}"
        print(f"{r['renderer']:<11} {size:<10} fog {fog:<3} cpus {r['cpus']:<8} cpu {r['cpu_pct_one_core']:6.2f}% of a core"
              f" ({r['cpu_pct_allowed_cpus']:.2f}% of allowed) frames {r['frames']:4d} ui {r['ui_renders']:4d} wakes {r['wakeups']:4d}"
              f" paint {r['paint_ms_avg']:.2f} ms gpu3d {gpu}% ws {r['peak_working_set_mb']:.0f} MB", flush=True)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(results, f, indent=1)
    if a.max_fog_pct is not None:
        on = [r for r in results if r["fog"] == "on" and r["size"] == "1280x720" and r["cpus"] != "all" and r["renderer"] != "software"]
        off = [r for r in results if r["fog"] == "off" and r["size"] == "1280x720" and r["cpus"] != "all" and r["renderer"] != "software"]
        if on and off:
            extra = on[0]["cpu_pct_one_core"] - off[0]["cpu_pct_one_core"]
            print(f"fog costs {extra:.2f}% of one core (limit {a.max_fog_pct}%)")
            if extra > a.max_fog_pct:
                return 1
            # the deterministic part: a fog frame must not draw the widgets again (it did when the fog was an RmlUi animation)
            if not on[0]["fog_running"] or on[0]["frames"] < seconds * 5:
                print("fog on: the fog did not move (expected about 10 frames a second)")
                return 1
            # (the "is the game running" poll still redraws them every 2.5 s: about 1 frame in 25)
            if on[0]["ui_renders"] * 4 > on[0]["frames"]:
                print(f"fog on: the interface was drawn {on[0]['ui_renders']} times in {on[0]['frames']} frames (fog frames must reuse it)")
                return 1
            if off[0]["frames"] > 3:
                print("fog off: the window drew more than the first frames while idle")
                return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
