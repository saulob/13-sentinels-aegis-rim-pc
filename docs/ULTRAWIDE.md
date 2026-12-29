# True Ultrawide and True Aspect Ratio

How the port shows more of the game on displays that are not 16:9 ([#1](https://github.com/saulob/13-sentinels-aegis-rim-pc/issues/1)).
How to turn it on: [README](../README.md#ultrawide-and-aspect-ratios).

**State:** the code is complete for all nine supported builds and was checked against their real executables. It was seen in a 21:9
window with USA 1.00: gameplay was as expected and the title had black sides. The wider [title](#the-title-screen) has not been
seen yet. The options are off by default. See [Not verified yet](#not-verified-yet).

## Settings

| `tsr.ini` | Values | Meaning |
| --- | --- | --- |
| `display_aspect` | `16:9` (default), `16:10`, `21:9`, `32:9`, `4:3`, `5:4` | the picture's shape |
| `true_ultrawide` | `0` (default), `1` | wider than 16:9: more to the left and right |
| `true_aspect_ratio` | `0` (default), `1` | taller than 16:9: more above and below |

The launcher and the Options menu show them on their Display page: Aspect Ratio and, right under it, True Ultrawide (disabled
at 16:9) or, for a taller shape, True Aspect Ratio. Only the shape decides what can be chosen, never the build or its region. A
choice the shape cannot use is kept and does not apply.

Nothing chooses the shape on its own. `auto` (Automatic, Match Display) of an earlier build reads as `16:9`: the launcher
gives a window shaped for it a 16:9 size, and the two `true_` choices are kept.

All three are read when the game starts. `aspect_ratio` belonged to a development build that only made the render target wider,
which stretched the interface; it is never read, so an old file turns nothing on.

## The size of the picture

`launcher/aspect.c` (`tsr_view_select`) chooses the shape and the render target:

- A shape takes the window's proportions, or the display's, when they are within 3% of the named ones, so **21:9 Ultrawide** is 43:18 on a 3440 × 1440 display and 64:27 on a 2560 × 1080 one.
- Within 0.5% of 16:9 the picture is the original one. Wider than 32:9 it is 32:9. Narrower than 5:4 it stays the original one.
- A wider picture keeps the height of the render resolution, a taller one its width: the 16:9 part has the size it always had.
- The target has to fit the memory the game has for its own 4K target (3840 × 2176 texels, counted with the PS4 Pro's blocks of
  128 × 128) and 4096 on a side, the size OpenGL ES 3 promises. When it does not fit, both sides are made smaller together,
  and the log says so.

| Display | Native | 1440p | 4K |
| --- | --- | --- | --- |
| 2560 × 1080, 5120 × 2160 | 2560 × 1080 | 3414 × 1440 | 4096 × 1728 (reduced) |
| 3440 × 1440 | 2580 × 1080 | 3440 × 1440 | 4090 × 1712 (reduced) |
| 3840 × 1600 | 2592 × 1080 | 3456 × 1440 | 4090 × 1704 (reduced) |
| 3840 × 1080, 5120 × 1440 | 3840 × 1080 | 4096 × 1152 (reduced) | 4096 × 1152 (reduced) |
| 1280 × 800, 1920 × 1200 | 1920 × 1200 | 2560 × 1600 | 3584 × 2240 (reduced) |
| 1024 × 768 | 1920 × 1440 | 2560 × 1920 | 3242 × 2432 (reduced) |

## The game's own picture

- **Cameras.** Adventure and battle scenes are 3D views with a fixed vertical field of view, whose shape comes from the size of
  the render target. The 12 render size sites ([README](../README.md#launcher)) set that size, so in a wider target the game
  itself shows more at both sides, at the same height and scale. In a taller target it would keep the height and lose the
  sides, so there the port widens the view until its width is the original one.
- **Culling.** The game finds the visible area by taking the corners of the target back into the world through the same
  matrices. It follows the wider view without a change. Two places have 16:9 built in and are changed: the limits of the
  adventure camera, and whether a marker is on the screen.
- **Interface.** It is drawn on a canvas of 1920 × 1080 that would be pulled over the whole target. That is the reason the first
  Aspect Ratio setting was removed: it changed the target and nothing else.

## What is changed

`src/wide_view.c` has 31 places (30 in USA 1.02 and Japan 1.04, which have one illustration call less):

| Places | What the port does |
| --- | --- |
| projection | an interface pass gets a projection that keeps the 1920 × 1080 canvas at its own proportions in the middle; a taller world pass gets a wider view. Shadow maps and textures of another shape are left alone |
| fill, gradient | a rectangle that covers the canvas, such as a fade, reaches the edges of the target |
| sprite layer | a layer of the interface on its way to the queue: a flat layer over the whole canvas, such as a fade or the dark frame of a scene, is widened along the longer side alone; so is a flat band from side to side, and a flat light that comes in from one side grows outwards from its inner edge. Every textured layer keeps its place and size; the [title](#the-title-screen) alone gets copies beside it. The sprite file comes from the command's resource, as in the game's own drawing code |
| screen copies (5) | the scene drawn again as a picture (blur, transitions) covers the target, not the canvas |
| illustrations (2 or 3) | tell when a 16:9 illustration is on the screen |
| render passes | where the game's render thread takes up a frame: tells whether a scene, a picture or nothing is on the screen |
| marker | markers beside the original picture count as on the screen |
| camera limits (2) | the adventure camera stops at the edge of a stage with the real shape |
| transitions, clouds (15 constants) | the tiles of a transition and the full-screen clouds cover the target |

Positions from the scene to the interface (targets, markers, damage, the cursor over the battlefield) pass through the game's own
conversion, which uses the changed projection. On the real code of the seven executables the error is below 0.001 pixel.

**Sides.** The port looks at the game's render passes to tell whether a scene is on the screen; then nothing is covered. An
opaque flat colour over the whole canvas also uncovers the sides, and so does the wider title. Videos, illustrations and menus
with nothing but a picture behind them have nothing real to show outside 16:9, and what an earlier frame left could stay there,
so the overlay covers the sides with black (`gpu/shim/tsr_picture.h`, the same for every renderer).

**Scene changes.** The Remembrance slides an opaque black panel with a textured edge over the scene. While the panel covers the whole
16:9 part, the sides are black too, so nothing of the old scene stays beside it. The television noise of two transitions is a
texture about as wide as the canvas: it is not repeated or stretched, so its edge can be seen while the effect lasts.

**No enlarged pictures.** A textured layer is never scaled to fill the sides: scaling it in proportion cuts off its top and
bottom, and scaling it only across bends it.


**Reads.** Every pointer and count the hooks follow into the game's structures is checked first: against the game's own memory
mappings, then the system, and against the size of the file's tables. Data that does not hold leaves the game's own call as it
is (`invalid data` in the hook counters, with a count for each kind after `refused`). Arguments that the hooked function reads itself are not checked.

**Log.** `Wide camera:` tells once for each shape how much wider than 16:9 the 3D view is and its vertical field of view, `Wide
picture:` what the screen shows when that changes, with the texture area, size, scale and reach of a picture that keeps 16:9 (the
game does not tell the port whether it is a still or a video, and the log says so), and `Wide hooks` counts what each hook did.

**Save thumbnails.** The game takes them from the whole picture. `KeepOriginalFraming` (`surface_capture.cpp`) gives it the 16:9
part, so saves look like they always did and stay the same size.

## The title screen

In a picture wider than 16:9 the title fills the width. Its 16:9 part is the game's own, unchanged.

**What the files hold.** The sky, the ground and the Sentinels are one painting of 15 tiles that ends a little outside 16:9, with
almost nothing beyond it. In front of it lie rubble, clouds, lights, particles and the text. Rubble on the left and some on
the right is cut in a straight line at the edge of the picture. The files have no wider artwork.

**What the port adds** (`src/title_art.c`, with its pieces in `src/title_art_pieces.h`), made from the title's own art; it is
not original artwork:

- the painting, continued on each side by full-height areas of its outer parts without the Sentinels, at different heights and
  slightly different sizes (never wider than high), each faded into the next, with haze, sky and ground over the joins;
- each piece of rubble and the red band of light that 16:9 cuts off, continued by other pieces of the same rubble and pole that
  start under its cut edge.

How far this goes depends on the width of the picture: 21:9 and 24:10 use the first areas, 32:9 and wider ones go on with more of
them in an order that does not repeat at a fixed distance. What is added is drawn behind the original's opaque parts.

The copies are added to the title's sprite layout in memory, in tables of about half a megabyte at 21:9: no record of the game's moves, no file is written and no central
sprite, character, logo or text is touched. Nothing is enlarged or cut off. Gameplay, other screens and a 16:9 picture are not
affected. The layout is recognised by its name and the painting's positions and texture areas; any other layout is left as it
is and the sides stay black.

**Where the tables lie.** The game hands their addresses to the graphics card as vertex buffers, and the renderers read only the
guest's memory, at 40-bit addresses. The tables therefore come from `runtime_memory_port_map`, a part of that memory the game's
own budget does not count. In the process's heap the card would read zeros for the whole title, the original included, and
show a black screen.

**If it does not work.** Everything is checked before the layout changes, and a layout that cannot be continued stays the
game's own: the title is shown at 16:9 with black sides, as in builds without this feature. If the renderer has read nothing
of the new tables after 90 frames, the original layout is put back whole, with Exit Game's text. The width and wider ones are
not tried again until the next start. The log says which of these happened, a `Title art:` line each:

- `a layout prepared for a ...-wide picture`: the layout is in place, nothing is known of the picture;
- `the renderer has read the prepared layout for its draws`: the tables reached the draws. It is no proof that the picture is right;
- `the game's own title at 16:9, <reason>`: the way back was taken.

**Limits.** The files have one painting, so from about 32:9 on the same groups of buildings come back at another height and
size and can be recognised. Petals keep their paths and fade in and out just outside 16:9,
so they do not reach the ends of a wide picture.

## Builds

Every site is told by its code and by what that code calls or reads, has to be found exactly once, and has to be where the
table of the build says. If one is not right nothing is changed, and if the render size sites then fail the hooks are taken out
again: the game shows its original picture and the log gives the reason. An executable that is not one of the nine is never
changed.

| Builds | Code | Sites |
| --- | --- | --- |
| USA 1.00, USA 1.01, Europe 1.00, Europe 1.01, Japan 1.03 | earlier | 31 |
| Asia 1.00 | earlier, with another camera limit | 31 |
| Japan 1.00 | the same, with the scene one render pass earlier | 31 |
| USA 1.02, Japan 1.04 | later | 30 |

The Asian version CUSA18093 01.02 is not supported. Its technical report has a line for this feature, and nothing is changed.

Log lines: `Aspect Ratio: 21:9 Ultrawide, True Ultrawide on, ...; display 3440x1440, window ...`, then either
`Aspect Ratio: True Ultrawide in effect, shape ..., render target 2580x1080, 16:9 part 1920x1080` or
`Aspect Ratio: original 16:9 picture:` with the reason. While the game runs, `Wide picture:` lines say what the picture is and how much of it is uncovered: one for
each kind the first time, then only at the 2nd, 4th, 8th, 16th... change.

## Tests

`.\tools\test.ps1 -Group UltrawideTitle` is about the wider title: `tsr-ultrawide-title-tests` draws the frame without a GPU
from a made-up layout with the painting's grid, runs it through the hooks and reads the title files of the nine builds where
they are here; `tsr-ultrawide-title-counterproofs` puts in one defect at a time. On Windows and in UbuntuBuild the first also
writes the frames it made of the real title files. `tests/ultrawide_title_proof.py` composes them from the game's textures at six
sizes into `build\ultrawide-title`, compares both platforms and measures seams, copies, symmetry, stretching, blur, gaps and the
original part; `comparison.png` sums it up. It needs numpy and Pillow, on Windows only. On a Linux computer that has them:
`tsr-ultrawide-title-tests --proof FOLDER`, then `python3 tests/ultrawide_title_proof.py FOLDER`. The pictures are compositions,
not captures of the game. The measurements do not see the same art at another size or height, and look for steps only along the
straight edges of added parts.

`.\tools\test.ps1 -Group CheatsWindowUltrawide` has `tsr-ultrawide-scenes-tests`, about the title, a reference picture, the scenes, fades, frames and
menus in every form of the game's code and in the nine builds, and `tsr-ultrawide-scenes-counterproofs`, which puts one defect at a
time into the hooks and expects it to be found. `.\tools\test.ps1 -Issue 1` builds and runs only these, on Windows and Linux. No window is opened and the game is not started.

| Program | What it does |
| --- | --- |
| `tsr-ultrawide-tests` | sizes, limits, geometry, scenes, cursor and interface. The hooks run together with the game's own camera, viewport, projection and conversion code, and with counterproofs: stretched, zoomed, cropped and artificially filled pictures have to be told apart |
| `tsr-ultrawide-hooks-tests` | every build and its two functions that turn a place of the scene into one of the interface, refusals, damaged and ambiguous code, rollback, and the other features on the same image |
| `tsr-ultrawide-presentation-tests` | where videos, fades and old frames end up in the window, render target layout, thumbnails. A painter in the test stands in for the graphics card |
| `tsr-ultrawide-renderers-tests` | the commands each presenter gives, carried out in memory and compared with a reference picture. Drivers and real pixels stay unproven |
| `tsr-skip-intro-scene-tests` | Skip Intro in the logo scene's own code, off and on, up to the first title picture |
| `tsr-exit-game-editions-tests` | Exit Game on the boot image, title and battle files of each build in every language, from `game\prepared` or the packages. Its notes count each kind out of nine and name the builds |
| `tsr-window-flow-tests` | the game's window from its creation to the end of the process, with SDL's calls replaced |
| `tsr-ultrawide-ui-tests` | the launcher's rows and the Options menu by mouse, keyboard and controller at 100, 125, 150 and 225%, and what waits for a restart |

A scenario marked `[real image]` needs the real boot images (`cache\test-images` or `TSR_TEST_IMAGES`) and is skipped, not passed, without
them.

A failed check is followed by the numbers it compared, its scenario and, where an image is involved, the build and region, real or
synthetic, the picture's size and mode, whether the hooks are in, the last function used with its address, and every place of the image
that is not the original: address, section, old and new bytes, and who changed it.

## Not verified yet

- The wider title on screen, with every renderer; scenes with the sides filled, fades, frames, lights and scene changes as they are now. Adventure scenes, battles, the archive, videos, menus and saving have to be seen on a 21:9, a 32:9 and a
  16:10 display.
- Textured strips and effects over a scene, such as the television noise, end at the 16:9 part.
- Interface pieces that wait just outside the 1920 × 1080 canvas may be visible at the sides over a scene, and so may the end of
  a stage that was never meant to be seen.
- The black sides may come or go one frame late when a scene begins or ends, and the blur over a scene may be different at its
  edges.
- Scenes with more texels than 1920 × 1080 use the game's PS4 Pro path, so Native on an ultrawide display needs a faster
  graphics card than Native at 16:9.
- OpenGL and Direct3D 11 take the same picture, but neither renderer has been validated for it in gameplay.
