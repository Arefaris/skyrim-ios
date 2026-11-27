#!/usr/bin/env python3
"""Turn a console command into input-script lines.

The game is driven through DirectInput scancodes, so a console command has to be spelled out
one key at a time. Doing that by hand is how typos get into experiments, and the console is
the only way to set up a state the game will not reach on its own -- damaging the player,
equipping a particular item -- so it is worth a generator.

    python3 mkconsole.py 2500 "player.damageav health 50" > part.script
"""
import sys

DIK = {'a':0x1E,'b':0x30,'c':0x2E,'d':0x20,'e':0x12,'f':0x21,'g':0x22,'h':0x23,'i':0x17,
       'j':0x24,'k':0x25,'l':0x26,'m':0x32,'n':0x31,'o':0x18,'p':0x19,'q':0x10,'r':0x13,
       's':0x1F,'t':0x14,'u':0x16,'v':0x2F,'w':0x11,'x':0x2D,'y':0x15,'z':0x2C,
       '1':0x02,'2':0x03,'3':0x04,'4':0x05,'5':0x06,'6':0x07,'7':0x08,'8':0x09,'9':0x0A,
       '0':0x0B,' ':0x39,'-':0x0C,'.':0x34,'<':0x33,'>':0x34}
GRAVE, ENTER = 0x29, 0x1C

def emit(frame, cmd, step=4):
    out, f = [], frame
    def tap(dik, label):
        nonlocal f
        out.append(f"{f} key {dik} down   # {label}")
        out.append(f"{f+2} key {dik} up")
        f += step
    tap(GRAVE, "open console")
    f += 30                                  # the console takes a moment to appear
    for ch in cmd.lower():
        if ch not in DIK:
            raise SystemExit(f"no scancode for {ch!r}")
        tap(DIK[ch], ch)
    tap(ENTER, "run")
    f += 20
    tap(GRAVE, "close console")
    return out, f

if __name__ == '__main__':
    lines, _ = emit(int(sys.argv[1]), sys.argv[2])
    print("\n".join(lines))
