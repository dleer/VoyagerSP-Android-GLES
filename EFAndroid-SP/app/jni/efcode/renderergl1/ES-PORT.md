# OpenGL ES 3.x renderer (renderergl1 + ES shim)

The only renderer module (`librenderer_gles3.so`, backend name `gles3`). It is
the fixed-function OpenGL 1.x renderer from clover-moe/lilium-voyager
(`renderergl1`, commit 51fccb9b) running on OpenGL ES 3.x through a small
emulation layer. The earlier Vulkan and hand-written GLES3 renderers were removed.

## Files

- `es_compat.c/.h`: points the `qgl*` function pointers at real ES entry points
  or emulation. One `#version 300 es` shader program emulates the fixed-function
  state the renderer uses (MVP, two texture units with MODULATE/REPLACE/DECAL/ADD,
  alpha test, one user clip plane). Client arrays and immediate mode are streamed
  into buffers; QUADS become triangles, POLYGON a triangle fan. Cvar `r_esStream`
  (latched) selects how: `0` orphans the VBO/IBO on every draw (original behaviour),
  `1` uses ring buffers with `glBufferSubData`, `2` (default) interleaves
  pos/colour/tc0/tc1 into 32-byte vertices written straight into persistently mapped
  buffers (`GL_EXT_buffer_storage`: three 8 MB vertex / 2 MB index segments, one per
  frame in flight, each guarded by a fence; one VAO with the layout set once, 32-bit
  indices with the vertex base added). Draws it cannot express this way (other array
  types, a full segment) fall back to the `glBufferSubData` path. `r_esRing` is gone.
- Render scale (`r_renderScale`, `ESC_BeginFrame`/`ESC_EndFrame`, called from
  `RB_DrawBuffer`/`RB_SwapBuffers`): when below 0.99 the frame is rendered into an
  RGBA8 + DEPTH24_STENCIL8 FBO and blitted (linear) to the screen at swap. Viewport and
  scissor calls are scaled inside the shim so the engine keeps working in screen pixels;
  `glReadPixels` of the colour buffer resolves first.
- `es_glimp.c`: SDL window and ES 3.2 context, `glConfig` fill, `GLimp_*` exports.
- `tr_init.c`/`tr_backend.c`: EF additions (`RequestSaveThumb`/`GetSaveThumb`,
  captured at swap time; negative-size `RB_StretchPic` guard).

## Known simplifications (not device-verified)

- `glShadeModel` (flat shading), `glPolygonMode` (wireframe) and `glDrawBuffer` are no-ops.
- Luminance and 16-bit textures are stored as RGBA8; `GL_CLAMP` becomes `CLAMP_TO_EDGE`.
- Gamma is applied in software; hardware gamma is not available.
- The clip plane is a per-fragment discard.
- `glReadPixels` with `GL_DEPTH_COMPONENT` (flare visibility) is invalid in ES 3.0; it
  returns "far" without calling GL, so flares are always treated as visible.
- With `r_renderScale` below 1 the HUD and console are scaled with the 3D view.
- The Linux (Mesa ES) path is untested.

## Validation status

CI compiles it (workflow `android-armv7.yml`) but does not run it. Frame times for the
`r_esStream 2` path were measured on a Shield Tablet by the maintainer with temporary
logging (see `docs/performance-notes.md`); render correctness of the new paths has only
been judged by eye, and `r_renderScale` has not been tested on a device.
