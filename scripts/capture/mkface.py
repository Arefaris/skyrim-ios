#!/usr/bin/env python3
"""Generate face.script: load the save with the black face and put the player's head on screen.

    python3 scripts/capture/mkface.py

Item 14 of docs/WORK-PLAN.md. The player's own face is composited at run time and an NPC's is a
DDS out of the BSA, so the question is what the player's head looks like on the Mac. The head is
not visible in first person; `showracemenu` is the cheap way to see it large, and it is what
mkracename.py already drives. This script stops short of that one's Done / name box -- it only
loads, opens the race menu, and dumps frames on a schedule, so the diagnostics (FNV_RT_DIAG and
friends) cover both the load and the menu's own re-composite.

    FNV_RT_DIAG=1 scripts/capture.sh face

Which save "Continue" loads is whichever the game ranks newest in the Saves folder, and two saves
copied in the same second tie. The first dump is therefore taken in the world and the log's
[load] / file lines say which one it was; do not assume.

The frame numbers are from the racename run, whose margins are about 150 frames.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcombat import Script

OUT = os.path.dirname(os.path.abspath(__file__))


def turnaround():
    """face3p.script: the same load, then third person and a slow walk of the camera round the
    player, so the head is seen in play at the size it has in play, not the race menu's."""
    s = Script(
        "face3p -- load a save, third person, orbit the camera round the player. See mkface.py.",
        """
        The race menu shows the head at full size; this is the head at the size the game draws it
        while playing. A face that is right large and wrong small (or the reverse) is a different
        bug from one that is wrong at every size, so both are looked at.
        """,
    )
    s.mark("Load the save.")
    s.at(0, "waitsteady 60")
    s.at(1020, "pad 4096 down")
    s.at(1026, "pad 4096 up")
    s.at(1400, "pad 4096 down")
    s.at(1406, "pad 4096 up")
    s.f = 2580
    s.at(s.f, "dump")
    s.mark("Pressing the right stick (0x80) toggles the point of view; the camera then sits behind the")
    s.mark("player. The F key did nothing here: Skyrim ignores gameplay keys while bGamepadEnable is set.")
    s.at(s.f + 20, "pad 128 down")
    s.at(s.f + 26, "pad 128 up")
    s.f += 200
    s.at(s.f, "dump")
    s.mark("The right stick sweeps the camera round; a dump every 45 frames shows the front of the head.")
    s.at(s.f, "look 70 0")
    for _ in range(10):
        s.f += 45
        s.at(s.f, "dump")
    s.at(s.f + 1, "look 0 0")
    s.wait(60)
    s.finish(os.path.join(OUT, "face3p.script"))


def main():
    s = Script(
        "face -- load a save and look at the player's head in the race menu. See mkface.py.",
        """
        Nothing here changes the character: the race menu is opened and then left on screen.
        The script quits without pressing Done, so no name is written and nothing is saved.
        """,
    )
    s.mark("Load the save. Without these two presses the game sits in its menu.")
    s.at(0, "waitsteady 60")
    s.at(1020, "pad 4096 down")
    s.at(1026, "pad 4096 up")
    s.at(1400, "pad 4096 down")
    s.at(1406, "pad 4096 up")
    s.f = 2580
    s.mark("The world, before anything is opened. If this is not the world the load was late.")
    s.at(s.f, "dump")
    s.f += 20
    s.mark("The race menu: the head fills the screen. Three looks, a few seconds apart, so a")
    s.mark("composite that lands late is told from one that never lands.")
    s.console("showracemenu", gap=300)
    s.at(s.f, "dump")
    s.wait(200)
    s.at(s.f, "dump")
    s.wait(400)
    s.at(s.f, "dump")
    s.wait(100)
    s.finish(os.path.join(OUT, "face.script"))


if __name__ == "__main__":
    main()
    turnaround()
