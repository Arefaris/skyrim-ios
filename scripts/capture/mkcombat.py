#!/usr/bin/env python3
"""Generate the three combat scenarios, so that they are comparable by construction.

    python3 scripts/capture/mkcombat.py            # writes combat1/2/3.script beside this file

The three differ only in what is cast and by whom. Everything else -- the save, the cell, the
weather, the time of day, the camera, god mode -- is set the same way by the same preamble, in
the same order, at the same frame numbers, so two runs can be subtracted from each other.

    combat1  open ground, six enemies, the player casting into them: the whole thing at once
    combat2  the player alone, standing still, casting eight spells from five schools twice
    combat3  five warlocks casting at the player, who casts nothing

Why each piece of the preamble is there:

    coc riverwood          A fixed outdoor cell. `coc` always lands at the same spot facing the
                           same way, so the camera and the visible geometry do not depend on
                           which save "Continue" happened to pick. It is also a cell load, which
                           flushes the asset cache -- that is what puts the first-sight costs
                           back on the clock for every run.
    tgm                    God mode: no magicka cost, so every cast actually fires whatever the
                           character's level, and the player survives scenario 3 long enough to
                           measure it.
    fw 81a                 SkyrimClear. Weather is otherwise random, and rain is worth several
                           milliseconds a frame on its own.
    set timescale to 0     Stops the sun, so the lighting at frame 9000 is the lighting at frame
                           3000 and the shadow maps do not drift between runs.

Note on reading the logs: the console pauses the game world while it is open, so the frames
spent typing a command are not gameplay. They are identifiable -- the menu counter at
0x01b3e428 steps up when the console opens and back down when it closes, and
FNV_MENU_PROBE logs every change -- so a frame-rate figure can be taken over the stretches
between them rather than over the whole run. That is what scripts/capture/combatstat.py does.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkconsole import emit

OUT = os.path.dirname(os.path.abspath(__file__))

# --- form IDs ----------------------------------------------------------------------------------
# Every one of these was read out of the user's own Skyrim.esm rather than remembered: the
# record's editor ID is in the comment. Base game only, so the index stays 00 whatever the DLC
# load order is.
SPELLS = [
    ("12fcd", "Flames",               "destruction / fire, a sustained stream"),
    ("1c789", "Fireball",             "destruction / fire, a projectile that explodes"),
    ("45f9c", "IceStorm",             "destruction / frost, a travelling area effect"),
    ("45f9d", "ChainLightning",       "destruction / shock, arcs between targets"),
    ("43324", "Candlelight",          "alteration, and a moving light source with it"),
    ("12fcc", "Healing",              "restoration, on the caster"),
    ("204c3", "ConjureFlameAtronach", "conjuration, summons a creature with its own effects"),
    ("4deeb", "Fury",                 "illusion, no projectile at all"),
]

WARLOCKS = [
    ("1091b3", "EncWarlockFire07HighElfM",  "firebolt, fireball, incinerate"),
    ("1091b4", "EncWarlockIce07HighElfM",   "ice spike, ice storm, icy spear"),
    ("1091b6", "EncWarlockStorm07HighElfM", "sparks, lightning bolt, thunderbolt"),
    ("1091b5", "EncWarlockNecro07HighElfM", "necromancy, and raises what the fight kills"),
    ("1091b2", "EncWarlockAtro07HighElfM",  "conjuration, so atronachs arrive mid-fight"),
]

BANDIT = ("c3ca6", "EncBandit04Melee1HKhajiitM", "closes to melee rather than casting")

LHAND, RHAND = 0, 1          # trig 0 is the left hand, trig 1 the right


class Script:
    """Accumulates lines and keeps one running frame cursor, so nothing has to be counted by
    hand. Frames do not have to be emitted in order -- the loader sorts them."""

    def __init__(self, title, purpose):
        self.lines = []
        for para in (title, purpose):
            for line in para.strip().split("\n"):
                self.lines.append("# " + line.strip() if line.strip() else "#")
        self.f = 0

    def mark(self, text):
        self.lines.append("#")
        self.lines.append("# " + text)

    def at(self, frame, line):
        self.lines.append(f"{frame} {line}")

    def wait(self, n):
        self.f += n

    def console(self, cmd, gap=40):
        """One console command: open, type, run, close. The game is paused throughout."""
        lines, self.f = emit(self.f, cmd)
        self.lines.append(f"#   console: {cmd}")
        self.lines.extend(lines)
        self.f += gap

    def cast(self, hand, hold, after):
        """Hold a trigger for `hold` frames, then leave `after` frames of ordinary play."""
        self.at(self.f, f"trig {hand} down")
        self.at(self.f + hold, f"trig {hand} up")
        self.f += hold + after

    def preamble(self):
        self.mark("Load the save. Without these two presses the game sits in its menu and")
        self.mark("nothing below means anything.")
        self.at(0, "waitsteady 60")
        self.at(1020, "pad 4096 down")
        self.at(1026, "pad 4096 up")
        self.at(1400, "pad 4096 down")
        self.at(1406, "pad 4096 up")
        # Where gameplay starts. The probe run put the world on screen at frame 2642 with 1066
        # draws in it, so 2800 is roughly 150 frames of margin; a console command typed before
        # the load finishes goes nowhere and takes the rest of the script with it, and later
        # costs nothing but a few seconds of standing still.
        self.f = 2800
        self.mark("Same ground, same sky, same hour, same rules, in all three scenarios.")
        self.console("coc riverwood", gap=700)      # a cell load follows
        self.console("tgm")
        self.console("fw 81a")
        self.console("set timescale to 0")

    def finish(self, path):
        self.at(self.f, "quit")
        with open(path, "w") as fh:
            fh.write("\n".join(self.lines) + "\n")
        print(f"{os.path.basename(path):16s} {len(self.lines):4d} lines, {self.f:6d} frames")


def combat1():
    s = Script(
        "combat1 -- open ground, enemies, and a fight with effects in both directions.",
        """
        Six enemies on open ground outside Riverwood: four melee bandits that close the
        distance and two fire warlocks that stand off and cast. The player has Flames in the
        left hand and Fireball in the right and uses both throughout. This is the scenario
        that holds everything at once -- outgoing spells, incoming spells, melee, deaths,
        physics -- and combat2 and combat3 take it apart.

        The camera never moves and the player never moves, so two runs of this script see the
        same geometry from the same place.
        """,
    )
    s.preamble()
    s.mark("Two spells, one in each hand, added and equipped before anything is spawned.")
    s.console("player.addspell 12fcd")           # Flames
    s.console("player.equipspell 12fcd left")
    s.console("player.addspell 1c789")           # Fireball
    s.console("player.equipspell 1c789 right")
    s.mark(f"The enemies. {BANDIT[1]} x4 closes to melee;")
    s.mark(f"{WARLOCKS[0][1]} x2 stands off and casts.")
    s.console(f"player.placeatme {BANDIT[0]} 4")
    s.console(f"player.placeatme {WARLOCKS[0][0]} 2")
    s.mark("First sight: the opening exchange, where every effect is new.")
    for _ in range(4):
        s.cast(LHAND, 70, 40)
        s.cast(RHAND, 20, 90)
    s.mark("Then a long stretch of ordinary fighting, with nothing new in it.")
    for _ in range(12):
        s.cast(LHAND, 60, 30)
        s.cast(RHAND, 20, 70)
    s.mark("And a quiet tail with no casting at all, to price the fight on its own.")
    s.wait(600)
    s.finish(os.path.join(OUT, "combat1.script"))


def combat2():
    s = Script(
        "combat2 -- the player alone, standing still, casting eight spells from five schools.",
        """
        No enemies and no movement: the only thing that changes between one stretch and the
        next is which spell is being cast. Eight spells, in pairs so that one console visit
        arms both hands, and then the same eight again in the same order -- the second pass is
        what separates the cost of seeing an effect for the first time from the cost of
        casting it when everything it needs is already in memory.

        What each spell is here for is in the comment beside it.
        """,
    )
    s.preamble()
    s.mark("All eight spells into the spellbook first, so the casting stretches that follow")
    s.mark("are not interrupted by a console visit any more than they have to be.")
    for fid, name, why in SPELLS:
        s.lines.append(f"#   {name}: {why}")
        s.console(f"player.addspell {fid}")

    def pass_over(label):
        s.mark(label)
        for i in range(0, len(SPELLS), 2):
            lf, ln, _ = SPELLS[i]
            rf, rn, _ = SPELLS[i + 1]
            s.mark(f"left {ln}, right {rn}")
            s.console(f"player.equipspell {lf} left")
            s.console(f"player.equipspell {rf} right")
            # Sustained spells want a long hold, projectiles a short one; 80 and 25 cover both
            # and are the same in both passes.
            s.cast(LHAND, 80, 60)
            s.cast(RHAND, 25, 60)
            s.cast(LHAND, 80, 60)
            s.cast(RHAND, 25, 120)

    pass_over("FIRST PASS: every one of these effects is being seen for the first time.")
    pass_over("SECOND PASS: the same eight spells, in the same order, now warm.")
    s.mark("A quiet tail: standing still, casting nothing, in the same place.")
    s.wait(600)
    s.finish(os.path.join(OUT, "combat2.script"))


def combat3():
    s = Script(
        "combat3 -- five warlocks casting at the player, who casts nothing.",
        """
        The mirror of combat2: the same ground and the same stationary camera, but every
        effect is incoming. One warlock of each school is spawned -- fire, ice, storm,
        necromancy, conjuration -- so the spells arriving are as varied as the ones combat2
        sends out, and the player has no spell equipped and never touches a trigger.

        tgm is what makes this measurable: five tier-seven warlocks kill a character in a few
        seconds, and a scenario that ends in a death screen measures a death screen.
        """,
    )
    s.preamble()
    s.mark("Nothing in the player's hands: no spell is added and no trigger is ever pressed,")
    s.mark("so every effect in this run arrived from somewhere else.")
    s.mark("One warlock of each school, spawned one after another.")
    for fid, name, why in WARLOCKS:
        s.lines.append(f"#   {name}: {why}")
        s.console(f"player.placeatme {fid} 1")
    s.mark("First sight: the opening volley, where every incoming effect is new.")
    s.wait(900)
    s.mark("Then a long stretch of being attacked, with nothing new in it.")
    s.wait(3600)
    s.mark("A quiet tail of the same length as the other two.")
    s.wait(600)
    s.finish(os.path.join(OUT, "combat3.script"))


if __name__ == "__main__":
    combat1()
    combat2()
    combat3()
