#!/usr/bin/env python3
"""Generate racename.script: reach the race menu's name box on the Mac and type into it.

    python3 scripts/capture/mkracename.py

The race menu needs no new game: load a save, open the console, run showracemenu. The script then
does what a player does -- X for Done, A on "Finish and name your character?", a name, Enter --
dumping a frame at each step, so the timing can be corrected by looking and the name can be seen in
the box (frame_*.png). It is the run behind tests/text_entry_test.c, whose recorded readings are
this script's with FNV_MENU_PROBE=0x01b38048 (the dword whose low byte is the game's count of open
text fields; see fnv_text_input_wanted() in upstream/recomp/host/input.c):

    FNV_MENU_PROBE=0x01b38048,0x01b3e428,0x012de6b4 FNV_TRACE_INPUT=1 scripts/capture.sh racename

Run it against a COPY of the game folder (SKYRIM_ROOT=<a cp -c -R of GameData>), not the player's:
it ends by changing the player's name in the loaded game, and the game may autosave afterwards.

The frame numbers are from one run on one machine. waitsteady anchors the first load, the rest
are fixed delays, and a slower load would put the console before the world is up. The first
dump (frame 2580) is there to see that it did not.
"""
import os
import sys

DIK = {'a':0x1E,'b':0x30,'c':0x2E,'d':0x20,'e':0x12,'f':0x21,'g':0x22,'h':0x23,'i':0x17,
       'j':0x24,'k':0x25,'l':0x26,'m':0x32,'n':0x31,'o':0x18,'p':0x19,'q':0x10,'r':0x13,
       's':0x1F,'t':0x14,'u':0x16,'v':0x2F,'w':0x11,'x':0x2D,'y':0x15,'z':0x2C,
       '1':0x02,'2':0x03,'3':0x04,'4':0x05,'5':0x06,'6':0x07,'7':0x08,'8':0x09,'9':0x0A,
       '0':0x0B,' ':0x39,'-':0x0C,'.':0x34}
GRAVE, ENTER, LSHIFT = 0x29, 0x1C, 0x2A
PAD_A, PAD_X = 4096, 16384
NAME = "Aria"

OUT = os.path.dirname(os.path.abspath(__file__))
lines = []


def line(frame, text):
    lines.append((frame, text))


def tap(frame, dik, label=''):
    line(frame, f"key {dik} down   # {label}")
    line(frame + 3, f"key {dik} up")


def pad(frame, mask, label=''):
    line(frame, f"pad {mask} down   # {label}")
    line(frame + 6, f"pad {mask} up")


def type_text(frame, text, step=8):
    # A capital is the shift key held across the letter, which is what the on-screen keyboard
    # sends (FNVGameplayTouchView -insertText:).
    for ch in text:
        if ch.isupper():
            line(frame, f"key {LSHIFT} down   # shift")
            tap(frame + 2, DIK[ch.lower()], ch)
            line(frame + 6, f"key {LSHIFT} up")
        else:
            tap(frame, DIK[ch], ch)
        frame += step
    return frame


def main():
    line(0, "waitsteady 60")
    pad(1020, PAD_A, "A: Continue")
    pad(1400, PAD_A, "A: load the save")
    f = 2600
    line(f - 20, "dump")
    tap(f, GRAVE, "open console")
    f += 40
    f = type_text(f, "showracemenu")
    tap(f, ENTER, "run"); f += 30
    tap(f, GRAVE, "close console"); f += 30
    line(f + 300, "dump")                  # the race menu is up
    f += 400
    pad(f, PAD_X, "X: Done"); f += 120
    line(f, "dump")                        # "Finish and name your character?"
    pad(f + 20, PAD_A, "A: Ok"); f += 160
    line(f, "dump")                        # the name box
    f += 40
    f = type_text(f, NAME)
    line(f + 40, "dump")                   # the name, in the box
    tap(f + 80, ENTER, "accept the name")
    line(f + 200, "dump")
    line(f + 260, "quit")
    path = os.path.join(OUT, "racename.script")
    with open(path, "w") as fh:
        fh.write("# racename -- load a save, showracemenu, Done, Ok, type a name, Enter. See mkracename.py.\n")
        for frame, text in sorted(lines, key=lambda x: x[0]):
            fh.write(f"{frame} {text}\n")
    print(path, file=sys.stderr)


if __name__ == "__main__":
    main()
