#!/usr/bin/env python3
"""Generate the three combat scenarios, so that they are comparable by construction.

    python3 scripts/capture/mkcombat.py            # writes combat1/2/3.script beside this file

The three differ only in what is cast and by whom. Everything else -- the save, the cell, the
weather, the time of day, the camera -- is set the same way by the same preamble, in the same
order, at the same frame numbers, so two runs can be subtracted from each other.

    combat1  open ground, varied enemies, the player casting into them: everything at once
    combat2  the player alone, standing still, twenty distinct effects, then the same twenty
    combat3  a dozen different kinds of enemy casting at the player, who casts nothing

## What these are instruments for, and the one way they can lie

The hitch being chased is the cost of an effect the process has **never seen before**. That
makes *variety* the measurement and repetition worthless: twenty different spells cast once
each is twenty data points, and one spell cast twenty times is one. An earlier version of these
scenarios had it backwards -- it spammed two spells and called the result a combat profile.

So each scenario is built in two halves with identical content and identical timing:

    pass 1   every effect in it is being seen for the first time in this process
    pass 2   the same effects, the same order, the same gaps, now warm

That contrast is the experiment, and it is falsifiable, which is the point. If first sight is
what costs, pass 1 should hitch about once per distinct effect and pass 2 should be quiet. If
pass 2 hitches just as much, the first-sight explanation is dead and the cause is somewhere
else entirely. Either outcome is a result; only a scenario that cannot tell them apart is a
waste of a run.

Each effect is also given a quiet gap of its own, because a hitch has to be attributable to one
effect to be evidence about that effect.

## Two silent failures this file is shaped around

**The player begins with a two-handed weapon drawn.** A two-hander occupies both hands, so
`player.equipspell <id> left` has nowhere to put the spell and does nothing visible; a
screenshot taken a hundred frames after that command showed the weapon still in hand and no
magic anywhere. Nothing in the log says so -- the console answers into a window no script can
read. Every scenario that casts therefore begins by equipping a spell into **both** hands,
which is what displaces the weapon, and only then switches hands one at a time.

`player.unequipall` would be the blunter way to do it and is deliberately not used: it strips
the character's armour as well, and `coc` is a cell change, which is the sort of event Skyrim
writes an autosave on. Nothing here should be able to leave the player's own character naked.

**A spell cast too soon after it is equipped is the previous spell.** The equip is not
instantaneous, so there is a settle gap between the command and the trigger.

Every form ID below was read out of the player's own Skyrim.esm with
`scripts/capture/esmids.py`, and every console command was checked for its real parameter list
against the command table inside TESV.exe with `scripts/capture/cmdinfo.py`. Neither was
remembered, because a wrong ID and a wrong arity both fail the same silent way.

Note on reading the logs: the console pauses the game world while it is open, so the frames
spent typing a command are not gameplay. They are identifiable -- the menu counter at
0x01b3e428 steps up when the console opens and back down when it closes, and FNV_MENU_PROBE
logs every change -- and `scripts/capture/combatstat.py` maps every frame back to the phase of
the script it belongs to.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkconsole import emit

OUT = os.path.dirname(os.path.abspath(__file__))

# --- timing ------------------------------------------------------------------------------------
SETTLE = 110     # frames between `equipspell` and the trigger, so the cast is the new spell.
                 # This is what spellswitch.script photographed as sufficient: with both hands
                 # freed first, a swap had landed and the palms had changed colour well inside
                 # it. Shorter was never tested and the failure it would cause is silent.
HOLD = 70        # how long the trigger is held: long enough for a stream, over-long for a bolt
GAP = 100        # quiet frames after each effect, so a hitch belongs to one effect
SPAWN_GAP = 380  # quiet frames after each enemy arrives, so its first attack is isolated
SHOUT_GAP = 900  # a shout has a cooldown of its own; this is what clears it without a console
                 # command that would change the character permanently (see ShoutRecoveryMult
                 # in the notes -- `forceav` persists into a save, and these runs must not).

# --- what gets cast ----------------------------------------------------------------------------
# Fifteen spells chosen to be as unlike one another as the game allows: three elements of
# destruction at three different shapes (a sustained stream, a travelling projectile, an area),
# and then one or two from each of the other four schools, including the two that bring a whole
# creature's worth of new art with them.
SPELLS = [
    ("12fcd",  "Flames",               "destruction / fire, a sustained stream"),
    ("1c789",  "Fireball",             "destruction / fire, a projectile that explodes"),
    ("10f7ed", "Incinerate",           "destruction / fire, the heavy one"),
    ("2b96b",  "Frostbite",            "destruction / frost, a sustained stream"),
    ("45f9c",  "IceStorm",             "destruction / frost, a travelling area effect"),
    ("10f7ec", "IcySpear",             "destruction / frost, the heavy one"),
    ("2dd2a",  "Sparks",               "destruction / shock, a sustained stream"),
    ("45f9d",  "ChainLightning",       "destruction / shock, arcs between targets"),
    ("10f7ee", "Thunderbolt",          "destruction / shock, the heavy one"),
    ("12fcc",  "Healing",              "restoration, on the caster"),
    ("5dd5d",  "TurnUndead",           "restoration, an expanding ward"),
    ("43324",  "Candlelight",          "alteration, and a moving light source with it"),
    ("5ad5f",  "Paralyze",             "alteration, and a ragdoll with it"),
    ("4deeb",  "Fury",                 "illusion, no projectile at all"),
    ("204c3",  "ConjureFlameAtronach", "conjuration, a summoned creature and its own effects"),
]

# Two shouts rather than six, and spaced by SHOUT_GAP, because the shout cooldown is real and a
# shout on cooldown fires nothing at all -- another silent nothing. Incoming shouts are covered
# far more cheaply in combat3, where the draugr bosses use their own.
SHOUTS = [
    ("13e07", "UnrelentingForceShout", "the air itself, and everything loose in the scene"),
    ("3f9ea", "FireBreathShout",       "a cone of fire, nothing like the hand spells"),
]

# --- who attacks -------------------------------------------------------------------------------
# A dozen kinds, picked for how little they share: different skeletons, different animations,
# different attack art. A second warlock of the same school would cost nothing new, which is
# the whole reason the old scenario's five identical warlocks measured one effect.
ENEMIES = [
    ("c3ca6",  "EncBandit04Melee1HKhajiitM", "closes to melee; no magic at all"),
    ("1091b3", "EncWarlockFire07HighElfM",   "firebolt, fireball, incinerate"),
    ("1091b4", "EncWarlockIce07HighElfM",    "ice spike, ice storm, icy spear"),
    ("1091b6", "EncWarlockStorm07HighElfM",  "sparks, lightning bolt, thunderbolt"),
    ("1091b5", "EncWarlockNecro07HighElfM",  "necromancy, and raises what the fight kills"),
    ("23ab0",  "EncHagraven",                "fire magic, and a model shared with nothing else"),
    ("23ab9",  "EncSpriggan",                "nature effects and a swarm of its own"),
    ("23aa6",  "EncAtronachFlame",           "a fire elemental: lit from inside"),
    ("23aa7",  "EncAtronachFrost",           "a frost elemental, and a heavy melee"),
    ("23aa8",  "EncAtronachStorm",           "a shock elemental, and a ranged attack"),
    ("ddd5d",  "EncDraugr05Boss1H",          "a deathlord: uses shouts, which nothing else here does"),
    ("23a8f",  "EncChaurusReaper",           "spits poison; a different projectile again"),
]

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

    def anchor(self):
        """Put a do-nothing line at the cursor so a phase marker has a frame to attach to.

        combatstat.py reads a phase as "the comment that precedes the next numbered line", so a
        marker followed only by `wait` -- which emits nothing -- silently merges into the phase
        before it. That is how combat3's entire warm half came to be reported as part of the
        last creature's arrival. `look 0 0` sets the look stick to the value it already has.
        """
        self.at(self.f, "look 0 0")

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
        # coc riverwood        A fixed outdoor cell. `coc` always lands at the same spot facing
        #                      the same way, so the camera and the visible geometry do not
        #                      depend on which save "Continue" happened to pick. It is also a
        #                      cell load, which flushes the asset cache -- that is what puts the
        #                      first-sight costs back on the clock for every run.
        # tgm                  God mode: no magicka cost, so every cast fires whatever the
        #                      character's level, and the player survives combat3 long enough
        #                      to measure it.
        # fw 81a               SkyrimClear. Weather is otherwise random, and rain is worth
        #                      several milliseconds a frame on its own.
        # set timescale to 0   Stops the sun, so the lighting at frame 9000 is the lighting at
        #                      frame 3000 and the shadow maps do not drift between runs.
        self.console("coc riverwood", gap=700)      # a cell load follows
        self.console("tgm")
        self.console("fw 81a")
        self.console("set timescale to 0")

    def free_the_hands(self, fid, name):
        """Displace the two-handed weapon the save starts with.

        This is the step whose absence made the earlier scenarios measure nothing: with a
        two-hander drawn, a one-hand `equipspell` has nowhere to go. Equipping the same spell
        into both hands is what empties them, and from here a single-hand swap has somewhere
        to land.
        """
        self.mark("Displace the two-handed weapon the save has drawn, by filling both hands.")
        self.mark("Until this happens, every equipspell below would quietly do nothing.")
        self.console(f"player.equipspell {fid} left")
        self.console(f"player.equipspell {fid} right")
        self.wait(SETTLE)

    def spell_pass(self, label, spells):
        """One pass over the spells: equip, settle, cast, leave a gap. Identical every time."""
        self.mark(label)
        for fid, name, why in spells:
            self.mark(f"{name} -- {why}")
            self.console(f"player.equipspell {fid} left")
            self.wait(SETTLE)
            self.cast(LHAND, HOLD, GAP)

    def shout_pass(self, label, shouts, grant):
        self.mark(label)
        for fid, name, why in shouts:
            self.mark(f"{name} -- {why}")
            if grant:
                self.console(f"player.addshout {fid}")
            self.console(f"player.equipshout {fid}")
            self.wait(SETTLE)
            self.at(self.f, "pad 512 down")          # 0x0200 is the shout button
            self.at(self.f + 20, "pad 512 up")
            self.f += 20
            # A shout on cooldown fires nothing, and nothing is exactly what a silent failure
            # looks like. The gap is the cooldown.
            self.wait(SHOUT_GAP)

    def finish(self, path):
        self.at(self.f, "quit")
        with open(path, "w") as fh:
            fh.write("\n".join(self.lines) + "\n")
        print(f"{os.path.basename(path):16s} {len(self.lines):4d} lines, {self.f:6d} frames")


def combat1():
    s = Script(
        "combat1 -- open ground, varied enemies, and a fight with effects in both directions.",
        """
        Everything at once: eight kinds of enemy, arriving one at a time so that each one's
        first appearance is isolated, and the player casting eight different spells into them.
        Outgoing magic, incoming magic, melee, deaths, physics and ragdolls together. combat2
        and combat3 take the two directions apart; this is the one that holds them together.

        The camera never moves and the player never moves, so two runs see the same geometry
        from the same place.
        """,
    )
    s.preamble()
    spells = SPELLS[:8]
    s.mark("Every spell into the spellbook first, so the casting is not interrupted later.")
    for fid, name, why in spells:
        s.console(f"player.addspell {fid}")
    s.free_the_hands(*spells[0][:2])

    s.mark("PASS 1 -- each enemy arrives for the first time, and is answered by a spell")
    s.mark("that has also not been cast before. Both halves of each beat are new.")
    for i, (efid, ename, ewhy) in enumerate(ENEMIES[:8]):
        s.mark(f"{ename} -- {ewhy}")
        # Count only. placeatme also takes an optional distance and direction, but only the
        # count form has ever been seen to work on the device, and an argument the parser
        # rejects takes the whole command with it -- which here would mean no enemy at all,
        # silently, for the rest of the run.
        s.console(f"player.placeatme {efid} 1")
        s.wait(SPAWN_GAP)
        fid, name, why = spells[i]
        s.mark(f"answered with {name} -- {why}")
        s.console(f"player.equipspell {fid} left")
        s.wait(SETTLE)
        s.cast(LHAND, HOLD, GAP)

    s.mark("PASS 2 -- the same eight spells in the same order against the same fight. Nothing")
    s.mark("here has not already been seen once, so nothing here should cost what pass 1 cost.")
    for fid, name, why in spells:
        s.mark(f"{name} again -- {why}")
        s.console(f"player.equipspell {fid} left")
        s.wait(SETTLE)
        s.cast(LHAND, HOLD, GAP)

    s.mark("A quiet tail with no casting at all, to price the fight on its own.")
    s.anchor()
    s.wait(600)
    s.finish(os.path.join(OUT, "combat1.script"))


def combat2():
    s = Script(
        "combat2 -- the player alone, standing still, seventeen distinct effects, twice over.",
        """
        The clean experiment. No enemies, no movement, no AI: between one stretch and the next
        the only thing that changes is which effect is being produced. Fifteen spells covering
        five schools and three elements, then two shouts; then the same seventeen again, in the
        same order, with the same gaps.

        This is the scenario that can kill the first-sight explanation. Nothing accumulates
        here -- no bodies, no summons left standing, no growing draw count -- so pass 1 and
        pass 2 differ in one thing only, which is whether the process has met the effect
        before. If pass 2 hitches like pass 1, first sight is not the cause and the three
        scenarios have earned their keep by saying so.
        """,
    )
    s.preamble()
    s.mark("Every spell into the spellbook first, so a casting stretch is never interrupted")
    s.mark("by a console visit that is not the equip it is measuring.")
    for fid, name, why in SPELLS:
        s.console(f"player.addspell {fid}")
    s.free_the_hands(*SPELLS[0][:2])

    s.spell_pass("PASS 1 -- every one of these effects is being seen for the first time.", SPELLS)
    s.shout_pass("PASS 1, the shouts. addshout grants it; equipshout puts it in the voice slot.",
                 SHOUTS, grant=True)
    s.spell_pass("PASS 2 -- the same fifteen spells, the same order, the same gaps, now warm.",
                 SPELLS)
    s.shout_pass("PASS 2, the same two shouts; they are already known, so only the equip.",
                 SHOUTS, grant=False)

    s.mark("A quiet tail: standing still, casting nothing, in the same place.")
    s.anchor()
    s.wait(600)
    s.finish(os.path.join(OUT, "combat2.script"))


def combat3():
    s = Script(
        "combat3 -- a dozen different kinds of enemy casting at the player, who casts nothing.",
        """
        The mirror of combat2: the same ground and the same stationary camera, but every effect
        is incoming and none of it is asked for. Twelve kinds arrive one at a time -- warlocks
        of four schools, a hagraven, a spriggan, the three atronachs, a draugr boss that shouts,
        a chaurus reaper that spits, and a plain melee bandit for contrast -- so that each
        one's first attack is isolated in time and can be attributed to it.

        The player adds no spell and never touches a trigger, so nothing in this run came out
        of the player's hands.

        tgm is what makes it measurable: twelve of these kill a character in seconds, and a
        scenario that ends in a death screen measures a death screen.

        The warm half is deliberately *not* another twelve spawns, because that would double
        the number of actors and confound the comparison with a heavier scene. It is the same
        twelve carrying on attacking: the same effects, the same entity count, the only
        difference being that the process has now seen them.
        """,
    )
    s.preamble()
    s.mark("Nothing in the player's hands: no spell is added and no trigger is ever pressed,")
    s.mark("so every effect in this run arrived from somewhere else.")

    s.mark("PASS 1 -- each kind arrives for the first time, with a gap of its own so that its")
    s.mark("first attack is the only new thing on the clock.")
    for fid, name, why in ENEMIES:
        s.mark(f"{name} -- {why}")
        s.console(f"player.placeatme {fid} 1")
        s.wait(SPAWN_GAP)

    s.mark("PASS 2 -- the same twelve, still attacking, nothing added. Same scene, same count,")
    s.mark("same effects, and every one of them already seen once.")
    s.anchor()
    s.wait(SPAWN_GAP * len(ENEMIES))

    s.mark("A quiet tail of the same length as the other two.")
    s.anchor()
    s.wait(600)
    s.finish(os.path.join(OUT, "combat3.script"))


if __name__ == "__main__":
    combat1()
    combat2()
    combat3()
