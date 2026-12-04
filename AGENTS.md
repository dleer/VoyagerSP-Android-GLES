# Optimization Guidelines: Shield Tablet (Tegra K1) on Android 7.0

**Audience:** AI agents reviewing or changing game code in GitHub Actions workflows.
**Target:** NVIDIA Shield Tablet / Shield Tablet K1 (Cortex-A15 Tegra K1, 32-bit `armeabi-v7a`) running NVIDIA's Android 7.0 (API 24). Denver-based K1 devices are out of scope.

Read sections 1 and 2 before acting on anything else.

---

## 1. How to use this document

### Evidence levels

Every statement here carries one of these levels. Your behavior depends on the level.

| Level | Meaning | What you may do |
|---|---|---|
| `verified-log` | Confirmed by the OpenGL ES dump captured on the tablet | Enforce. May fail a check. |
| `source-cited` | Supported by a source in section 10 | Enforce as a warning. May fail a check only if the rule says `error`. |
| `knowledge` | Author knowledge, not source-checked | Suggest only. Never fail a check or block a merge. |
| `estimate` | Arithmetic or heuristic | Mention as a hint. Never state it as fact. |
| `unverified` | Must be measured on the device | Do not assume either way. Ask for device data. |

### Hard rules for agents

1. **Never claim a performance gain without device data.** Hosted runners and emulators say nothing about GK20A bandwidth, throttling, or frame time. Say "this may reduce X; measure on device" instead.
2. **Never present an `estimate`, `knowledge` or `unverified` item as a requirement.**
3. **Do not change image quality or resolution on your own.** Render resolution, MSAA, texture format and precision changes are trade-offs. Propose them with measurements and let a human decide.
4. **Do not touch clocks, governors, fans or thermal settings.** Shipping code must not depend on root. In test workflows, log these values; never set them.
5. **Do not widen workflow permissions or triggers.** Section 7 lists the constraints.
6. **When evidence conflicts with this document, trust the newer device data and say so in your report.**

---

## 2. Verified platform facts

| Fact | Evidence |
|---|---|
| Driver reports **OpenGL ES 3.2**, "NVIDIA 361.00"; `GL_ANDROID_extension_pack_es31a` is present | `verified-log` |
| Texture compression listed: DXT1/S3TC (EXT and NV), ETC1, LATC, ASTC **LDR** (plus sliced 3D). No ASTC HDR extension | `verified-log` |
| ETC2 has no extension string because it is core in ES 3.x. Confirm by loading a test texture | `knowledge` |
| Present: `GL_EXT_disjoint_timer_query`, `GL_NV_timer_query` | `verified-log` |
| Present: `GL_EXT_discard_framebuffer`, `GL_KHR_debug`, `GL_EXT_debug_marker`, `GL_EXT_debug_label` | `verified-log` |
| Present: `GL_EXT_multi_draw_indirect`, `GL_EXT_base_instance`, `GL_EXT_draw_elements_base_vertex`, `GL_NV_draw_instanced`, `GL_EXT_buffer_storage`, `GL_EXT_copy_image`, `GL_NV_copy_image` | `verified-log` |
| Present: `GL_KHR_no_error`, `GL_OES_get_program_binary` | `verified-log` |
| Present: `GL_EXT_color_buffer_float`, `GL_EXT_color_buffer_half_float`, `GL_EXT_float_blend`, `GL_NV_packed_float` | `verified-log` |
| Absent: `QCOM_tiled_rendering`, `EXT_multisampled_render_to_texture` (1 and 2), `EXT_shader_framebuffer_fetch` | `verified-log` |
| GPU is immediate-mode, not tile-based (Kepler lineage; the absent extensions are consistent with it) | `knowledge` |
| GK20A: compute capability 3.2, one SMX, 192 cores, 8 texture units, 4 ROPs; FP64 is 1/24 of FP32 | `source-cited` |
| K1 has delta-encoded color compression plus on-chip Z-cull, early Z and Z compression | `source-cited` |
| Vulkan is supported on all Shield Tablet products | `source-cited` |
| NDK Choreographer (C++) is available from API 24 | `source-cited` |
| Android 7.0 sustained-performance mode exists, but only works if the OEM implemented it | `source-cited` |
| 2 GB RAM shared by CPU and GPU; 1920x1200 display | `source-cited` |
| CUDA: `__ldg` is documented only for compute capability 3.5 | `source-cited` |

