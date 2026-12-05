cmake_minimum_required(VERSION 3.6)
project(efmain C)

# ---------------------------------------------------------------------------
# Elite Force (lilium-voyager) engine -> libmain.so for Android (SDL2 harness)
# Client: bytecode VM, SDL input/audio. The OpenGL ES 3.2 renderer is a separate
# dlopen()ed module defined at the end of this file.
# ---------------------------------------------------------------------------

set(EF ${CMAKE_CURRENT_SOURCE_DIR}/../efcode)

# ---- engine source groups (mirrors Makefile.nx SOURCEFILES, minus _nx/codecs) ----
set(CLIENT_SRC
  ${EF}/client/cl_cgame.c   ${EF}/client/cl_cin.c     ${EF}/client/cl_console.c
  ${EF}/client/cl_input.c   ${EF}/client/cl_keys.c    ${EF}/client/cl_main.c
  ${EF}/client/cl_net_chan.c ${EF}/client/cl_parse.c  ${EF}/client/cl_scrn.c
  ${EF}/client/cl_ui.c      ${EF}/client/cl_avi.c
  ${EF}/client/snd_adpcm.c  ${EF}/client/snd_dma.c    ${EF}/client/snd_mem.c
  ${EF}/client/snd_mix.c    ${EF}/client/snd_wavelet.c
  ${EF}/client/snd_main.c   ${EF}/client/snd_codec.c  ${EF}/client/snd_codec_wav.c
  ${EF}/client/snd_codec_mp3.c
  ${EF}/client/qal.c        ${EF}/client/snd_openal.c)

# libmad (MP3 decoder) — EF1 SP voice-over ships as MP3; without this the engine
# only registers the WAV codec, every VO loads as defaultSound, and dialog is silent.
# snd_codec_mp3.c is libmad-backed (USE_INTERNAL_MP3). FPM_64BIT = portable pure-C
# fixed-point mode (no inline asm; builds on armv7 + arm64). mad.h is under include/.
set(LIBMAD_SRC
  ${EF}/libmad-0.15.1b/bit.c      ${EF}/libmad-0.15.1b/decoder.c
  ${EF}/libmad-0.15.1b/fixed.c    ${EF}/libmad-0.15.1b/frame.c
  ${EF}/libmad-0.15.1b/huffman.c  ${EF}/libmad-0.15.1b/layer12.c
  ${EF}/libmad-0.15.1b/layer3.c   ${EF}/libmad-0.15.1b/stream.c
  ${EF}/libmad-0.15.1b/synth.c    ${EF}/libmad-0.15.1b/timer.c
  ${EF}/libmad-0.15.1b/version.c)

# 32-bit ARM tuning, selected with -DEF_ARMV7_TUNE=k1|generic (Gradle: -PtuneArmv7=...).
#   k1      Tegra K1 / Cortex-A15 (Shield Tablet): A15 scheduling + NEON/VFPv4.
#   generic any newer 32-bit-capable core (A17, A53/A57+ in AArch32 ...): NEON/VFPv4
#           with neutral scheduling. Needs NEON, so it will not run on pre-A15 cores
#           without it (e.g. Tegra 2).
#   (unset) the NDK default, plain VFPv3-D16, for old devices and local builds.
# All variants keep the softfp ABI, so libs built with different tunes still link.
set(EF_ARMV7_TUNE "" CACHE STRING "armv7 tuning: k1, generic or empty")
if(EF_ARMV7_TUNE STREQUAL "" AND DEFINED ENV{EF_ARMV7_TUNE})
  set(EF_ARMV7_TUNE "$ENV{EF_ARMV7_TUNE}")  # CI sets this; Gradle passes it through to CMake
endif()
set(EF_ARMV7_TUNE_FLAGS "")
if(EF_ARMV7_TUNE STREQUAL "k1")
  # -mhwdiv is explicit: the NDK always passes -march=armv7-a first and its clang 14
  # does not take the divide extension from -mcpu in that case (verified by counting
  # sdiv/udiv in the built libraries, see the CI "Verify CPU tuning" step).
  set(EF_ARMV7_TUNE_FLAGS -mcpu=cortex-a15 -mfpu=neon-vfpv4 -mhwdiv=arm,thumb)
