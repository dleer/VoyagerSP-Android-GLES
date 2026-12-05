# Changelog

Format follows [Keep a Changelog](https://keepachangelog.com/). Entries describe code
changes. They are not device test results: the project's CI builds the APK but does not
run it, and performance has not been measured on a device.

## [Unreleased]

- Added a separately named, manually selected Shield Tablet K1 ARMv7 build with
  Cortex-A15, NEON/VFPv4 and softfp compiler settings. The generic build remains
  the default; no device performance improvement has been established.
- Added optional ETC2 RGB and RGBA/EAC texture compression with mipmaps and an
  uncompressed fallback when a test upload fails. Encoding is lossy and takes place
  when textures load; it defaults off.
- Avoided redundant vertex attribute enable/disable calls and streaming texture
  coordinates for disabled texture units. Added Cortex-A15 instruction scheduling
  for Android ARMv7 without enabling K1-only instructions.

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
