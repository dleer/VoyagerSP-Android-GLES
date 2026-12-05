# Frame-time logging (branch `perf/frame-logging`)

Instrumentation for finding out why the Shield Tablet does not hold 60 fps.
It is on by default in this branch (`com_perflog 2`).

## Where the logs go

| Output | Location |
|---|---|
| Per-frame CSV | `/sdcard/Android/obb/com.voyager.efsp/baseEF/perflog/frames_<date>_<time>.csv` |
| 1 Hz system CSV | `.../perflog/sys_<date>_<time>.csv` |
| Summary every 5 s | logcat, tag `VoyagerSP`, lines starting `PERF` (also in the console) |

One pair of files per run. Pull them with
`adb pull /sdcard/Android/obb/com.voyager.efsp/baseEF/perflog .` Writing happens on a
background thread, so storage latency does not show up as a frame hitch.

## Cvars

| Cvar | Default | Meaning |
|---|---|---|
| `com_perflog` | 2 | 0 off, 1 logcat summaries only, 2 summaries + CSV files |
| `com_perflogInterval` | 5 | seconds between summaries |
| `r_perfDetail` | 0 | 1 times every compat-layer draw submit (`submit_us`); adds overhead, use for a separate run |

Console command `perfmark <text>` writes a marker line into the sys CSV.

## frames CSV columns (all times in microseconds)

Section times are **inclusive** (a section contains the ones nested in it).

| Column | Meaning |
|---|---|
| `wall_us` | time since the previous frame row. The number to watch: 16667 = 60 fps |
| `wait_us` | `com_maxfps` sleep loop |
| `events_us` | input, event loop, command buffer |
| `server_us` | `SV_Frame` (HM server; little work in SP) |
| `client_us` | `CL_Frame`, contains `screen_us` and `sound_us` |
| `screen_us` | `SCR_UpdateScreen`: game sim, cgame, renderer front/back end, swap |
| `sound_us` | `S_Update` |
| `simticks`, `sim_us` | 20 Hz game ticks run this frame and their time (ClientThink + RunFrame) |
| `snap_us` | `BuildSnapshot` for those ticks |
| `cgdraw_us` | cgame `CG_DRAW_ACTIVE_FRAME`; includes `front_us` |
| `rframes` | render frames in this row (normally 1) |
| `front_us` | `RE_RenderScene`: culling, surface sorting, entities |
| `back_us` | all GL submission (includes `swap_us`) |
| `swap_us` | `eglSwapBuffers`: blocks on vsync / buffer queue |
| `gpu_us`, `gpu_n` | mean GPU time of timer queries that finished this frame (they lag 1 to 3 frames); `-1` if none |
| `draws`, `verts`, `idx` | draw calls, vertices and indices through the GLES compat layer |
| `upload_b` | bytes copied into the streaming VBO/IBO |
| `scanidx` | indices scanned on the CPU to find the max index |
| `submit_us` | time inside compat submit (only with `r_perfDetail 1`) |
| `surfs`, `shaders` | `backEnd.pc` surface and shader counts |

## sys CSV columns (1 Hz)

`t_ms`, `map`, player `x,y,z`, `cpu0..3_khz` (current clock, `-1` = core offline),
`cpu0_max_khz` (a falling value means throttling), `cluster` (`G` main cores / `LP` companion),
`sample_us` (cost of this sample), any GPU clock files that exist on the device
(`gpuN_rate`, the header comment lists none if unreadable), and one `temp_<type>_<n>`
column per thermal zone (millidegrees C).

## Reading it

* **Which resource is the limit?** If `wall_us` is above 16667 while
  `swap_us` is small and `gpu_us` is well under 16000, the CPU is the limit.
  If `gpu_us` is near or above `wall_us`, or `swap_us` is large, the GPU or the
  vsync queue is.
* **Every third frame slow?** The game sim runs on a fixed 20 Hz tick, so at 60 fps
  a tick lands about every third frame. Look at `simticks`, `sim_us` and `snap_us`
  on the slow rows.
* **Slow after a few minutes?** Compare `cpu0_khz`/`cpu0_max_khz` and the
  temperatures in the sys CSV against `wall_us` over time.
* **Compat-layer cost:** compare `upload_b`, `scanidx` and `draws` between fast and
  slow scenes; run once with `r_perfDetail 1` to get `submit_us`.

## Added columns (frames CSV)

`surf_us` all 3D drawing (RC_DRAW_SURFS; contains flare, clear and tess), `twod_us` 2D/UI,
`flare_us` RB_RenderFlares, `tess_us` RB_EndSurface (only with `r_perfDetail 1`),
`clear_us` per-view glClear, `fence_us` wait for the GPU to release a streaming-buffer segment,
`scale_us` CPU time issuing the render-scale stretch. `back_us - surf_us - twod_us` is the
remaining back-end time (buffer setup, thumbnails, etc.).

## New cvars

- `r_esStream` (latched, default 2): 0 orphan buffers every draw (old behaviour), 1 ring buffers with
  glBufferSubData, 2 persistently mapped interleaved buffers via GL_EXT_buffer_storage (falls back to 1).
- `r_renderScale` (default 1, range 0.35-1): draws into a smaller offscreen target and stretches it to the
  screen at swap. If frame/GPU time drops sharply at 0.67-0.75 the heavy scenes are fill-bound. The whole
  frame, including HUD, is scaled.
- Flare depth reads now return "far" (GL_DEPTH_COMPONENT readback is invalid in ES 3.0).

## Tess breakdown columns (only filled with `r_perfDetail 1`)

`it_gen_us`, `it_lm_us`, `it_vl_us`: total time in the generic, lightmapped-multitexture and vertex-lit
stage iterators (include their draw submits). Inside the generic iterator: `deform_us`, `color_us`,
`tc_us`, `state_us` (bind + GL_State, single-texture stages), `mt_us` (multitexture stage incl. submit),
`dlight_us` and `fog_us` (extra passes incl. their draws). `stages` is shader stages drawn.
The console summary prints a "PERF tess" line with the same averages.
