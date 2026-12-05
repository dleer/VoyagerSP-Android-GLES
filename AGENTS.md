# Optimization Guidelines: Shield Tablet (Tegra K1) on Android 7.0

**Audience:** AI agents reviewing or changing game code in GitHub Actions workflows.
**Target:** NVIDIA Shield Tablet / Shield Tablet K1 (Cortex-A15 Tegra K1, 32-bit `armeabi-v7a`) running NVIDIA's Android 7.0 (API 24). Denver-based K1 devices are out of scope.

Read section 1 before acting on anything else. Sections 2 to 4 are the working rules. Detailed data lives in `docs/k1-reference.md` ("ref"); open only the part a diff touches.

---

## 1. How to use this document

### Workflow for a review

1. Run `python3 tools/k1_lint.py --root . --format github` (add `--changed-files <list>` on a PR). It applies the static rules in section 3 and prints GitHub annotations. Do not re-implement those patterns by hand.
2. Judge each hit: is it real, or test, tool, editor-only or commented-out code? Say so when it is.
3. For the rest of the diff, apply the checklist in section 4 that matches what changed. Report checklist items as **questions**, not defects.
4. Quote the number and its evidence level when you cite a measurement. Name the test (for example "phase 3, compression").

### Evidence levels

Every statement carries one of these levels. Your behavior depends on the level.

| Level | Meaning | What you may do |
|---|---|---|
| `verified-log` | Confirmed by an on-device dump: the OpenGL ES log or the Vulkan `vkjson` dump | Enforce. May fail a check. |
| `measured` | Measured on the tablet by the K1Bench app, on the Android 7.0 build `nvidia/sb_na_wf/shieldtablet:7.0/NRD90M/1928188_904.2811` | Treat as fact for this device and build. Enforce as a warning; never an `error` on its own. Quote the number with its test name. |
| `source-cited` | Supported by a source listed in ref section 5 | Enforce as a warning. May fail a check only if the rule says `error`. |
| `knowledge` | Author knowledge, not source-checked | Suggest only. Never fail a check or block a merge. |
| `estimate` | Arithmetic or heuristic | Mention as a hint. Never state it as fact. |
| `unverified` | Must be measured on the device | Do not assume either way. Ask for device data. |

### Caveats that apply to every measured number

- Cycle counts quoted below assume 2218.5 MHz (`estimate`).

### Where to look in the reference (open only what the diff needs)

| Diff touches | Open |
|---|---|
| GL extensions, texture formats, GPU limits | ref 2 (facts table), 2c phase 2 |
| Vulkan device, memory, queues, formats, swapchain | ref 2a, 2c phase 5 and 6 |
| CPU caches, TLB, PMU events, NEON/VFP, clusters | ref 2b, 2c phase 1 |
| Fill rate, blending, MSAA, compression, filtering | ref 2c phase 2 and 3, ref 3 (cost model) |
| Anything marked `unverified` | ref 4 (open items) |
| Where a claim comes from | ref 5 (sources) |

---

## 2. Platform facts you need most

Everything here is `verified-log` unless marked. Full tables: ref section 2.

**OpenGL ES**
- Driver reports **OpenGL ES 3.2**, "NVIDIA 361.00". `GL_ANDROID_extension_pack_es31a` is present. Use the log, not the datasheet (which says ES 3.1).
- Texture compression: DXT1/S3TC, ETC1, LATC, ASTC **LDR** only. No ASTC HDR. No BPTC in GL. ETC2 is core in ES 3.x with no extension string; confirm with a test texture (`knowledge`).
- Present: `GL_EXT_disjoint_timer_query`, `GL_NV_timer_query`, `GL_KHR_debug`, `GL_EXT_discard_framebuffer`, `GL_EXT_multi_draw_indirect`, `GL_EXT_base_instance`, `GL_NV_draw_instanced`, `GL_EXT_buffer_storage`, `GL_EXT_copy_image`, `GL_KHR_no_error`, `GL_OES_get_program_binary`, `GL_EXT_color_buffer_float`, `GL_EXT_color_buffer_half_float`.
- **Absent:** `QCOM_tiled_rendering`, `EXT_multisampled_render_to_texture` (1 and 2), `EXT_shader_framebuffer_fetch`.
- GPU is immediate-mode, not tile-based (`knowledge`). One SMX, 192 CUDA cores, four ROPs, 128 KB GPU L2 (`source-cited`). Busy clock about 852 MHz (`estimate`).

