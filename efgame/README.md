# EF1 single-player game and UI modules

This tree builds Raven's Elite Force single-player game, cgame, ICARUS and UI
code as two native shared libraries loaded by the engine:

- `libefgame.so`: game, cgame, ICARUS and speedrun code. Its version script
  exports `GetGameAPI`, `vmMain` and `dllEntry`.
- `libefui.so`: UI code. Its version script exports `GetUIAPI`.

The modules use the engine's function-pointer import tables. The bridge and
engine live under `EFAndroid-SP/app/jni/`; these modules are not the GLES or
Vulkan renderer modules.

## Layout

- `src/`: Raven-derived game, cgame, UI, ICARUS and speedrun sources and
  interface headers.
- `android/`: portability shims, including the force-included
  `ef_android_compat.h` and per-module linker version scripts.
- `CMakeLists.txt`: shared-library targets for Android and Linux. It excludes
  `bg_lib.cpp`, the QVM freestanding libc, from the native game module.

## Android build

With the Android SDK's NDK 25.1.8937393 and Ninja installed:

```sh
cmake -S efgame -B efgame/build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-24 \
  -DANDROID_STL=c++_shared
cmake --build efgame/build --target efgame efui
```

The outputs are `efgame/build/libefgame.so` and `efgame/build/libefui.so`.
Copy both to `EFAndroid-SP/app/libs/armeabi-v7a/` before assembling the ARMv7
APK. The manual Android ARMv7 workflow performs these steps and builds the
other required native dependencies; see the [root README](../README.md#build).
The configuration also supports `arm64-v8a`, but the ARMv7 Actions result does
not verify an ARM64 build.

## Linux build

The unified desktop build includes this CMake project and places both modules
in its `Release/` directory. It can also be configured standalone with
`cmake -S efgame -B efgame/build-linux -G Ninja -DEF_PLATFORM=linux` and
`cmake --build efgame/build-linux`.

The Raven-derived source retains its STEF Game Source License; see
`STEF Game Source License.doc` and the [credits](../CREDITS.md).
