# Performance notes (Shield Tablet, Tegra K1)

What was measured while getting the game close to 60 fps, what changed because of it, and
what is still open. Evidence level: `measured` means read from frame-time logs captured on
a Shield Tablet by the maintainer (route: borg1 then borg2, 1600x1024, `r_flares 0`,
`com_maxfps 120`, vsync on). CI does not run the game.

## Method

A temporary build logged one CSV row per frame (phase times, draw/vertex counts, GPU time
from `GL_EXT_disjoint_timer_query`, per-section back-end timers) plus a 1 Hz system log
(map, position, CPU clocks). That instrumentation has been removed from the tree. It is in
git history on the `perf/frame-logging` branch (commits `b3635db` to `a326c85`) if it is
needed again.

## Findings

- The frame was CPU-bound in the back end (GL submission), not GPU-bound. GPU time was
  about 8.3 to 9.6 ms per frame in the final runs, well inside 16.7 ms.
- The ES shim re-allocated both vertex and index buffers on every draw (`r_esRing` was off
  by default). Replacing that with persistently mapped interleaved buffers (`r_esStream 2`)
  was the largest single improvement; the game went from mostly missing 60 fps to usually
  holding it.
- `ComputeColors` for `rgbGen lightingDiffuse` (vertex-lit models) cost about 2.4 ms per
  frame (3.5 ms in heavy frames) because of per-component `ftol` calls through a function
  pointer and a recomputation for every shader stage. A NEON loop plus a per-surface cache
  brought it to about 0.13 ms.
- Texture coordinates (0.25 ms), state and bind (0.34 ms), deform (0.05 ms), dynamic lights
  and fog (about 0) were small in the logged route.
- The `-mfpu=neon-vfpv4` build flag alone changed nothing measurable on this route (the hot
  loop was scalar code that needed rewriting).

Before and after the lighting change (same route, `measured`):

| | Before | After |
|---|---|---|
| Frames within 17.5 ms | 75.2% | 84.6% |
| Median frame | 16.84 ms | 16.74 ms |
| p95 | 20.4 ms | 18.75 ms |
| Frames over 20 ms | 5.1% | 2.4% |

## Still open

- About 13% of frames land at 17.5 to 20 ms. These are heavy scenes (about 380 draws): game
  drawing about 4.8 ms, back end about 11.4 ms, of which draw submit about 3.7 ms and surface
  preparation (3D drawing minus shader-stage work) about 3.1 ms. Ideas, none implemented:
  NEON in the interleaving copy, merging consecutive draws that share state, and moving the
  back end to its own thread (the engine has no render-thread support; every GL caller,
  including texture upload, would need handing over).
- Frames over 25 ms in the logs have only about 2 draws and no game rendering: loading and
  menu frames around the map change, not gameplay.
- `r_flares 1` costs extra draws and, with the ES depth-readback limitation, flares are
  always treated as visible.
- `r_renderScale` was added to test fill-boundness but not exercised on a device; GPU time
  suggests the heavy scenes are not fill-bound at 1600x1024.
- CPU clocks on the logs sat at 1.2 to 2.2 GHz under the `interactive` governor; late frames
  correlate with high clocks only because heavy scenes trigger the ramp, so frequency was
  not the cause.
