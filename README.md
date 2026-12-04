# Voyager Elite Force: Single Player for Android

A native Android port of *Star Trek: Voyager — Elite Force* — the **single-player
campaign** (2000). It is the single-player companion to the Holomatch (multiplayer)
port, and shares its engine base. Inspired by and building on
[VoyagerNX](https://github.com/faithvoid/VoyagerNX), faithvoid's Nintendo Switch port.
The engine base is [lilium-voyager](https://github.com/clover-moe/lilium-voyager) with
the Vulkan renderer from [Quake3e](https://github.com/ec-/Quake3e); the single-player
game logic (Raven's officially-released Elite Force SP source) runs as a native module.
Touch controls and SDL gamepad input are available.

**Its sequel has an Android port too:** *Star Trek: Voyager — Elite Force II* is
playable on Android via [Provenance EF2](https://github.com/imjustadudegamer/Provenance-Elite-Force-II-decomp-Android-linux).

No game data is included. You need your own copy of the retail game
(GOG release, original CD + patches, or an existing PC install).

## Features

- Android uses a single renderer: the lilium-voyager OpenGL 1 renderer on an OpenGL ES 3.x
  shim (backend name gles3). Vulkan was removed from the Android build. Details:
  [ES-PORT.md](EFAndroid-SP/app/jni/efcode/renderergl1/ES-PORT.md). Vsync is on by default
  (applied after a restart); triple buffering is up to Android's BufferQueue and is unverified.
- Native single-player game module (`libefgame` / `libefui`) built from Raven's Elite
  Force SP source for both `armeabi-v7a` and `arm64-v8a`. A width-explicit savegame
  transcoder keeps saves compatible across the 32-bit and 64-bit builds.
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
  copies them into place. No storage permission needed at any target SDK.
- Native build targets request 16 KB segment alignment; Android 15+ compatibility
  also depends on the alignment of every packaged dependency.

## Screenshot from the first mission

<img width="1920" height="1080" alt="ScreenRecordofVoyagerSP - Trim - frame at 1m5s" src="https://github.com/user-attachments/assets/ca33430e-20ca-42ed-8d29-32836066d375" />

## Requirements

- Android 7.0+ (API 24) with OpenGL ES 3.x (target: NVIDIA Shield Tablet, see AGENTS.md).
- An ARM device. The Actions APK targets `armeabi-v7a`; the default Gradle
  configuration builds both `armeabi-v7a` and `arm64-v8a`.
- Retail Elite Force data: `pak0.pk3` (~541 MB) plus the patch paks `pak1.pk3`–`pak3.pk3`
  from `BaseEF/` of a PC installation, **and** a genuine `efgamex86.dll` from the game's
  install folder. The DLL is not loaded or executed by this port — it is required only as
  confirmation that you own a real copy of the game.

## Install

1. Copy your four `pak*.pk3` files and `efgamex86.dll` onto the phone (anywhere —
   Downloads is fine).
2. Install the APK and launch it.
3. When asked, select a renderer and pick the files. They are copied into the game's
   data directory. Start the game when the files are in place.

On a fresh configuration, GLES is preselected. Existing renderer selections are
retained.

The manual push target (e.g. over adb) is
`/sdcard/Android/obb/com.voyager.efsp/baseEF/`.

## Linux

The same tree builds a native desktop client — one source base, `EF_PLATFORM` selects the
target at configure time. The desktop renderer remains Vulkan.

**Requirements**

- x86-64 Linux with a Vulkan driver.
- glibc 2.35 or newer (`GLIBCXX_3.4.29`): Ubuntu 22.04+, Mint 21+, Debian 12+,
  Fedora 36+, Arch/Manjaro/SteamOS 3. RHEL/Rocky 9, Debian 11 and musl distributions are
  not supported.
- X11 or XWayland. SDL is built with the X11 backend, so a pure Wayland session without
  XWayland will not start a window.
- Your own retail data, exactly as on Android.

**Running the AppImage**

```sh
chmod +x VoyagerSP-1.2.0-x86_64.AppImage
./VoyagerSP-1.2.0-x86_64.AppImage
```

On first run the game asks for your retail files (`pak0.pk3`–`pak3.pk3` and
`efgamex86.dll`): pick the `BaseEF` folder of your installation, or pick the files
individually. A folder is linked, not copied, so the 640 MB installation stays where it is;
retail is only ever read, and saves/config live in your own data directory:

```
${XDG_DATA_HOME:-~/.local/share}/voyagersp/baseEF/     # saves, efspconfig.cfg, logs
```

Override the location with `VOYAGERSP_DATA_ROOT` or `--data-dir <path>`, and skip the
prompt once the data is in place with `--no-import`. `--import-from <dir>` imports
non-interactively, `--import-only` imports and exits.

**Desktop controls**: keyboard and mouse use the retail bindings (WASD, mouse look,
`MOUSE1` fire, `MOUSE2` forward, `MOUSE3` zoom, wheel cycles weapons); SDL game controllers
are picked up hot-plugged with the same EF1 layout as the Android build. The video menu has
a **FULL SCREEN** row that toggles between windowed (the default, 1280×720, resizable) and
fullscreen; `r_fullscreen`, `--windowed` and `--fullscreen` do the same from the console or
the command line.

## Known issues


An earlier GLES build ran on the target tablet but showed severe rendering
corruption; the renderer changes still need device retesting. The original Shield
gamepad and lifecycle behavior have not been validated there. A successful APK
build does not verify rendering or input.
Known issues and limitations:

- **Save corruption is technically possible and retail PC elite force saves or not compatible - but might be in the future** — back up your saves; loads may occasionally fail
  or restore an inconsistent state. Most save specific isssues have been resolved, however latent bugs might still present themselves.
- **Minor graphical and audio glitches** are still present.
- **Character animations are not 100% accurate** yet.
- **Anti-aliasing (MSAA) is disabled on Mali and PowerVR GPUs** as a precaution against a
  graphics-device-lost crash seen on some of those devices. This is a best-effort
  workaround and may not cover every affected device — please report any issues.
- GLES disables `r_smp`; its static-world VBO cache is not implemented. See the
  renderer documentation for additional limitations and diagnostics.
- **REPORT YOUR ISSUES PLEASE!**

## Build

Everything needed to build is in this repository (engine, SDL2, the single-player game
source, and the prebuilt SPIR-V), except for the Android FFmpeg libraries and compiled
game/UI modules described below. No game data is required to build — only to run.

Prerequisites:

- Android SDK
- NDK `25.1.8937393`
- CMake `3.31.5`
- JDK 21

The manually dispatched **Android ARMv7** GitHub Actions workflow builds the
32-bit release APK, including FFmpeg and the game/UI modules, and signs it with
the repository's `ANDROID_KEYSTORE_BASE64` and `ANDROID_KEYSTORE_PASSWORD`
secrets. The key alias is `voyagersp`; the key and keystore use the same
password. The workflow runs `assembleRelease` (non-debuggable, unsigned), then signs with `apksigner` and uploads the signed APK as the `voyagersp-armv7` artifact. Its build does
not validate rendering or controls on a device. A branch build of this workflow
has completed successfully; other ABIs and configurations need their own checks.

For local builds, point Gradle at your SDK with a `local.properties` file:

```sh
echo "sdk.dir=/path/to/Android/sdk" > EFAndroid-SP/local.properties
```

The FFmpeg static libraries must first be built for each selected ABI in
`EFAndroid-SP/app/jni/ffmpeg/lib` (ARMv7) and `lib64` (ARM64). The workflow
shows the ARMv7 FFmpeg configuration. Configure and build the native game/UI
modules for each selected ABI, copy them into the app, then build the APK.
For example, after preparing the ARMv7 FFmpeg libraries:

```sh
cmake -S efgame -B efgame/build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_shared
cmake --build efgame/build --target efgame efui
mkdir -p EFAndroid-SP/app/libs/armeabi-v7a
cp efgame/build/libefgame.so efgame/build/libefui.so EFAndroid-SP/app/libs/armeabi-v7a/

cd EFAndroid-SP
./gradlew :app:assembleRelease -PtargetArmv7Only=true   # unsigned; use assembleDebug for local debugging
```

Without `-PtargetArmv7Only=true`, Gradle builds a universal APK and also needs the
ARM64 dependencies. Engine sources live in `EFAndroid-SP/app/jni/efcode/`; the
single-player game/UI modules live in `efgame/`.

### Linux

One tree, two targets: `EF_PLATFORM` (default `android` under the NDK toolchain, `linux`
otherwise). On Linux the build links the *system* SDL2, Vulkan and FFmpeg instead of the
vendored copies, and produces a normal executable instead of `libmain.so`:

```sh
# engine + client -> EFAndroid-SP/app/jni/build-linux/Release/voyagersp
cmake -S EFAndroid-SP/app/jni -B EFAndroid-SP/app/jni/build-linux -G Ninja \
      -DEF_PLATFORM=linux -DCMAKE_BUILD_TYPE=Release
cmake --build EFAndroid-SP/app/jni/build-linux -j"$(nproc)"

# game/UI modules -> Release/libefgame.so, Release/libefui.so (dlopened at runtime)
cmake -S efgame -B efgame/build-linux -G Ninja -DEF_PLATFORM=linux -DCMAKE_BUILD_TYPE=Release
cmake --build efgame/build-linux -j"$(nproc)"
cp efgame/build-linux/Release/lib*.so EFAndroid-SP/app/jni/build-linux/Release/

./scripts/play_voyagersp.sh          # or run Release/voyagersp directly
```

Host packages: `cmake`, `ninja`, `libsdl2-dev`, `libvulkan-dev`, `libavformat-dev`,
`libavcodec-dev`, `libswscale-dev`, `libavutil-dev`. The AppImage is built from an
unprivileged Ubuntu 22.04 rootfs so the glibc floor stays at 2.35:

```sh
cd packaging/appimage
./setup-buildbox.sh        # once: rootfs + pinned tools, no sudo
./build-appimage.sh        # dist/VoyagerSP-<version>-x86_64.AppImage
```

## License & credits

This project is multi-licensed. The engine and port code are **GPLv2**
([LICENSE](LICENSE)) — from id Software's Quake III via ioquake3, lilium-voyager, and
Quake3e. The single-player game module (`efgame/`) is based on Raven Software's officially
released Elite Force SP source and is under Raven's **STEF Game Source License**
(`efgame/STEF Game Source License.doc`). *Star Trek* and related marks belong to
Paramount/CBS; this is a non-commercial fan port and includes no game assets. Full
attribution in [CREDITS.md](CREDITS.md).