**Not covered by the log (treat as `unverified`):** EGL extensions (including `EGL_ANDROID_presentation_time` and `EGL_KHR_create_context_no_error`), GL limits, Vulkan limits, refresh rate, clocks, memory bandwidth, thermal behavior, NVIDIA's sustained-performance support, `tegrastats` and `dumpsys SurfaceFlinger --latency` availability, and CUDA runtime presence on the production image.

---

## 3. Static rules (checkable on hosted runners)

Search the repository with these patterns. File globs are suggestions; adapt them to the project layout. Report each hit with file, line, rule ID and evidence level.

| ID | Pattern | Files | Evidence | Severity | Action |
|---|---|---|---|---|---|
| K1-ABI-001 | `-mfloat-abi=hard` | build files (`CMakeLists.txt`, `*.cmake`, `Android.mk`, `Application.mk`, `*.gradle`, `*.gradle.kts`) | `knowledge` | warning | Android `armeabi-v7a` uses softfp. Suggest `-mfloat-abi=softfp`. |
| K1-CUDA-001 | `\b__ldg\s*\(` | `*.cu`, `*.cuh` | `source-cited` | warning | Documented for CC 3.5 only. Ask the author to check generated SASS. |
| K1-GL-001 | `texture_compression_astc_hdr` | C/C++/Java/Kotlin sources | `verified-log` | **error** | Log lists ASTC LDR only. Do not ship HDR ASTC or require this extension. |
| K1-GL-002 | `QCOM_tiled_rendering\|EXT_shader_framebuffer_fetch\|EXT_multisampled_render_to_texture\|ARM_shader_framebuffer_fetch` | sources and shaders | `verified-log` | warning | Absent here. Require a runtime extension check and a fallback. |
| K1-GL-003 | `\bglReadPixels\s*\(` | C/C++ | `knowledge` | warning | Can stall the pipeline. Confirm it is off the per-frame path or use a PBO. |
| K1-GL-004 | `\bglFinish\s*\(` | C/C++ | `knowledge` | warning | Blocks until the GPU is idle. Remove from the frame loop unless measured. |
| K1-PACE-001 | `eglSwapInterval\s*\([^,]+,\s*0\s*\)` | C/C++ | `source-cited` | warning | Uncapped submission adds latency. Cap deliberately or use frame pacing. |
| K1-RT-001 | `GL_RGBA16F` | C/C++ | `estimate` | notice | 64 bpp vs 32 bpp doubles per-pass bandwidth. Suggest comparing R11F_G11F_B10F and timing the pass. |
| K1-GL-005 | `\bglProgramBinary\s*\(` | C/C++ | `knowledge` | notice | Cache key should include `GL_VERSION`, `GL_RENDERER` and build fingerprint; OTA updates can invalidate binaries. |

**Rule discipline:** only `verified-log` and `source-cited` rules may use severity `error`, and only K1-GL-001 currently does. Patterns are heuristics, so a hit is a prompt for review, not proof of a defect. Say when a hit sits in test, tool or editor-only code.

**Format annotations for GitHub** as `::warning file=<path>,line=<n>,title=<ID> [<evidence>]::<message>` so they appear inline on the PR.

---

## 4. Review checklist for code changes

Apply the relevant section. These items need human or device judgment, so report them as questions, not defects.

### Rendering
- Is the frame loop free of `glReadPixels`, `glFinish` and per-frame shader compiles or program links?
- For FBOs the code will not read again (depth, MSAA), is `glInvalidateFramebuffer` called? (`knowledge`; core in ES 3.x, and `GL_EXT_discard_framebuffer` is also present.)
- Is MSAA implemented as a multisampled renderbuffer plus resolve blit? `EXT_multisampled_render_to_texture` is absent, so the cost of the resolve should be timed against post-process AA.
- Are full-screen blended passes counted? A 1920x1200 frame is about 2.3 million pixels; an uncompressed RGBA8 full-screen write is about 9.2 MB (`estimate`). Each extra layer adds that again.
- Are opaque draws ordered front to back, and is overdraw reduced before shaders are micro-optimized?
- Are draws batched, or could `GL_EXT_multi_draw_indirect`, `GL_EXT_base_instance` or `GL_NV_draw_instanced` reduce call count? CPU driver time matters on the A15. Require a benchmark for any change.
- Are texture formats chosen for quality and APK size (DXT1 at 4 bpp, ETC1/ETC2, ASTC LDR)? Is the format checked against the extension string or a test load at runtime?
- Is `GL_KHR_no_error` used only in release builds, on a context created through EGL, after validating with errors enabled? (Requires `EGL_KHR_create_context_no_error`, which is `unverified` here.)

