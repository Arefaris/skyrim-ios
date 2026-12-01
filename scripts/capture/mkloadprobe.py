#!/usr/bin/env python3
"""Generate loadprobe.script: the short run, for the questions that do not need a long one.

    python3 scripts/capture/mkloadprobe.py

combat3 takes seven minutes and answers questions about twelve kinds of enemy. The two
questions in front of us do not need twelve of anything:

  * where a loading frame's milliseconds go -- and the save load and the cell load are both
    inside the preamble, which every scenario pays anyway;
  * what Sleep(0) costs, which is a property of the whole process and shows up in any run.

So this is the preamble, two enemies rather than twelve so that there is at least one
first-sight event to look at, and then it stops. Just over two minutes against seven.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcombat import Script, ENEMIES, SPAWN_GAP

OUT = os.path.dirname(os.path.abspath(__file__))


def main():
    s = Script(
        "loadprobe -- the save load, the cell load, and two first sights. Nothing else.",
        """
        The short run. Everything here is already in every scenario's preamble except the two
        spawns at the end, which are there so the log holds at least one first-sight frame
        beside the two loading frames.
        """,
    )
    s.preamble()
    s.mark("Two kinds only, each with its own gap, so one first attack is isolated.")
    for fid, name, why in ENEMIES[:2]:
        s.mark(f"{name} -- {why}")
        s.console(f"player.placeatme {fid} 1")
        s.wait(SPAWN_GAP)
    s.anchor()
    s.wait(120)
    s.finish(os.path.join(OUT, "loadprobe.script"))


if __name__ == "__main__":
    main()
