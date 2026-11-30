#!/usr/bin/env python3
"""Read one combat-scenario log and say what the frame rate and the hitches were.

    python3 scripts/capture/combatstat.py run1.log [run2.log ...]

Two things in a scenario log are not ordinary gameplay and are kept out of the frame-rate
figures rather than quietly averaged into them:

  * the frames before the world is up -- the main menu and the save load;
  * the frames a `dump` verb produced, which cost 300-460 ms each on the device because the
    screenshot path commits a command buffer and waits for it. Scenario runs have no dumps;
    this is here so that a probe log can be read with the same tool and not be misleading.

Hitches are reported whole: every `[slow]` frame the run printed, with the part of the line
that says where the time went. Nothing is summarised away, because the summary is what hid
the shader compiles for a month.
"""
import re
import sys

PERF = re.compile(r"^\[perf\] (.*)$")
SLOW = re.compile(r"^\[slow\] frame (\d+) (\d+) ms = (.*)$")
PROBE = re.compile(r"^\[probe\] f=(\d+)\s+(.*)$")
DUMP = re.compile(r"^\[metal\] dumped .*frame_(\d+)\.png")
KV = re.compile(r"(\w+)=(-?[\d.]+)")


def median(xs):
    xs = sorted(xs)
    if not xs:
        return float("nan")
    n = len(xs)
    return xs[n // 2] if n % 2 else (xs[n // 2 - 1] + xs[n // 2]) / 2


def read(path):
    perf, slow, dumps, world_frame = [], [], set(), None
    pending = None
    for line in open(path, errors="replace"):
        line = line.rstrip("\n")
        m = PERF.match(line)
        if m:
            perf.append({k: float(v) for k, v in KV.findall(m.group(1))})
            continue
        m = SLOW.match(line)
        if m:
            pending = {"frame": int(m.group(1)), "ms": int(m.group(2)),
                       "rest": m.group(3), "extra": []}
            slow.append(pending)
            continue
        if line.startswith("[slow]   ") and pending is not None:
            pending["extra"].append(line[len("[slow]   "):])
            continue
        m = DUMP.match(line)
        if m:
            dumps.add(int(m.group(1)))
            continue
        m = PROBE.match(line)
        if m and world_frame is None and " 0x12de6b4=1" in " " + m.group(2):
            world_frame = int(m.group(1))
    return perf, slow, dumps, world_frame


def report(path):
    perf, slow, dumps, world = read(path)
    print(f"\n=== {path} ===")
    if not perf:
        print("  no [perf] lines: the run produced nothing to measure")
        return
    # [perf] windows carry no frame number, so "after the world is up" is approximated by
    # dropping the windows whose draw-heavy steady state has not started: a window with a
    # sub-100 upload peak is the menu or a loading screen, not a scene.
    play = [p for p in perf if p.get("upload_peak_kib", 0) > 300]
    iv = [p["interval_ms"] for p in play]
    gpu = [p["gpu_ms"] for p in play if p.get("gpu_ms", -1) > 0]
    cpu = [p["main_cpu_ms"] for p in play]
    print(f"  gameplay windows {len(play)} of {len(perf)}"
          + (f", world up at frame {world}" if world else ""))
    print(f"  frame interval  median {median(iv):6.2f} ms  ({1000 / median(iv):.1f} fps)"
          f"   mean {sum(iv) / len(iv):6.2f} ms")
    print(f"  gpu             median {median(gpu):6.2f} ms" if gpu else "  gpu  n/a")
    print(f"  main cpu        median {median(cpu):6.2f} ms")
    last = perf[-1]
    print(f"  compiles on the frame's thread {last.get('compile_ms_total', -1):.1f} ms"
          f", elsewhere {last.get('compile_bg_ms_total', -1):.0f} ms"
          f", pipe_waits {last.get('pipe_waits', -1):.0f}"
          f", skipped_draws {last.get('skipped_draws', -1):.0f}")
    print(f"  peak footprint  {max(p.get('footprint_mib', 0) for p in perf):.0f} MiB"
          f"   thermal {max(p.get('thermal', 0) for p in perf):.0f}")

    real = [s for s in slow if s["frame"] not in dumps]
    shot = [s for s in slow if s["frame"] in dumps]
    tot = sum(s["ms"] for s in real)
    print(f"\n  hitches: {len(real)} frames, together {tot} ms"
          + (f"   (+{len(shot)} screenshot frames ignored)" if shot else ""))
    for s in sorted(real, key=lambda s: -s["ms"]):
        print(f"    frame {s['frame']:<6} {s['ms']:>5} ms  {s['rest']}")
        for e in s["extra"]:
            print(f"           {e}")


for p in sys.argv[1:]:
    report(p)
