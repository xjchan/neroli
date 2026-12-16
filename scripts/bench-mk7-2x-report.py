#!/usr/bin/env python3
"""Summarise the logs written by scripts/bench-mk7-2x.sh."""
from __future__ import annotations

import re
import sys
from pathlib import Path

TRACE = re.compile(
    r"TRACE interval\s+mean=([0-9.]+) p50=([0-9.]+) p95=([0-9.]+) p99=([0-9.]+) max=([0-9.]+)")
THREAD = re.compile(
    r"TRACE cpu_thr\s+mean=([0-9.]+) p50=([0-9.]+) p95=([0-9.]+) p99=([0-9.]+) max=([0-9.]+)")
FRAMES = re.compile(r"TRACE frames=(\d+)")
HITCH = re.compile(r"HITCHSUM frames=(\d+)")
EMU = re.compile(r"emu (\d+) fps, vblank ([0-9.]+) \+[-0-9.]+ ms \(max ([0-9.]+)\): (.*)")
GPU_THREAD = re.compile(
    r"TRACE THREAD dt=([0-9.]+)s tid=\d+ comm=GpuDecoder cpu=([0-9.]+)ms")
GPU_WORK = re.compile(r"Host GPU,.*?([0-9.]+) ms a VBlank")
AUDIO_XRUNS = re.compile(r"AUDIO: .*?(\d+) xruns")


def resources(text: str) -> dict[str, object]:
    """CPU/wait figures the log already carries (2 s thread samples and clocks)."""
    gpu_ms = 0.0
    gpu_s = 0.0
    rss: list[int] = []
    cpu_t: list[int] = []
    gpu_t: list[int] = []
    gpu_work: list[float] = []
    xruns = None
    for line in text.splitlines():
        m = GPU_THREAD.search(line)
        if m:
            gpu_s += float(m.group(1))
            gpu_ms += float(m.group(2))
        if line.startswith("t="):
            m = re.search(r"rss=(\d+)", line)
            if m and int(m.group(1)) > 0:
                rss.append(int(m.group(1)))
            m = re.search(r"cpuT=(\d+)", line)
            if m:
                cpu_t.append(int(m.group(1)))
            m = re.search(r"gpuT=(\d+)", line)
            if m:
                gpu_t.append(int(m.group(1)))
        m = GPU_WORK.search(line)
        if m:
            gpu_work.append(float(m.group(1)))
        m = AUDIO_XRUNS.search(line)
        if m:
            xruns = int(m.group(1))
    return {
        "gpu_cpu": (gpu_ms / (gpu_s * 1000.0) * 100.0) if gpu_s else None,
        "rss_mean": (sum(rss) / len(rss) / 1024.0) if rss else None,
        "rss_max": (max(rss) / 1024.0) if rss else None,
        "cpu_t": (max(cpu_t) / 1000.0) if cpu_t else None,
        "gpu_t": (max(gpu_t) / 1000.0) if gpu_t else None,
        "gpu_work": (sum(gpu_work) / len(gpu_work)) if gpu_work else None,
        "xruns": xruns,
    }


def fmt(value: object, spec: str) -> str:
    return format(value, spec) if isinstance(value, (int, float)) else "-"


def categories(text: str) -> dict[str, float]:
    out: dict[str, float] = {}
    for part in text.split(", "):
        try:
            name, value = part.rsplit(" ", 1)
            out[name] = float(value)
        except ValueError:
            pass
    return out


def main(paths: list[str]) -> int:
    print("# MK7 baseline")
    print()
    print("| log | frames | p50 ms | p95 ms | p99 ms | max ms | main-thread CPU p95 |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    rows = []
    for path in paths:
        text = Path(path).read_text(errors="replace")
        t = TRACE.search(text)
        th = THREAD.search(text)
        f = FRAMES.search(text)
        if not t:
            print(f"| {Path(path).name} | - | - | - | - | - | - |  # no TRACE")
            continue
        print(f"| {Path(path).name} | {f.group(1) if f else '?'} | {t.group(2)} | {t.group(3)} | "
              f"{t.group(4)} | {t.group(5)} | {th.group(3) if th else '-'} |")
        rows.append((path, text, t))

    print()
    print("## Run resources (2 s samples; RSS from the clock sampler)")
    print()
    print("| log | GpuDecoder CPU % | RSS mean MiB | RSS max MiB | CPU temp max °C | "
          "GPU temp max °C | GPU work mean ms | Audio xruns |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for path, text, _ in rows:
        r = resources(text)
        print(f"| {Path(path).name} | {fmt(r['gpu_cpu'], '.1f')} | "
              f"{fmt(r['rss_mean'], '.0f')} | {fmt(r['rss_max'], '.0f')} | "
              f"{fmt(r['cpu_t'], '.1f')} | {fmt(r['gpu_t'], '.1f')} | "
              f"{fmt(r['gpu_work'], '.2f')} | {fmt(r['xruns'], '.0f')} |")

    print()
    print("## Steady HITCHSUM windows (last 6 per run)")
    print()
    for path, text, _ in rows:
        windows = []
        frame = None
        for line in text.splitlines():
            m = HITCH.match(line)
            if m:
                frame = int(m.group(1))
                continue
            m = EMU.match(line)
            if m and frame is not None:
                windows.append((frame, int(m.group(1)), float(m.group(2)), categories(m.group(4))))
                frame = None
        print(f"### {Path(path).name}")
        print()
        print("| frame | fps | vblank | " + " | ".join(
            ["cpu", "pica decode", "draw setup", "draw rules", "draw state",
             "vertex shade", "raster submit", "gsp hle", "gpu emu", "compose", "readback",
             "sum", "delta"]))
        print("|---:|---:|---:|" + "---:|" * 13)
        for frame, fps, vblank, cats in windows[-6:]:
            vals = [cats.get(name, 0.0) for name in
                    ("cpu", "pica decode", "draw setup", "draw rules", "draw state",
                     "vertex shade", "raster submit", "gsp hle", "gpu emu", "compose",
                     "readback")]
            total = sum(cats.values())
            print(f"| {frame} | {fps} | {vblank:.1f} | " +
                  " | ".join(f"{v:.1f}" for v in vals) +
                  f" | {total:.1f} | {vblank - total:+.1f} |")
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