**Vulkan**
- **Vulkan 1.0.24 only.** Device extensions are exactly four: `VK_KHR_swapchain`, `VK_KHR_sampler_mirror_clamp_to_edge`, `VK_NV_dedicated_allocation`, `VK_NV_glsl_shader`. Instance extensions (`measured`): `VK_KHR_surface`, `VK_KHR_android_surface`, `VK_EXT_debug_report`. No layers. No `VK_EXT_debug_utils`.
- One queue family with 16 queues. One memory heap of about 1.28 GiB, four memory types. Select by property flags, never by index.
- Swapchain (`measured`): MAILBOX and FIFO only; `currentTransform` is ROTATE_90.
- `S8_UINT` is not supported as a format.

**CPU and system**
- Four Cortex-A15 r3p3 cores, 32 KB 2-way L1D with 64-byte lines, 2 MB shared L2. Only one CPU cluster is active at a time (four main cores, or the single companion core) per the datasheet (`source-cited`). All four cores stayed online in every phase 1 test (`measured`).
- `/proc/cpuinfo` and `AT_HWCAP` report `neon vfpv4 idiva idivt vfpd32` (`measured`). VFP vector mode is not supported.
- 2 GB RAM shared by CPU and GPU; 1920x1200 display (about 2.3 million pixels); 16.7 ms frame budget at 60 Hz (`estimate`; confirm the refresh rate on the device).
- CPU clock range 51 to 2218.5 MHz in 21 steps, `interactive` governor (`measured`).

---

## 3. Static rules (run by `tools/k1_lint.py`)

The script holds the patterns, file globs, evidence levels and messages. It prints one annotation per hit:
`::warning file=<path>,line=<n>,title=<ID> [<evidence>]::<message>`

| ID | Looks for | Evidence | Severity |
|---|---|---|---|
| K1-ABI-001 | `-mfloat-abi=hard` in build files | `knowledge` | warning |
| K1-CUDA-001 | `__ldg(` in CUDA sources | `source-cited` | warning |
| K1-GL-001 | `texture_compression_astc_hdr` | `verified-log` | **error** |
| K1-GL-002 | Absent GL extensions (tiled rendering, framebuffer fetch, MSAA render-to-texture) | `verified-log` | warning |
| K1-GL-003 | `glReadPixels(` | `knowledge` | warning |
| K1-GL-004 | `glFinish(` | `knowledge` | warning |
| K1-GL-005 | `glProgramBinary(` | `knowledge` | notice |
| K1-PACE-001 | `eglSwapInterval(..., 0)` | `source-cited` | warning |
| K1-RT-001 | `GL_RGBA16F` | `measured` | notice |
| K1-VK-001 | `VK_FORMAT_R5G6B5_UNORM_PACK16` | `measured` | notice |
| K1-VK-002 | `VK_FORMAT_S8_UINT` | `verified-log` | warning |
| K1-VK-003 | `VK_GOOGLE_display_timing` | `verified-log` | warning |
| K1-VK-004 | Extensions not in the device list (maintenance, debug_marker, dedicated_allocation, push_descriptor, incremental_present) | `verified-log` | warning |
| K1-VK-005 | Vulkan 1.1+ API version | `verified-log` | warning |
| K1-VK-006 | `vkCreatePipelineCache(` | `knowledge` | notice |
| K1-VK-007 | `timestampPeriod` | `measured` | warning |
| K1-VK-008 | `vkAllocateMemory(` | `measured` | notice |
| K1-VK-009 | `VK_COMMAND_BUFFER_LEVEL_SECONDARY` | `measured` | notice |
| K1-VK-010 | FP64 (`shaderFloat64`, `double`, `dvec`) | `measured` | notice |
| K1-CPU-001 | `-mfpu=neon` without `-vfpv4` | `measured` | notice |
| K1-CPU-002 | `sched_setaffinity` / `pthread_setaffinity_np` | `source-cited` | notice |
| K1-CPU-003 | `__builtin_prefetch(` | `source-cited` | notice |
| K1-CPU-004 | `__attribute__((packed))` / `#pragma pack` | `source-cited` | notice |