### Frame pacing and threading
- Is the frame rate capped deliberately (30 or 60), with the budget stated (16.7 ms or 33.3 ms at 60 Hz)? Confirm the actual refresh rate with a runtime probe.
- Does it use NDK Choreographer (API 24+) or Swappy? Swappy needs `EGL_ANDROID_presentation_time`; confirm it in the EGL extension string first.
- Does the code assume the companion core is usable for game threads? Do not assume it. Worker counts above three or four need p99 frame-time evidence.
- Does the render or audio thread use `Process.setThreadPriority` rather than hard CPU affinity?
- Does the frame loop allocate managed objects per frame? Keep it native and pooled.

### Build
- Target `armeabi-v7a` with `-mcpu=cortex-a15 -mfpu=neon-vfpv4 -mfloat-abi=softfp` (`knowledge`). If one APK serves several devices, NEON should be detected at runtime with `cpufeatures`.
- NEON intrinsics should replace compiler auto-vectorization only when profiling identifies a hot loop. No verified NEON speedup figure exists for this device.

### Memory
- Are texture and buffer budgets tied to `ActivityManager.getMemoryClass()`? Does the app implement `onTrimMemory`?
- Is asset loading kept off the render and UI threads?

### Lifecycle
- Does the game handle Nougat multi-window (`onMultiWindowModeChanged`, surface resize, pause when unfocused) or declare itself non-resizable?
- Are GL or Vulkan resources recreated correctly after pause/resume, rotation and surface loss?

### CUDA (only if present)
- Do not assume `__ldg`. Check generated SASS before using `-Xptxas -dlcm=cg`; watch `l1_cache_global_hit_rate`.
- One SMX makes occupancy and register pressure matter. Read limits from the device instead of hard-coding them. Padding for bank conflicts needs profiler evidence.
- Confirm a CUDA runtime exists on the target image before adding a dependency (`unverified`).

---

## 5. Device-only checks (cannot run on hosted runners)

These need a Shield Tablet attached to a **self-hosted** runner. If no such runner exists, say that the item is unchecked. Do not infer results.

**Startup probe.** The app should write these to a JSON file at startup:
- `GL_VENDOR`, `GL_RENDERER`, `GL_VERSION`, full extension list
- `GL_MAX_TEXTURE_SIZE`, `GL_MAX_COMPUTE_SHARED_MEMORY_SIZE`, work-group and uniform/attribute limits
- `eglQueryString(EGL_EXTENSIONS)`
- Vulkan device properties and limits
- Supported display modes and the active refresh rate
- `Window.isSustainedPerformanceModeSupported()`
- `ActivityManager.getMemoryClass()`
- `Build.FINGERPRINT`

**Probe diff.** Compare the probe against the section 2 facts. Flag any `GL_VERSION` change, any extension in the verified-present list that is missing, and any verified-absent extension that appears. A change usually means a driver or firmware update; report it and ask for a refreshed baseline.

**Per-pass GPU timing.** Wrap each pass in a `GL_EXT_disjoint_timer_query` query and read results one or two frames late. Log per-pass GPU milliseconds beside CPU frame time.

**Soak test.** Run at least 30 minutes after warm-up. Record frame times (ms per frame), temperature samples and battery/charging state.

---

## 6. Measurement protocol and reporting

- At least 10 runs after warm-up, at fixed ambient temperature and the same charging state, with a cooldown between runs.
- Report median, p95 and p99 frame time and the run count, not just the mean.
- Detect throttling by comparing p95 of the last third of a soak run with the first third; a rising p95 indicates thermal drift. (Newer thermal-status APIs do not exist on API 24.)
- Compare against a stored baseline using a tolerance band, not absolute thresholds. Tablet benchmarks are noisy, so a single out-of-band run should trigger a rerun, not a failure.
- If `isSustainedPerformanceModeSupported()` is true, compare 30-minute results with `Window.setSustainedPerformanceMode(true)` on and off before recommending it.

### Report template (PR comment)

```
Static checks: <n> error, <n> warning, <n> notice
- <ID> [<evidence>] <file>:<line> — <one-line reason>

Device checks: <ran on self-hosted tablet | not run>
- Probe diff: <no change | changes listed>
- Frame time (median / p95 / p99 ms): <values> over <n> runs, baseline <values>
- Throttling drift (p95 last third vs first): <value>

Needs a human decision:
- <quality or resolution trade-off, with measurements>

Unverified items this change depends on:
- <item>
```