elseif(EF_ARMV7_TUNE STREQUAL "generic")
  set(EF_ARMV7_TUNE_FLAGS -march=armv7-a -mtune=generic-armv7-a -mfpu=neon-vfpv4)
elseif(NOT EF_ARMV7_TUNE STREQUAL "")
  message(FATAL_ERROR "EF_ARMV7_TUNE must be k1, generic or empty")
endif()
message(STATUS "EF_ARMV7_TUNE='${EF_ARMV7_TUNE}' flags: ${EF_ARMV7_TUNE_FLAGS}")

set(QCOMMON_SRC
  ${EF}/qcommon/cm_load.c   ${EF}/qcommon/cm_patch.c  ${EF}/qcommon/cm_polylib.c
  ${EF}/qcommon/cm_test.c   ${EF}/qcommon/cm_trace.c
  ${EF}/qcommon/cmd.c       ${EF}/qcommon/common.c    ${EF}/qcommon/cvar.c
  ${EF}/qcommon/files.c     ${EF}/qcommon/md4.c       ${EF}/qcommon/md5.c
  ${EF}/qcommon/msg.c       ${EF}/qcommon/net_chan.c  ${EF}/qcommon/net_ip.c
  ${EF}/qcommon/huffman.c   ${EF}/qcommon/q_math.c    ${EF}/qcommon/q_shared.c
  ${EF}/qcommon/unzip.c     ${EF}/qcommon/ioapi.c     ${EF}/qcommon/puff.c
  ${EF}/qcommon/vm.c        ${EF}/qcommon/vm_interpreted.c)

# VM execution: armv7 has the proven SUSE JIT (vm_armv7l.c); arm64 has the
# Quake3e-derived JIT (vm_aarch64.c). Anything else -> interpreter.
if(CMAKE_ANDROID_ARCH_ABI STREQUAL "armeabi-v7a")
  list(APPEND QCOMMON_SRC ${EF}/qcommon/vm_armv7l.c)
  set(EF_VM_JIT TRUE)