**Rule discipline:** only `verified-log` and `source-cited` rules may use severity `error`, and only K1-GL-001 currently does. A hit is a prompt for review, not proof of a defect. When you change a rule, change it in `tools/k1_lint.py` and in this table together.

---

## 4. Review checklist for code changes

Apply the sections that match the diff. Each item needs human or device judgment, so ask it as a question. All numbers are `measured` unless tagged otherwise; where, see ref section 2c.

### Rendering
- Is the frame loop free of `glReadPixels`, `glFinish` and per-frame shader compiles or program links? (`knowledge`)
- Do unread FBOs (depth, MSAA) call `glInvalidateFramebuffer`? It saved nothing measurable on this GPU. Keep it for tile-based GPUs; do not count it as a K1 optimization.
- Is MSAA a multisampled renderbuffer plus resolve blit (render-to-texture MSAA is absent)? At 1920x1200, 4x MSAA added about 2.9 ms per frame, of which the resolve was 2.2 ms. Time it against post-process AA or a lower render resolution.
- Are full-screen blended passes counted? An opaque RGBA8 layer costs 0.68 ms. A blended layer of real (incompressible) content costs 1.39 ms, so about 12 fit in a 60 Hz frame with nothing else. Flat colors blend almost free because of frame-buffer compression, so test with representative content.
- Are opaque draws ordered front to back (or depth pre-passed for costly shaders)? Front to back was 15x faster than back to front with a costly shader. Reduce overdraw before micro-optimizing shaders.
- Are draws batched? CPU cost is about 0.45 µs per draw, 0.83 µs with a uniform update. Instancing (`GL_NV_draw_instanced`) or `glMultiDrawArraysIndirectEXT` removes nearly all of it. Changing program every draw cost about 7.7 µs of CPU per switch (phase 6), so sort by program.
- Are texture formats chosen for quality and APK size, and checked against the extension string or a test load? Compressed formats sampled 1.6 to 3.4x faster than RGBA8. ASTC 4x4 was about 50% slower than ETC2 at 1:1 (random content), so at 8 bpp prefer ETC2 RGBA8 + EAC and use ASTC for larger blocks.
- Does shader code rely on `mediump` or `lowp` for speed? Both compute as FP32 at the same speed here. Keep the qualifiers for other GPUs, but expect no gain, and do not rely on reduced-precision overflow, rounding or clamping.
- Does every frame, and every reused render target, start with `glClear` (a scissored clear is fine)? Over old content, compression stays off: a flat layer cost 1.10 ms instead of 0.70, and `glInvalidateFramebuffer` alone did not help.
- Is content in blended or re-sampled targets smooth across 4x4-pixel blocks, in every channel including alpha? Flat areas, gradients and noise up to 8 levels blend almost free. Detail at 1 to 2 pixel scale, or noise in any single channel, costs 2x. Keep dithering and grain to about ±4 codes, or apply them in the last pass.
- Do minified textures have mipmaps, and is anisotropy capped at 2x to 4x? Minifying 4x without mips was 12x slower. On a steep floor each anisotropy doubling added about 0.8 to 1.2 ms per full-screen pass (16x cost 4.2x trilinear). Avoid RGBA16F for heavily sampled textures (about 2x RGBA8).
- Does the CPU stream large buffers (memcpy, decompression, skinning) while the GPU runs a bandwidth-heavy pass? That slowed such a pass by 30 to 37%. Schedule streaming away from fill-heavy passes.
- Is `GL_KHR_no_error` used only in release builds, on a context created through EGL, after validating with errors enabled? (Needs `EGL_KHR_create_context_no_error`, `unverified`.)
- Are linked programs cached with `glGetProgramBinary`? Cold compile and link took 7.5 to 13.6 ms per program; loading the binary took 0.2 to 0.35 ms (phase 6). Include `GL_VERSION`, `GL_RENDERER` and the build fingerprint in the cache key.
- Does shader code depend on denormals or on `log` precision near 1.0? Denormals flush to zero, and `log` error exceeds the ES bound there (both APIs).

