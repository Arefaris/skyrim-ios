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

Every figure is also broken down by **scenario phase**, which is the question the three
scenarios were built to answer. A hitch total for a run says a run hitched; a hitch total for
"first sight: the opening exchange, where every effect is new" against one for "a long stretch
of ordinary fighting, with nothing new in it" says *why*. Two things in the log make that
possible without any guessing:

  * the log names the script it opened, so the script -- with its comment markers -- can be
    read back from scripts/capture/ beside this file;
  * `waitsteady` prints the frame it was satisfied on, which is the offset between the script's
    own frame numbers and the engine's. Everything after it is shifted by that one constant.

A `[perf]` window carries no frame number, but it does carry how many intervals it covered, so
the running sum of those is the frame the window ended on. That is what puts a frame rate
against a phase rather than against a whole run.
"""
import os
import re
import sys

PERF = re.compile(r"^\[perf\] (.*)$")
SLOW = re.compile(r"^\[slow\] frame (\d+) (\d+) ms = (.*)$")
PROBE = re.compile(r"^\[probe\] f=(\d+)\s+(.*)$")
DUMP = re.compile(r"^\[metal\] dumped .*frame_(\d+)\.png")
SCRIPT = re.compile(r"^\[input\] script (\S+?):")
STEADY = re.compile(r"^\[input\] waitsteady \d+ frames at \d+ draws, frame (\d+)")
DRAWS = re.compile(r"^\[input\] waitdraws \d+ satisfied at frame (\d+)")
QUIT = re.compile(r"^\[input\] script quit at frame (\d+)")
KV = re.compile(r"(\w+)=(-?[\d.]+)")

HERE = os.path.dirname(os.path.abspath(__file__))


def median(xs):
    xs = sorted(xs)
    if not xs:
        return float("nan")
    n = len(xs)
    return xs[n // 2] if n % 2 else (xs[n // 2 - 1] + xs[n // 2]) / 2


def read_phases(name):
    """The scenario's phases, as (script_frame, text), from its own comment markers.

    mkcombat.py writes a `#` line and then a `# <text>` line before each stretch it means to be
    read as one thing, and the console commands it emits carry a `#   console: ...` line of the
    same shape. Only the first kind is a phase; the indented ones are detail inside it.
    """
    path = os.path.join(HERE, name)
    if not os.path.exists(path):
        return None
    phases, pending, end = [], None, None
    for line in open(path, errors="replace"):
        line = line.rstrip("\n")
        if line.startswith("#"):
            body = line[1:]
            if body.startswith("   ") or not body.strip():
                continue            # indented detail, or the blank separator
            pending = body.strip()
            continue
        m = re.match(r"^(\d+)\s", line)
        if m and pending is not None:
            phases.append((int(m.group(1)), pending))
            pending = None
        if m and line.split()[1:2] == ["quit"]:
            end = int(m.group(1))
    return (phases or None), end


def phase_at(phases, script_frame):
    found = None
    for frame, text in phases:
        if frame <= script_frame:
            found = text
        else:
            break
    return found


def read(path):
    perf, slow, dumps, world_frame = [], [], set(), None
    script, shift, quit_frame = None, None, None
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
        m = SCRIPT.match(line)
        if m:
            script = os.path.basename(m.group(1))
            continue
        m = STEADY.match(line) or DRAWS.match(line)
        if m and shift is None:
            # Both scenario preambles put their one wait at script frame 0, so the frame it was
            # satisfied on *is* the offset. A script with a later wait would need its own frame
            # read out of the script; none of the three has one, and this says so rather than
            # quietly being wrong about it.
            shift = int(m.group(1))
            continue
        m = QUIT.match(line)
        if m:
            quit_frame = int(m.group(1))
            continue
        m = DUMP.match(line)
        if m:
            dumps.add(int(m.group(1)))
            continue
        m = PROBE.match(line)
        if m and world_frame is None and " 0x12de6b4=1" in " " + m.group(2):
            world_frame = int(m.group(1))
    return {"perf": perf, "slow": slow, "dumps": dumps, "world": world_frame,
            "script": script, "shift": shift, "quit": quit_frame}


def with_frames(perf):
    """Attach a frame range to each [perf] window from the running sum of its intervals."""
    at = 0
    for p in perf:
        n = int(p.get("intervals", 0))
        p["first_frame"], p["last_frame"] = at, at + n
        at += n
    return perf


def report(path):
    log = read(path)
    perf, slow, dumps, world = log["perf"], log["slow"], log["dumps"], log["world"]
    print(f"\n=== {path} ===")
    if not perf:
        print("  no [perf] lines: the run produced nothing to measure")
        return
    with_frames(perf)
    phases, script_end = read_phases(log["script"]) if log["script"] else (None, None)
    shift = log["shift"]
    # The log names its script but cannot carry the script itself, so what is read back is
    # whatever sits in scripts/capture/ today -- which is not necessarily what produced this
    # log. The generator is edited often, and a phase breakdown against the wrong script is
    # worse than none: it is wrong in a way that reads as data. The quit frame is the check,
    # because it is the one number both the script and the log state independently.
    if phases and script_end is not None and shift is not None and log["quit"] is not None:
        if script_end + shift != log["quit"]:
            print(f"  !! {log['script']} on disk ends at script frame {script_end}"
                  f" (engine {script_end + shift}) but this log quit at {log['quit']}."
                  f" The script has changed since this run; phases are NOT shown.")
            phases, script_end = None, "stale"
    if log["script"]:
        print(f"  script {log['script']}"
              + (f", engine frame = script frame + {shift}" if shift is not None else
                 ", no wait line: frames cannot be mapped to phases")
              + (f", quit at {log['quit']}" if log["quit"] else ""))
    if phases is None and log["script"] and script_end != "stale":
        print(f"  (no phase markers found for {log['script']})")

    def phase_of(engine_frame):
        if phases is None or shift is None:
            return None
        return phase_at(phases, engine_frame - shift)

    # [perf] windows carry no frame number, so "after the world is up" is approximated by
    # dropping the windows whose draw-heavy steady state has not started: a window with a
    # sub-100 upload peak is the menu or a loading screen, not a scene.
    play = [p for p in perf if p.get("upload_peak_kib", 0) > 300]
    iv = [p["interval_ms"] for p in play]
    gpu = [p["gpu_ms"] for p in play if p.get("gpu_ms", -1) > 0]
    cpu = [p["main_cpu_ms"] for p in play]
    print(f"  gameplay windows {len(play)} of {len(perf)}"
          + (f", world up at frame {world}" if world else ""))
    if not iv:
        print("  no gameplay windows: the run never reached a drawn scene")
    else:
        print(f"  frame interval  median {median(iv):6.2f} ms  ({1000 / median(iv):.1f} fps)"
              f"   mean {sum(iv) / len(iv):6.2f} ms")
        print(f"  gpu             median {median(gpu):6.2f} ms" if gpu else "  gpu  n/a")
        print(f"  main cpu        median {median(cpu):6.2f} ms")
    last = perf[-1]
    # compile_ms_total is the *window's* figure -- it is printed as a delta against the previous
    # report -- while compile_bg_ms_total, the compile counts and every pipe_ counter are running
    # totals that are never reset. Taking the last window's value for the first of those was
    # wrong and read as "no compiling on the frame's thread" for a run that had plenty.
    print(f"  compiles on the frame's thread {sum(p.get('compile_ms_total', 0) for p in perf):.1f} ms"
          f" over {last.get('compiles', -1):.0f} of them"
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
        where = phase_of(s["frame"])
        print(f"    frame {s['frame']:<6} {s['ms']:>5} ms  {s['rest']}")
        if where:
            print(f"           in: {where}")
        for e in s["extra"]:
            print(f"           {e}")

    if phases is None or shift is None:
        return
    # By phase. This is the whole point of three scenarios that share a preamble: a number
    # against "every effect is new" next to the same number against "nothing new in it".
    print("\n  by phase:")
    for i, (frame, text) in enumerate(phases):
        lo = frame + shift
        hi = (phases[i + 1][0] + shift) if i + 1 < len(phases) else 10 ** 12
        wins = [p for p in play if lo <= p["last_frame"] < hi]
        hits = [s for s in real if lo <= s["frame"] < hi]
        if not wins and not hits:
            continue
        ivs = [p["interval_ms"] for p in wins]
        rate = (f"{median(ivs):6.2f} ms ({1000 / median(ivs):4.1f} fps)" if ivs
                else "        no window ")
        print(f"    f{lo:<6}-{min(hi, 10 ** 9) if hi < 10 ** 12 else '':<7} {rate}"
              f"  hitches {len(hits):>2}, {sum(s['ms'] for s in hits):>5} ms"
              f"   {text[:62]}")


for p in sys.argv[1:]:
    report(p)