elseif(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
  list(APPEND QCOMMON_SRC ${EF}/qcommon/vm_aarch64.c)
  set(EF_VM_JIT TRUE)
else()
  set(EF_VM_JIT FALSE)
endif()

set(SERVER_SRC
  ${EF}/server/sv_bot.c     ${EF}/server/sv_ccmds.c   ${EF}/server/sv_client.c
  ${EF}/server/sv_game.c    ${EF}/server/sv_init.c    ${EF}/server/sv_main.c
  ${EF}/server/sv_net_chan.c ${EF}/server/sv_snapshot.c ${EF}/server/sv_world.c)

file(GLOB BOTLIB_SRC ${EF}/botlib/*.c)

set(SDL_SRC
  ${EF}/sdl/sdl_input.c ${EF}/sdl/sdl_snd.c)

set(SYS_SRC
  ${EF}/sys/con_log.c ${EF}/sys/con_passive.c ${EF}/sys/sys_autoupdater.c ${EF}/sys/sys_unix.c)
# sys_main.c compiled separately so we can rename main -> SDL_main
set(SYS_MAIN ${EF}/sys/sys_main.c)

# ---- x86-64 host: the SSE inline-asm helpers ----
# q_shared.h's idx64 branch maps Q_ftol/Q_SnapVector/Q_VMftol to qftolsse/qsnapvectorsse/
# qvmftolsse (round-to-nearest, ELITEFORCE flavour) instead of the portable lrintf path.
# Those live in asm/ftola.c + asm/snapvector.c, which the ARM/Ndk builds never compile
# (the whole file is #if defined(__i386__) || defined(__x86_64__)). Upstream ioquake3
# adds exactly these two for x86_64; the .asm JIT files stay out (NO_VM_COMPILED).
if(NOT EF_PLATFORM STREQUAL "android" AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x86_64-.*)$")
  list(APPEND SYS_SRC ${EF}/asm/ftola.c ${EF}/asm/snapvector.c)
endif()

# ---- renderer: OpenGL ES 3.2 module selected at runtime by `cl_renderer` ----
#
# The renderer is not part of the client. It is a loadable module that
# CL_InitRef() dlopen()s (ioquake3's USE_RENDERER_DLOPEN machinery): the module
# fills a refexport_t from GetRefAPI() given the engine's refimport_t. The module
# target is defined at the end of this file.
file(GLOB RENDERCOMMON_SRC ${EF}/renderercommon/*.c)
file(GLOB RENDERER_GL1_SRC ${EF}/renderergl1/*.c)

# Shared code every renderer module needs (not reachable through refimport_t).
# q_shared.c/q_math.c provide the Com_*/Q_* helpers, the math and the string
# routines the tr_* sources call directly; ftola/snapvector are the x86-64
# inline-asm Q_ftol/Q_SnapVector implementations q_shared.h selects with idx64.
set(RENDERER_LIB_SRC
  ${EF}/qcommon/q_shared.c
  ${EF}/qcommon/q_math.c)
if(NOT EF_PLATFORM STREQUAL "android" AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x86_64-.*)$")
  list(APPEND RENDERER_LIB_SRC ${EF}/asm/ftola.c ${EF}/asm/snapvector.c)
endif()

# ---- bundled libs ----
file(GLOB ZLIB_SRC ${EF}/zlib/*.c)
file(GLOB JPEG_SRC ${EF}/jpeg-8c/*.c)


# ---- single-player game/cgame bridge (compiled vs the SP game headers + compat shim) ----
# efgame tree sits four levels up from this src/ dir (…/android-port-Single-Player/efgame).
# Was hardcoded to $HOME/… which breaks on any machine where the repo lives elsewhere;
# derive it relatively so the build is location-independent.
set(EFG ${CMAKE_CURRENT_SOURCE_DIR}/../../../../efgame)
add_library(sp_game_bridge STATIC
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/sp_bridge.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/sp_ui_bridge.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/sp_clink.c)
target_include_directories(sp_game_bridge PRIVATE
  ${EFG}/android ${EFG}/src/game ${EFG}/src/cgame ${EFG}/src/ui
  ${EFG}/src/client ${EFG}/src/renderer ${EFG}/src/qcommon
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp)
target_compile_options(sp_game_bridge PRIVATE
  -include ${EFG}/android/ef_android_compat.h -fno-threadsafe-statics -fcommon -w)
target_compile_definitions(sp_game_bridge PRIVATE NDEBUG)

# ---- target: libmain.so (Android) or voyagersp (Linux) — identical sources ----
set(EF_TARGET_SRC
  ${CLIENT_SRC} ${QCOMMON_SRC} ${SERVER_SRC} ${BOTLIB_SRC}
  ${SDL_SRC} ${SYS_SRC} ${SYS_MAIN}
  ${ZLIB_SRC} ${JPEG_SRC} ${LIBMAD_SRC}
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/sp_integration.c
  # Desktop retail-data importer (Android is a no-op stub: ImportActivity
  # owns that flow on the APK side).  Kept in the shared source list so both
  # targets always compile the same tree.
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/data_import.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp/bink_ff.c)

if(EF_PLATFORM STREQUAL "android")
  add_library(main SHARED ${EF_TARGET_SRC})
  set(EF_TARGET main)
  # Rename sys_main.c's main() to SDL_main() so SDLActivity's bootstrap calls it.
  set_source_files_properties(${SYS_MAIN} PROPERTIES COMPILE_DEFINITIONS "main=SDL_main")
  set(EF_ARCH_STRING "${CMAKE_ANDROID_ARCH_ABI}")
else()
  add_executable(voyagersp ${EF_TARGET_SRC})
  set(EF_TARGET voyagersp)
  set(EF_ARCH_STRING "x86_64")
  # Desktop: the binary lands in <build>/Release/ beside the game modules, the
  # layout the launcher script expects (same shape as Provenance EF2's).
  set_target_properties(voyagersp PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/Release)
endif()

target_include_directories(${EF_TARGET} PRIVATE
  ${EF} ${EF}/zlib ${EF}/jpeg-8c ${EF}/AL
  ${EF}/libmad-0.15.1b ${EF}/libmad-0.15.1b/include
  ${CMAKE_CURRENT_SOURCE_DIR}/../sp)

# SDL + FFmpeg headers: vendored (Android) or the system copies (Linux).
if(EF_PLATFORM STREQUAL "android")
  target_include_directories(${EF_TARGET} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../SDL/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../ffmpeg/include)
else()
  target_include_directories(${EF_TARGET} PRIVATE ${SDL2_INCLUDE_DIRS})
endif()

target_compile_definitions(${EF_TARGET} PRIVATE
  ELITEFORCE
  BOTLIB
  # MP3 voice-over: register the libmad-backed mp3 codec (snd_codec.c) and build
  # snd_codec_mp3.c against the vendored libmad (mad.h). FPM_64BIT = portable mode.
  USE_CODEC_MP3 USE_INTERNAL_MP3 FPM_64BIT
  $<$<NOT:$<BOOL:${EF_VM_JIT}>>:NO_VM_COMPILED>
  # The engine loads the renderer module by cl_renderer and never links it.
  USE_RENDERER_DLOPEN
  USE_FLEXIBLE_DISPLAY=1
  USE_OPENAL USE_OPENAL_DLOPEN
  PRODUCT_VERSION="1.40"
  ARCH_STRING="${EF_ARCH_STRING}"
  USE_LOCAL_HEADERS=1)

if(EF_PLATFORM STREQUAL "android")
  # Game data lives in the app's OBB directory (standard Android home for big
  # game data; accessible by the app without any storage permission).
  target_compile_definitions(${EF_TARGET} PRIVATE
    ANDROID_DATA_ROOT="/sdcard/Android/obb/com.voyager.efsp")
endif()

target_compile_options(${EF_TARGET} PRIVATE
  # Implicit declarations are errors: a function implicitly declared as int
  # whose real return type is float or a pointer makes callers read the wrong
  # register (an undeclared Q_atof in renderervk corrupted every parsed shader
  # value this way).
  -fno-strict-aliasing -fvisibility=hidden -Werror=implicit-function-declaration
  # Always optimize the engine even in debug APKs: the bytecode INTERPRETER
  # (NO_VM_COMPILED runs cgame/qagame every frame), q_math and the renderer
  # backend are murderously slow at -O0, which is the panning-lag bottleneck.
  -O2 -fomit-frame-pointer)
if(CMAKE_ANDROID_ARCH_ABI STREQUAL "armeabi-v7a")
  target_compile_options(${EF_TARGET} PRIVATE ${EF_ARMV7_TUNE_FLAGS})
endif()

if(EF_PLATFORM STREQUAL "android")
  find_library(GLES2_LIB GLESv2)
  find_library(GLES3_LIB GLESv3)
  find_library(LOG_LIB log)

  # FFmpeg (minimal: Bink video/audio only) for EF1 SP .bik movie playback.
  # --start-group avoids static-lib ordering issues; zlib symbols come from the
  # engine's own bundled zlib (do not also link system z -> duplicate symbols).
  # Per-ABI FFmpeg static libs: armv7 in ffmpeg/lib (build_ffmpeg_arm.sh), arm64 in
  # ffmpeg/lib64 (build_ffmpeg_arm64.sh). Headers (ffmpeg/include) are arch-independent.
  if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    set(FFLIB ${CMAKE_CURRENT_SOURCE_DIR}/../ffmpeg/lib64)
  else()
    set(FFLIB ${CMAKE_CURRENT_SOURCE_DIR}/../ffmpeg/lib)
  endif()
  set(FFMPEG_LIBS
    -Wl,--start-group
    ${FFLIB}/libavformat.a
    ${FFLIB}/libavcodec.a
    ${FFLIB}/libswscale.a
    ${FFLIB}/libavutil.a
    -Wl,--end-group)

  target_link_libraries(${EF_TARGET} sp_game_bridge SDL2 ${GLES3_LIB} ${GLES2_LIB} EGL ${LOG_LIB} ${log_lib} ${FFMPEG_LIBS} dl m)
else()
  # The renderer module loads OpenGL ES itself (SDL_GL_GetProcAddress), so the
  # client has no link-time GL dependency.
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(AVCODEC REQUIRED IMPORTED_TARGET
    libavformat libavcodec libswscale libavutil)

  target_link_libraries(${EF_TARGET} PRIVATE
    sp_game_bridge
    SDL2::SDL2
    PkgConfig::AVCODEC
    dl m pthread)

  # The SP game modules are dlopen'd by name ("libefgame.so") from the working
  # directory / LD_LIBRARY_PATH; keep the rpath to the build dir so a bare
  # ./voyagersp from Release/ finds them without an install step.
  set_target_properties(voyagersp PROPERTIES
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "$ORIGIN")
endif()

# ---------------------------------------------------------------------------
# Renderer module: OpenGL ES 3.2 (backend name "gles3")
#
# The client dlopen()s the module at CL_InitRef() from `cl_renderer`; it exports
# GetRefAPI(). The module is the lilium-voyager renderergl1 (fixed-function)
# front end plus renderergl1/es_compat.c, which emulates the fixed-function
# calls it makes on top of an OpenGL ES 3.x context, and renderergl1/es_glimp.c
# (SDL window + context). It never links the client: it compiles its own
# q_shared/q_math and the tr_subs.c Com_* shims.
#
#   Linux   : Release/renderer_gles3.so
#   Android : lib/<abi>/librenderer_gles3.so
# cl_renderer holds the bare backend name ("gles3"), never the file name.
# ---------------------------------------------------------------------------
add_library(renderer_gles3 SHARED
  ${RENDERER_GL1_SRC}
  ${RENDERCOMMON_SRC}
  ${RENDERER_LIB_SRC}
  ${EF}/qcommon/puff.c      # tr_image_png.c::R_LoadPNG uses the bundled inflate
  ${JPEG_SRC})              # tr_image_jpg.c links its own jpeg decoder copy

if(EF_PLATFORM STREQUAL "android")
  target_include_directories(renderer_gles3 PRIVATE
    ${EF} ${EF}/zlib ${EF}/jpeg-8c
    ${CMAKE_CURRENT_SOURCE_DIR}/../SDL/include)
else()
  target_include_directories(renderer_gles3 PRIVATE
    ${EF} ${EF}/zlib ${EF}/jpeg-8c ${SDL2_INCLUDE_DIRS})
endif()

target_compile_definitions(renderer_gles3 PRIVATE
  ELITEFORCE
  USE_RENDERER_DLOPEN
  USE_FLEXIBLE_DISPLAY=1
  USE_LOCAL_HEADERS=1
  PRODUCT_VERSION="1.40"
  ARCH_STRING="${EF_ARCH_STRING}")

# An implicit int declaration of a float- or pointer-returning helper
# miscompiles reads (the Q_atof white-fog bug), so make it an error.
target_compile_options(renderer_gles3 PRIVATE
  -fno-strict-aliasing -fvisibility=hidden
  -Werror=implicit-function-declaration
  -O2 -fomit-frame-pointer)
if(CMAKE_ANDROID_ARCH_ABI STREQUAL "armeabi-v7a")
  target_compile_options(renderer_gles3 PRIVATE ${EF_ARMV7_TUNE_FLAGS})
endif()

if(EF_PLATFORM STREQUAL "android")
  # AGP packages every SHARED target of this project into lib/<abi>/.
  set_target_properties(renderer_gles3 PROPERTIES PREFIX "lib")
  target_link_libraries(renderer_gles3 PRIVATE SDL2 m)
else()
  # Sys_LoadDll() resolves the bare file name against Sys_BinaryPath().
  set_target_properties(renderer_gles3 PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/Release)
  target_link_libraries(renderer_gles3 PRIVATE SDL2::SDL2 dl m pthread)
endif()
