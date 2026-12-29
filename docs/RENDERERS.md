# Renderers

| Renderer setting | Status in 13 Sentinels | Backend |
|---|---|---|
| Vulkan (default) | The renderer of the project's gameplay testing | `video_core/renderer_vulkan` |
| Auto | Vulkan, or OpenGL when this system cannot run Vulkan | chosen at start |
| OpenGL | Same features; not validated in gameplay | `video_core/renderer_opengl`, desktop OpenGL 3.3 core |
| Direct3D 11 (Windows) | Same features; used by a player, not validated (below) | the same OpenGL backend on OpenGL ES 3.0, translated by ANGLE |

The setting is `renderer` in `tsr.ini` (`vulkan`, `auto`, `opengl`, `d3d11`). The launcher offers it on the Display page
and the in-game Options menu (F1) on its Graphics page; both save it, and it takes effect the next time the game starts.
An unknown value starts Vulkan. Only Auto falls back: OpenGL and Direct3D 11 chosen by name start as themselves or stop with
the reason, and Play then checks Vulkan only for Vulkan and Auto.

## What has been checked

- A player's report (13S-MQVR5U, version 0.1.0) shows gameplay with Direct3D 11 through ANGLE: the menus worked and
  gameplay ran at 1 to 5 frames a second.
- The cause, loops of guest shaders translated to GLSL as endless ones, has been fixed. Automated tests and the offline
  shader compilers check the fix; the frame rate it gives in the game has not been measured.
- Neither OpenGL nor Direct3D 11 has been validated in gameplay on the developer's hardware.

## Where the code comes from

The OpenGL and Direct3D 11 backends are the Dragon's Crown Pro PC port's: the presenter,
rasterizer, shader cache and GLSL emitter (`Desktop330` and `Gles300` targets), texture cache and CPU detiler, guest write
watch, stream ring, state tracker, ANGLE loading (`gl_angle.cpp`) and the overlay's GLES path. ANGLE itself is pinned in
`gpu/angle-runtime.txt`, fetched, verified and staged beside the game by `tools\build.ps1`, and packaged by
`tools\package.ps1`; nothing links it.

What 13 Sentinels adds does not depend on the renderer:

- Videodec2 (the game's H.264 movies) decodes with FFmpeg into guest memory; the frames reach the screen through the
  ordinary texture path of whichever renderer runs.
- The Dragon's Crown Pro workarounds that exist only in its Vulkan path (AMD water fix, narrow water reader skip,
  ultrawide side mask) are not part of this port.
- Anti-aliasing (SMAA), Upscaling (FSR 1) and Sharpening (RCAS) run in every renderer, in the same order and under the same
  conditions. OpenGL and Direct3D 11 draw them as full-screen passes (`gl_post_process.cpp`) made from the same vendored SMAA
  and FSR sources the Vulkan passes use. If a driver refuses one of those shaders, the log says so and the picture is shown
  without them.
- Ultrawide and taller pictures ([ULTRAWIDE.md](ULTRAWIDE.md)) are made in the game's own code. Every renderer places them with
  `gpu/shim/tsr_picture.h`, and the overlay draws the black sides. No render target is larger than 4096 on a side, the size
  OpenGL ES 3 (Direct3D 11) promises.

## Limitations carried over

- Indexed rectangle lists are skipped and logged on the OpenGL ES (Direct3D 11) path; instanced rectangle lists draw their
  first instance; a rectangle list reading more than five vertex attributes is skipped; 1D images are refused.
- Direct3D 11 needs feature level 10_1 (OpenGL ES 3.0 with per-target blending); BC6 and BC7 need 11_0 and draw black
  below it.
- In Dragon's Crown Pro an early run of the shared backend once stopped without an error; a silent stop or hang remains
  possible on both.

## Checks

`.\tools\test.ps1 -Group Video` runs the headless checks: the renderer setting and its fallback, the OpenGL and OpenGL ES
requirements, the launcher and Options menu agreeing with the video core, the detiler against PS4 tiler addresses, the
emitted GLSL and the anti-aliasing, upscaling and sharpening shaders compiled by glslangValidator for both targets, the write watch against real page faults, and the ANGLE pin,
cache, staging and package gate. None of them creates a window or a graphics context.

They do not show that the game renders correctly with OpenGL or Direct3D 11. That needs a manual run: choose the renderer
in the launcher, start the game, and look in the log for `Renderer: selected ..., active ...`, `OpenGL: vendor ...,
renderer ...` (ANGLE names `Direct3D11` there) and `OpenGL: first guest frame presented`, then check the title screen, a
movie, the Destruction (battle) mode and a save load.