### Vulkan (apply when the code uses Vulkan)
- Is Vulkan the right API here? Identical shaders ran about 35% slower in Vulkan when ALU-bound (GL 238 GFLOPS vs 144 to 157), and pixel work was no faster (phase 6). Choose Vulkan when draw-call CPU cost is the measured bottleneck (2.6 to 11x cheaper per draw) and shaders are light. Time the real shaders in both APIs first.
- Does the app request Vulkan 1.0 and enable only extensions that enumeration reports? Everything beyond the four device extensions needs a runtime check and a fallback.
- Are memory types chosen by property flags and by use? GPU-only data: device-local. Per-frame CPU uploads: host-coherent, written sequentially, **never read by the CPU** (0.14 GB/s). CPU readback or large CPU-built data: host-cached with flush and invalidate in multiples of `nonCoherentAtomSize` (64); without them 80 to 92% of values were wrong. The cached type is 30% slower for the GPU.
- Is GPU memory suballocated from large blocks and kept well under about 400 MB in total? Each small allocation used about 74 KB of RAM, and Android killed the app at a 384 MB allocation with about 645 MB free. Do not rely on `maxMemoryAllocationCount`.
- Are staging buffers persistent? A fresh 32 MB staging buffer per transfer made readback 6x slower than GL's mapped read.
- Are render-target formats checked with `vkGetPhysicalDeviceFormatProperties`? R5G6B5, RGBA16F and B10G11R11 UFLOAT report attachment support at runtime. Depth-stencil choices must avoid `S8_UINT`.
- Load and store ops: DONT_CARE saved nothing over LOAD here; CLEAR costs about 0.22 ms for color + D24S8 at 1920x1200. Keep DONT_CARE for portability, not as a K1 gain. Clear compressed targets at frame start.
- Is MSAA limited to 1/2/4/8 samples and its resolve timed? 4x cost about 2.2 to 2.3 ms over no MSAA with incompressible content. A resolve attachment and `vkCmdResolveImage` cost the same.
- Is GPU time measured with a calibrated timestamp period? The driver reports 3 ns; the real value is about 2.606 ns (a 384 MHz counter), so raw x 3 overstates by 15%.
- Is the pipeline cache validated against `pipelineCacheUUID` and driver version, and discarded on mismatch? A cached pipeline took 0.3 to 0.5 ms against 6 to 16 ms cold.
- Are draws sorted by pipeline? Each pipeline change costs about 0.7 µs of GPU front-end time, and frequent changes moved about 3 ms into `vkQueueSubmit` per 10,000 draws.
- Is per-draw data passed with dynamic UBO offsets rather than push constants? Push constants cost 0.31 µs of GPU per draw, dynamic offsets 0.14.
- Is recording done inline on one thread unless profiling shows a gain? Secondary command buffers on 4 threads were no faster than inline and cost 45% more GPU time per draw (K1-VK-009).
- Does shader code avoid 16-bit integers, storage-image reads without a declared format, and sparse residency (all unsupported)? Is FP64 and int64 kept out of hot paths (about 12 GFLOPS and 11 Gops/s)?
- Does the code assume the 16 queues run in parallel? They serialize. Put independent compute in one command buffer and omit unnecessary barriers: dispatches without a barrier did overlap.
- Does the swapchain use FIFO (or MAILBOX deliberately) and handle `currentTransform` = ROTATE_90? FIFO paced 60 Hz cleanly (59.9 fps). The cost of IDENTITY is `unverified`.
- Do shaders rely on bit-identical results between GL and Vulkan? Compute math matched exactly; vertex math did not.
- Do not rely on debug labels appearing in captures: `VK_EXT_debug_marker` and `VK_EXT_debug_utils` are absent; only `VK_EXT_debug_report` exists.

