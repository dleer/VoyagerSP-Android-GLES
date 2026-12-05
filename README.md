# Voyager Elite Force: Single Player for Android

A native Android port of *Star Trek: Voyager — Elite Force* — the **single-player
campaign** (2000). It is the single-player companion to the Holomatch (multiplayer)
port, and shares its engine base. Inspired by and building on
[VoyagerNX](https://github.com/faithvoid/VoyagerNX), faithvoid's Nintendo Switch port.
The engine base is [lilium-voyager](https://github.com/clover-moe/lilium-voyager); its
OpenGL 1 renderer (`renderergl1`) runs on an OpenGL ES 3.x fixed-function shim. The
single-player game logic (Raven's officially-released Elite Force SP source) runs as a
native module. Touch controls and SDL gamepad input are available.

No game data is included. You need your own copy of the retail game
(GOG release, original CD + patches, or an existing PC install).

## Features

- Renderer: the lilium-voyager OpenGL 1 renderer on an OpenGL ES 3.x shim (backend name
  `gles3`), the only renderer in the Android build. Details:
  [ES-PORT.md](EFAndroid-SP/app/jni/efcode/renderergl1/ES-PORT.md).
- Native single-player game module (`libefgame` / `libefui`) built from Raven's Elite
  Force SP source for `armeabi-v7a`.
- Touch controls: virtual stick, look area, and an LCARS-styled button overlay that
  auto-hides while a gamepad is in use and during scripted cinematics.
- Gamepad: SDL GameController mapping, dual-analog defaults, with look-sensitivity and
  deadzone options.
- Aspect handling: 4:3 pillarbox or 16:9, applied to the 3D view, HUD, and 2D menus,
  with black side bars.
- Retail LCARS level-loading screens (animated load bar, levelshot, and your saved
  screenshot when loading a save) on every load path.
- Save menu thumbnails (real framebuffer capture) and autosave labelling.
- In-app game-data import: if the game data is missing at launch, the app lets you pick
  your `pak*.pk3` files and a retail `efgamex86.dll` with the system file picker and
  copies them into place.

## Screenshot from the first mission

<img width="1920" height="1080" alt="ScreenRecordofVoyagerSP - Trim - frame at 1m5s" src="https://github.com/user-attachments/assets/ca33430e-20ca-42ed-8d29-32836066d375" />

## Requirements

- Android 7.0+ (API 24) with OpenGL ES 3.x. The primary target is the NVIDIA Shield Tablet
  (see [AGENTS.md](AGENTS.md)).
- A 32-bit ARM (`armeabi-v7a`) device.
- Retail Elite Force data: `pak0.pk3` (~541 MB) plus the patch paks `pak1.pk3`–`pak3.pk3`
  from `BaseEF/` of a PC installation, **and** a genuine `efgamex86.dll` from the game's
  install folder. The DLL is not loaded or executed by this port — it is required only as
  confirmation that you own a real copy of the game.

## Install

1. Copy your four `pak*.pk3` files and `efgamex86.dll` onto the device (anywhere —
   Downloads is fine).
2. Install the APK and launch it.
3. When asked, pick the files. They are copied into the game's data directory. Start the
   game when the files are in place.

The manual push target (e.g. over adb) is
`/sdcard/Android/obb/com.voyager.efsp/baseEF/`.

## Build

Builds are done by GitHub Actions; no local Android build environment is assumed.

The manually dispatched **Android ARMv7** workflow (`.github/workflows/android-armv7.yml`)
builds two 32-bit variants in parallel. For each it builds FFmpeg and the game/UI modules,
runs `assembleRelease -PtargetArmv7Only=true -PtuneArmv7=<variant>` (non-debuggable,
unsigned), signs the APK with `apksigner`, and uploads it as an artifact:

| Variant | Artifact | Compiler flags (on top of `-O2`) | For |
|---|---|---|---|
| `k1` | `voyagersp-armv7-k1` | `-mcpu=cortex-a15 -mfpu=neon-vfpv4 -mhwdiv=arm,thumb` | NVIDIA Shield Tablet (Tegra K1, Cortex-A15) |
| `generic` | `voyagersp-armv7-generic` | `-march=armv7-a -mtune=generic-armv7-a -mfpu=neon-vfpv4` | newer 32-bit-capable cores |

Both need NEON/VFPv4 and use the softfp ABI. A local build without `-PtuneArmv7` (CMake
option `EF_ARMV7_TUNE`) keeps the NDK default (VFPv3-D16, no NEON). The tuning lives in
`EFAndroid-SP/app/jni/src/CMakeLists.txt`; the game/UI modules get the same flags from the
workflow.

Signing uses the repository secrets `ANDROID_KEYSTORE_BASE64` and
`ANDROID_KEYSTORE_PASSWORD`; the key alias is `voyagersp` and the key and keystore use the
same password. The workflow verifies the signature, that the APK contains only
`armeabi-v7a` libraries, that each variant's compile commands carry its own CPU flags, and
that the NEON code is in the shipped renderer library.

**Releases.** Run the workflow from `main` with the `release_tag` input (for example
`v1.4.0`). After both variants pass, a `release` job publishes a GitHub release with
`VoyagerSP-<version>-armv7-k1.apk` and `VoyagerSP-<version>-armv7-generic.apk`; the notes
are the matching `CHANGELOG.md` section. Both APKs share one signing key, so they update
each other in place. Bump `versionCode`/`versionName` in `EFAndroid-SP/app/build.gradle`
and add the changelog entry first.

## Performance cvars

Set in the console or `autoexec.cfg`. The two latched ones need a restart.

| Cvar | Default | Effect |
|---|---|---|
| `r_esStream` (latched) | `2` | ES shim vertex streaming: `0` orphan buffers every draw, `1` ring buffers with `glBufferSubData`, `2` persistently mapped interleaved buffers (`GL_EXT_buffer_storage`, falls back to `1`). |
| `r_renderScale` | `1` | `0.35`–`1`; below `0.99` the frame is drawn into a smaller target and stretched to the screen at swap (HUD included). Useful to test whether a scene is fill-bound. |
| `r_flares` | engine default | Flares are the most expensive optional effect on the tablet; see [docs/performance-notes.md](docs/performance-notes.md). |

Measurements and the remaining hotspots are in [docs/performance-notes.md](docs/performance-notes.md).

Tool versions used by the workflow: NDK `25.1.8937393`, CMake `3.31.5`, JDK 21,
platform `android-35`, build-tools `35.0.0`. Engine sources live in
`EFAndroid-SP/app/jni/efcode/`; the single-player game/UI modules live in `efgame/`.

## License & credits

This project is multi-licensed. The engine and port code are **GPLv2**
([LICENSE](LICENSE)) — from id Software's Quake III via ioquake3 and lilium-voyager. The
single-player game module (`efgame/`) is based on Raven Software's officially
released Elite Force SP source and is under Raven's **STEF Game Source License**
(`efgame/STEF Game Source License.doc`). *Star Trek* and related marks belong to
Paramount/CBS; this is a non-commercial fan port and includes no game assets. Full
attribution in [CREDITS.md](CREDITS.md).
