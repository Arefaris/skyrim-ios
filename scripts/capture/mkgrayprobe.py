#!/usr/bin/env python3
"""Generate grayprobe.script: is the "grey hand" the skipped draw, or something else?

    python3 scripts/capture/mkgrayprobe.py

The player reports that drawing a weapon leaves the hand grey for about a second. Two
explanations fit that description and they want opposite fixes:

  * the asynchronous pipeline change. A draw whose pipeline is still being built is dropped
    for up to FNV_PIPELINE_DEADLINE_FRAMES frames (90, which at 35 fps is 2.6 s). If an object
    is drawn in several passes and only some of their pipelines are ready, what is left on
    screen is the object with passes missing -- which can read as flat grey.
  * anything else: a texture slot the guest left empty (we bind a 1x1 black texture there),
    a shader fallback, a lighting pass that has not run yet.

The probe does not argue between them, it photographs them. The same moment is captured in
two runs that differ in one environment variable:

    scripts/capture-ios.sh grayprobe build/capture-ios/gray-async
    FNV_EXTRA='FNV_PIPELINE_SYNC=1' scripts/capture-ios.sh grayprobe build/capture-ios/gray-sync

With FNV_PIPELINE_SYNC=1 no draw is ever skipped -- the frame builds the pipeline itself and
hitches instead. So if the first photograph is grey in the first run and correct in the second,
the skip is the cause and the dial is the fix. If it is grey in both, the skip is innocent and
the grey is somewhere else entirely.

The moment chosen is the first time the hands hold a spell in this process: a first-sight event
that needs no change to the player's inventory or saved character. A screenshot costs the frame
it lands on 300-460 ms, which is itself long enough for a background compile to finish, so the
early ones are the honest ones and the later ones are reference only.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkcombat import Script, LHAND

OUT = os.path.dirname(os.path.abspath(__file__))

FLAMES = "12fcd"


def main():
    s = Script(
        "grayprobe -- photograph the first frames of a first-sight object",
        """
        One moment, photographed close to it: the first frames in which the player's hands
        hold a spell. Run twice, once as built and once with FNV_PIPELINE_SYNC=1, and compare
        the first photograph of each.
        """,
    )
    s.preamble()

    s.mark("The hands fill with fire for the first time in this process. Both hands, because")
    s.mark("a one-hand equip has nowhere to go while a two-hander is drawn.")
    s.console(f"player.equipspell {FLAMES} left")
    s.console(f"player.equipspell {FLAMES} right", gap=0)

    # The console closes on the last key-up of the command above. From here the hands are new
    # geometry with new shaders, and these are the frames in which a skipped draw would show.
    s.mark("The honest photographs: close enough to the change that nothing has had time to")
    s.mark("finish in the background. Each one costs its own frame 300-460 ms, so every")
    s.mark("photograph after the first gives the compile that much more time to land -- which")
    s.mark("is exactly why the first one is the evidence and the rest are context.")
    for d in (2, 6, 14, 30):
        s.at(s.f + d, "dump")
    s.wait(30 + 120)

    s.mark("Settled: what the hands are supposed to look like, for comparison.")
    s.at(s.f, "dump")
    s.wait(120)

    s.mark("And the same for a cast, which lights the hands differently again.")
    s.cast(LHAND, 8, 0)
    for d in (2, 10, 40):
        s.at(s.f + d, "dump")
    s.wait(40 + 200)

    s.finish(os.path.join(OUT, "grayprobe.script"))


if __name__ == "__main__":
    main()