### CPU and data layout (Cortex-A15)
- Is the hot working set sized for a 32 KB, 2-way L1D (`source-cited`)? Loop tiling and interchange are ARM's first-line advice. Require L1D and L2 refill counts before and after.
- Are fields a hot loop touches grouped into the same 64-byte lines, with rarely used fields split out? (`source-cited`)
- Do many hot buffers or rows share the same offset within a 4 KB page (page-aligned buffers, 4 KB-multiple strides) and get accessed in lockstep? They compete for 4 L1 sets (8 lines). Offsetting each buffer by 64 bytes removed the slowdown. A 16 KB stride is not specially bad.
- Are per-thread counters, queues and locks padded and aligned to 64 bytes? Atomics on one shared line were 8.9x slower with 4 threads (133 vs 15 ns per op). STREX failures (PMU event 0x6E) point at contention.
- Does a loop touch many distinct 4 KB pages per iteration? L1 data TLBs cover 128 KB each, the L2 TLB 2 MB (arithmetic). Locality is the main lever. Do not assume huge-page support (`unverified`).
- Do speed-oriented changes inflate hot code (aggressive inlining, unrolling)? Compare `-O2`, `-O3` and `-Os` for the CPU-bound module (`source-cited`). Use `__builtin_expect` only with branch-mispredict data.
- Does CPU work compete for memory bandwidth with the GPU? Test with and without it.
- Is memory-bound CPU work split across more than two threads? DRAM reads reached about 4.5 GB/s with 2 threads and no more with 4; memcpy got slightly slower. Extra threads help compute-bound work, not streaming.
- Do not rewrite loops globally for count-down termination or 32-bit counters (`estimate`). Apply only inside a profiled hot loop.
- Do not add VFP vector-mode code or inline assembly that relies on it (not supported on the A15).
- PMU: measure no more than six events per run. Whether non-root `simpleperf` or `perf` can read the PMU on this build is `unverified`. Event list and derived metrics: ref 2b.

### Frame pacing and threading
- Is the frame rate capped deliberately (30 or 60), with the budget stated (16.7 ms or 33.3 ms)? Confirm the real refresh rate with a runtime probe.
- Does the code assume more than four cores, or a usable companion core? Size worker pools for at most four. Compute scaled 3.99x on 4 threads and nothing past 4. Treat a cluster switch mid-session as a possible cause of frame-time spikes.
- Does the render or audio thread use `Process.setThreadPriority` rather than hard CPU affinity?
- Does the frame loop allocate managed objects per frame? Keep it native and pooled.
- Prefer vsync enabled.

### Build
- Target `armeabi-v7a` with `-mcpu=cortex-a15 -mfloat-abi=softfp` (`knowledge`). For a K1-only build add `-mfpu=neon-vfpv4`. The two flags do different jobs: `-mfpu=neon-vfpv4` gives `vfma` (14 to 29% faster on float kernels) and `-mcpu=cortex-a15` gives `sdiv` (7.7x on integer divide). Either alone leaves the other benefit out. That code faults on devices without VFPv4 or IDIV, so keep it in a K1 variant or select the library at runtime. Check the disassembly for `vfma` and `sdiv` before claiming a benefit.
- This repo's builds: the `Android ARMv7` workflow produces a `k1` variant (`-mcpu=cortex-a15 -mfpu=neon-vfpv4 -mhwdiv=arm,thumb`) and a `generic` variant for newer cores (see README, "Build"). `-mhwdiv` is explicit because the NDK passes `-march=armv7-a` first and its clang 14 did not enable hardware divide from `-mcpu` alone in that case (`unverified` as the cause; the explicit flag is what CI builds). The code-level NEON path in `RB_CalcDiffuseColor` is guarded by `__ARM_NEON`, so builds without `-PtuneArmv7` keep the scalar loop.
- NEON is optional on the A15 and confirmed on the K1 series. Detect it at runtime (NDK `cpufeatures` or `/proc/cpuinfo`) and keep a scalar fallback. NEON was 3 to 5x faster than scalar VFP on float loops.
- To help auto-vectorization, use `__restrict` and trip counts that are multiples of four or eight; read the compiler's vectorization report.

### Memory
- Are texture and buffer budgets tied to `ActivityManager.getMemoryClass()` and, on Vulkan, to the reported heap size (about 1.28 GiB)? Does the app implement `onTrimMemory`? GPU memory is system RAM: the low-memory killer ended the app at a 384 MB allocation. GL `glBufferData` defers the commit to first use, so the cost shows up later.
- Is asset loading kept off the render and UI threads?

### CUDA (only if present)
- Do not assume `__ldg` (documented for compute capability 3.5 only). Check generated SASS before using `-Xptxas -dlcm=cg`.
- One SMX makes occupancy and register pressure matter. Read limits from the device. Bank-conflict padding needs profiler evidence.
- Confirm a CUDA runtime exists on the target image before adding a dependency (`unverified`).
