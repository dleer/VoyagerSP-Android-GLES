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
  through a VAO/VBO/IBO; QUADS become triangles, POLYGON a triangle fan.
- `es_glimp.c`: SDL window and ES 3.2 context, `glConfig` fill, `GLimp_*` exports.
- `tr_init.c`/`tr_backend.c`: EF additions (`RequestSaveThumb`/`GetSaveThumb`,
  captured at swap time; negative-size `RB_StretchPic` guard).

## Known simplifications (not device-verified)

- `glShadeModel` (flat shading), `glPolygonMode` (wireframe) and `glDrawBuffer` are no-ops.
- Luminance and 16-bit textures are stored as RGBA8; `GL_CLAMP` becomes `CLAMP_TO_EDGE`.
- Gamma is applied in software; hardware gamma is not available.
- The clip plane is a per-fragment discard.
- The Linux (Mesa ES) path is untested.

## Validation status

CI compiles it (workflow `android-armv7.yml`). Nothing here has been verified on
the Shield Tablet; render correctness and frame time need device logs and
screenshots. Per AGENTS.md, no performance claim is made.
