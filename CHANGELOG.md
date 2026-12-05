# Changelog

Format follows [Keep a Changelog](https://keepachangelog.com/). Entries describe code
changes. They are not device test results: the project's CI builds the APK but does not
run it, and performance has not been measured on a device.

## [1.4.0] - 2026-12-05

Performance release for the Shield Tablet (Tegra K1). Numbers below come from temporary
frame-time logging run on a Shield Tablet by the maintainer over the borg1/borg2 route
(logging has since been removed); the CI still does not run the game.

### Added
- Cvar `r_esStream` (latched, default 2) for the ES shim's vertex streaming: 0 orphans the
  buffers every draw (the old behaviour), 1 uses ring buffers with `glBufferSubData`,
  2 writes interleaved vertices into persistently mapped buffers
  (`GL_EXT_buffer_storage`, three fenced segments, one vertex layout set once). Mode 2
  falls back to 1 when the extension is missing. `r_esRing` is no longer read.
- Cvar `r_renderScale` (default 1 = off, 0.35 to 1): draws into a smaller offscreen target
  and stretches it to the screen at swap. The HUD is scaled with the rest of the frame.
- Two 32-bit builds from the `Android ARMv7` workflow, selected with `-PtuneArmv7`:
  `k1` (`-mcpu=cortex-a15 -mfpu=neon-vfpv4 -mhwdiv=arm,thumb`, for the Shield Tablet) and `generic`
  (`-march=armv7-a -mfpu=neon-vfpv4`, for newer cores). Both need NEON/VFPv4. The build
  without the property keeps the NDK default.

### Changed
- Vertex-lit model colours (`rgbGen lightingDiffuse`) use a NEON loop when NEON is
  enabled, avoid per-component `ftol` calls and are computed once per surface instead of
  once per stage. This was about 2.4 ms per frame before and about 0.13 ms after in the
  logged route.
- Depth readback (`glReadPixels` with `GL_DEPTH_COMPONENT`, used by flare visibility)
  returns "far" instead of raising an invalid-enum error, since ES 3.0 has no depth
  readback. Flares are therefore always treated as visible.
- On the logged route the share of frames within 17.5 ms went from about 75% to about 85%
  (median 16.7 ms, p95 18.8 ms, with `r_flares 0`, 1600x1024). Heavy scenes with about
  380 draws still run slightly over 16.7 ms.

## [1.3.3] - 2026-12-04

### Added
- Android 7.0 (API 24), 32-bit `armeabi-v7a` port targeting OpenGL ES 3.x and the
  NVIDIA Shield Tablet (see `AGENTS.md`).
- Manual GitHub Actions workflow `Android ARMv7` (`android-armv7.yml`): builds FFmpeg and
  the game/UI modules, runs `assembleRelease`, signs with `apksigner` using the
  `ANDROID_KEYSTORE_BASE64` / `ANDROID_KEYSTORE_PASSWORD` repository secrets (alias
  `voyagersp`), verifies the signature and ABI contents, and uploads `voyagersp-armv7`.
- OpenGL ES 3.x fixed-function shim (`es_compat.c`) and SDL glue (`es_glimp.c`) under
  `renderergl1`; documented in `renderergl1/ES-PORT.md`.
- Shim optimizations: uniform-state caching, optional ring-buffer vertex/index streaming
  (off by default, cvar `r_esRing`), and `glInvalidateFramebuffer` of depth/stencil
  before buffer swap. Draw batching and multi-draw are not implemented.
- Elite Force facial (viseme) skin registration in the renderer.

### Changed
- The renderer is now lilium-voyager's `renderergl1` on the ES shim (backend `gles3`),
  replacing the previous Vulkan and OpenGL ES 3 renderers.
- Vsync is requested by default (`r_swapInterval 1`); installs that had archived 0 are
  migrated once. Applied after a restart. Triple buffering is left to Android and has not
  been verified.
- Video settings requested during a single-player session are applied once the session
  ends instead of being silently refused.
- README rewritten for the current Android-only build and release flow.

### Removed
- The Vulkan renderer and the earlier GLES renderer, and the renderer selection from the
  first-run import dialog (GLES is the only renderer).
- The 1.1.6 release notes file.

### Known limitations
- Texture compression and texture-bits options have no effect; anisotropy and swap
  interval apply only after a restart; there is no MSAA.
- Some desktop/AppImage packaging docs still mention Vulkan.