---

## 7. GitHub Actions constraints

- **Hosted runners** (`ubuntu-latest`) may run: static rule checks, NDK/Gradle builds for `armeabi-v7a`, and PR review against section 4. Nothing else in this document can be confirmed there.
- **Self-hosted tablet runner:** run device checks only from `workflow_dispatch` or `schedule`. Never trigger them from `pull_request` events on forks, because fork code could run on the attached machine.
- Give workflows the minimum `permissions` (typically `contents: read`; add `pull-requests: write` only if posting comments). Use a `concurrency` group so two jobs never share the device, and set `timeout-minutes`.
- Before a device run, record `adb shell dumpsys battery`, screen brightness and the thermal-zone temperatures you can read (`/sys/class/thermal/*/temp`, readability on this image is `unverified`). Keep the screen awake and fix brightness. Allow a cooldown between runs.
- Upload raw probe JSON, frame-time files and logs as workflow artifacts so reviewers can inspect them.
- Do not let an agent modify workflow files, runner labels or secrets as a side effect of an optimization change. Propose such edits separately for human approval.

---

## 8. Cost model (arithmetic only)

| Quantity | Value | Evidence |
|---|---|---|
| Pixels per 1920x1200 frame | about 2.3 million | `estimate` |
| One full-screen layer at 60 FPS | about 138 million pixels/s | `estimate` |
| Uncompressed RGBA8 full-screen write | about 9.2 MB | `estimate` |
| Blended full-screen layer (read + write) at 60 FPS | about 1.1 GB/s before compression and texture reads | `estimate` |
| 1280x800 render surface vs native | about 44% of the pixels | `estimate` |
| DXT1 vs RGBA16F storage | 4 bpp vs 64 bpp, 16x nominal footprint | arithmetic |
| RGB565 vs RGBA8888 | 16 bpp vs 32 bpp | arithmetic |

Overdraw tends to hit bandwidth before the 4-ROP limit. These numbers set expectations for where to look; they do not predict results.

---

## 9. Open items: do not assume

- EGL extension support: presentation time, no-error context
- GL and Vulkan limits
- Display refresh rate
- NVIDIA's sustained-performance implementation
- `tegrastats` and `dumpsys SurfaceFlinger --latency` availability on this image
- CUDA runtime on the production image
- Tegra Graphics Debugger compatibility with Nougat
- Real GPU clocks, memory bandwidth and thermal behavior under load
- Whether `mediump` is faster on K1 (no source found)
- Differences between the original Shield Tablet and the Shield Tablet K1

---

## 10. Sources

- NVIDIA Shield developer OS images (Vulkan support): https://developer.nvidia.com/shield-developer-os-images
- AnandTech, Android 7.0 for Shield Tablet: https://anandtech.com/print/11119/nvidia-releases-android-70-update-for-shield-tablet
- ComputerBase, Shield Tablet K1 Android 7.0: https://www.computerbase.de/2017-02/nvidia-shield-tablet-k1-android-7.0-nougat/
- AnandTech, Tegra K1 GPU: https://at-web1.www.anandtech.com/show/7622/nvidia-tegra-k1/3
- Tom's Hardware, Tegra K1 in depth: https://www.tomshardware.com/reviews/tegra-k1-kepler-project-denver,3718-4.html
- NVIDIA Tegra K1 whitepaper: https://techpowerup.com/gpu-specs/docs/nvidia-tegra-k1-architecture.pdf
- NVIDIA Kepler Tuning Guide: https://docs.nvidia.com/cuda/archive/11.4.2/kepler-tuning-guide/index.html
- NVIDIA developer forum, SM 3.2 specs: https://forums.developer.nvidia.com/t/sm-3-2-specs/33662
- NVIDIA, Memory Statistics - Global (`__ldg` availability): https://docs.nvidia.com/gameworks/content/developertools/desktop/analysis/report/cudaexperiments/kernellevel/memorystatisticsglobal.htm
- Android Open Source Project, Performance management: https://source.android.com/docs/core/power/performance
- Android Developers, Frame Pacing library: https://developer.android.com/games/sdk/frame-pacing
- NVIDIA, Tegra Android Development Pack 3.0r2 release notes: https://docs.nvidia.com/gameworks/content/developertools/mobile/tadp_v3_0r2/tadp_release_notes.htm
- On-device OpenGL ES log supplied by the project owner (all `verified-log` items)
