#!/usr/bin/env python3
"""Generate spellswitch.script: does `equipspell` actually change what is in the player's hands?

    python3 scripts/capture/mkspellprobe.py

This is a probe, not a measurement. It takes screenshots, and a screenshot costs the frame it
lands on 300-460 ms, so nothing timed may contain one -- that is exactly why the question has
to be settled here rather than inside a scenario.

The question is not academic. A scenario that types `player.equipspell <id> left` between casts
and then holds the trigger looks, in its log, exactly the same whether the spell changed or not:
the console prints nothing a script can read back. If the equip silently does not take, every
cast after the first is the same spell, the run measures one effect twenty times, and the
"first sight" cost it was built to find is invisible by construction.

One screenshot already in the container says the risk is real. In the earlier probe the player
held a **two-handed weapon** a hundred frames after `player.equipspell 12fcd left` -- no spell in
either hand -- and only once a second spell was equipped in the *right* hand did both hands fill
with fire. A two-hander occupies both hands, so a left-hand spell has nowhere to go until
something displaces it. That is the suspicion this script is built to confirm or kill:

  * every spell here is equipped in **both** hands, which is what displaced the weapon before;
  * each one is photographed twice -- idle, so the colour in the palms says which school is
    held, and mid-cast, so the effect itself says what fired;
  * the spells are chosen to be unmistakable from each other at a glance rather than merely
    different: orange stream, pale blue cloud, violet arc, a yellow orb, a summoned creature.

`unequipall` would be the direct way to clear the weapon and is deliberately not used: it strips
the character's armour too, and `coc` is a cell change, which is the kind of event Skyrim writes
an autosave on. A scenario that leaves the player's own saved character naked is not a tool.
Equipping into both hands changes nothing that an autosave could spoil.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcombat import Script, LHAND, RHAND

OUT = os.path.dirname(os.path.abspath(__file__))

# Editor IDs and form IDs both read out of the player's own Skyrim.esm with
# scripts/capture/esmids.py; the comment is what the camera should show.
PROBE = [
    ("12fcd", "Flames",               "both palms orange, a sustained stream of fire"),
    ("45f9c", "IceStorm",             "both palms pale blue, a white cloud rolls out"),
    ("45f9d", "ChainLightning",       "both palms violet, a forked arc"),
    ("43324", "Candlelight",          "a yellow orb is thrown and hangs in the air"),
    ("204c3", "ConjureFlameAtronach", "a summoning circle, then a creature that is not there before"),
]

SHOUT = ("13e07", "UnrelentingForceShout", "the air distorts and the trees bend away")


def main():
    s = Script(
        "spellswitch -- does equipspell change what is in the hands, and how long does it take?",
        """
        Five spells, each equipped into both hands and then cast, photographed idle and
        mid-cast; then one shout. If the five idle photographs differ from each other, the
        equip takes and a scenario may rely on it. If they are all the same, every combat
        scenario that switches spells between casts has been measuring one spell repeatedly.

        The settle gap is deliberately generous. The point is first to learn whether the equip
        works at all; how little time it needs can be shortened afterwards, once it is known
        that it works.
        """,
    )
    s.preamble()
    s.mark("Every spell into the spellbook first, so no console visit interrupts the casting.")
    for fid, name, _ in PROBE:
        s.console(f"player.addspell {fid}")

    for fid, name, look in PROBE:
        s.mark(f"{name}: {look}")
        s.console(f"player.equipspell {fid} left")
        s.console(f"player.equipspell {fid} right")
        # A hundred frames is about two and a half seconds at the rate this runs at. If the
        # equip has not landed by then, it is not a matter of waiting a little longer.
        s.wait(100)
        s.at(s.f, "dump")                       # idle: what is in the hands?
        s.wait(30)
        s.at(s.f, f"trig {LHAND} down")
        s.wait(50)
        s.at(s.f, "dump")                       # mid-cast: what came out of them?
        s.wait(20)
        s.at(s.f, f"trig {LHAND} up")
        s.wait(120)

    s.mark(f"{SHOUT[1]}: {SHOUT[2]}")
    s.mark("addshout grants it, equipshout puts it in the voice slot, pad 512 is the shout button.")
    s.console(f"player.addshout {SHOUT[0]}")
    s.console(f"player.equipshout {SHOUT[0]}")
    s.wait(100)
    s.at(s.f, "pad 512 down")
    s.wait(20)
    s.at(s.f, "pad 512 up")
    s.wait(40)
    s.at(s.f, "dump")
    s.wait(120)
    s.finish(os.path.join(OUT, "spellswitch.script"))


if __name__ == "__main__":
    main()
