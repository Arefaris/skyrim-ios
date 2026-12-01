#!/usr/bin/env python3
"""Generate effectprobe.script: nothing but first sights, as many as fit in two and a half minutes.

    python3 scripts/capture/mkeffectprobe.py

The lag worth chasing is the one that lands the first time an effect appears. Everything else
in a scenario -- the save load, the cell load, a second pass over the same content -- is time
this probe does not spend. What is left is the preamble, which is unavoidable because the game
has to be in a cell before anything can appear, and then one new thing after another until the
clock runs out.

The gap after each is shorter than a full scenario's (240 frames against 380): long enough that
one hitch belongs to one effect at 35 fps, short enough to fit ten of them into a run.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcombat import Script, ENEMIES, SPELLS, LHAND, HOLD

OUT = os.path.dirname(os.path.abspath(__file__))
GAP = 200


def main():
    s = Script(
        "effectprobe -- ten things the process has never seen, one after another.",
        """
        Three spells out of the player's hands and three kinds of enemy arriving, each new to
        the process, each with a gap of its own. No second pass: this run is not a comparison,
        it is a supply of first-sight frames to read the frame report on.
        """,
    )
    s.preamble()

    first = SPELLS[0]
    s.free_the_hands(first[0], first[1])

    s.mark("Three spells, each cast once, each the first time this process has produced it.")
    for fid, name, why in SPELLS[:3]:
        s.mark(f"{name} -- {why}")
        s.console(f"player.equipspell {fid} left")
        s.wait(110)
        s.cast(LHAND, HOLD, GAP)

    s.mark("Three kinds of enemy, each arriving for the first time.")
    for fid, name, why in ENEMIES[:3]:
        s.mark(f"{name} -- {why}")
        s.console(f"player.placeatme {fid} 1")
        s.wait(GAP)

    s.anchor()
    s.wait(120)
    s.finish(os.path.join(OUT, "effectprobe.script"))


if __name__ == "__main__":
    main()
