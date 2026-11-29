# Solved: the interface lost its channel order

The cause was the stub for `D3DXLoadSurfaceFromMemory` in `upstream/recomp/host/d3dx9.c`. The real
function converts the data from `SrcFormat` into the destination surface's format. Ours took the
pointer and the row pitch and never read the fifth argument -- the source format -- at all, copying
the bytes through as they were.

Scaleform builds the interface's gradients in `D3DFMT_A8B8G8R8` (byte order R, G, B, A) and loads
them into `D3DFMT_A8R8G8B8` surfaces (order B, G, R, A). With no conversion, a texture declared as
BGRA ended up holding RGBA.

The check that showed it: the health bar's gradient holds the bytes `b7 1d 1d ff`. Read as BGRA
that is `(29, 29, 183)`; read as RGBA, `(183, 29, 29)`. The colour measured on screen was
`(29, 29, 192)`. After the fix the bar reads `(162, 34, 35)` and magicka `(46, 55, 109)`.

Three-dimensional graphics were never affected: their textures come from DDS by another path, not
through this function. That is why the bug looked like "the interface only".

The fix is in `d3d9_surface_load_fmt` (`upstream/recomp/host/d3d9.c`): it swaps red and blue when
one side is 32-bit RGBA and the other 32-bit BGRA. Only that pair is implemented, because it is the
only one the game asks for. Everything else is copied as before and logs both formats once, so the
next missing case announces itself with a message instead of silently wrong colours.

## What the hunt cost

I looked in the renderer first, because the symptom looked graphical. Six consecutive theories were
tested and dropped: frame output, the shader translator, the DXT decoder, the texture format table,
both readings of the vertex colour, and the intermediate surface.

The real loss of time was my own broken measurements, not the difficulty of the bug:

- a frame crop keyed by an old filename read the previous buffer and showed the same colours twice;
- constants were printed for draws that do not use the shader at all;
- the `float psc[224][4]` array was indexed as if it were flat, and the dump produced garbage that
  looked like meaningful zeros; three theories in a row were built on it;
- "first match" filters caught the bar's grey frame seven times instead of its coloured fill, and a
  channel swap is invisible on grey.

The lesson for next time: tell interface draws apart by where they land on screen and what they
contain, not by what they bind. `FNV_FIND_DRAW`, `FNV_DUMP_PALETTE`, `FNV_SHADER_DUMP`,
`FNV_DECL_DIAG` and `FNV_GPU_CAPTURE` were left in the renderer for exactly that.

## About the capture file itself

It is around 864 MB and does not open instantly. A file of about 40 KB is an empty one with nothing
in it to read; the first three attempts were exactly that, and Xcode said so plainly with "GPU
Capture is empty".

To capture again at a different moment, from the repository root:

    METAL_CAPTURE_ENABLED=1 FNV_GPU_CAPTURE="$PWD/build/frame2.gputrace" \
      FNV_GPU_CAPTURE_FRAME=3900 ./scripts/capture.sh bars

The frame is chosen with `FNV_GPU_CAPTURE_FRAME`; the default of 3900 is late enough that both bars
are on screen. `scripts/capture/bars.script` loads a save, damages the player through the console
(which brings up the health bar) and casts a spell from the left hand (which brings up magicka).
The previous run is not deleted -- it moves to a directory with a `.prev` suffix.

No rebuild is needed to change the moment: it is read from the environment.

## What not to do

- Do not change code and do not build: a build needs the Xcode SDK and takes minutes, and the task
  here is to **read the facts**.
- Do not re-check the theories listed above as already tested.
- Do not draw conclusions from grey or white interface elements: a channel swap does not show on
  them, and that is what derailed the hunt seven times over.
