import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
COMPILER = shutil.which(os.environ.get("CC", "gcc"))


@unittest.skipUnless(COMPILER, "a C compiler is required")
class GLStateTest(unittest.TestCase):
    def test_blend_factors_and_mip_limits(self):
        source = (ROOT / "gl3_backend.c").read_text()
        blend = source[source.index("static GLenum GL3_BlendFactor("):
                       source.index("static void GL3_SetState(")]
        image = source[source.index("void vk_create_image("):
                       source.index("void vk_upload_image_data(")]
        local_header = (ROOT.parent / "renderervk" / "tr_local.h").read_text()
        defines = "\n".join(
            line for line in local_header.splitlines()
            if line.startswith("#define GLS_SRCBLEND_")
            or line.startswith("#define GLS_DSTBLEND_")
        )
        harness = r"""
#include <assert.h>
#include <stdint.h>
typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef uintptr_t VkImage;
typedef uintptr_t VkDescriptorSet;
typedef struct {
    int wrapClampMode, flags, uploadWidth, uploadHeight;
    VkImage handle;
    VkDescriptorSet descriptor;
} image_t;
static struct { struct { int filter_max, filter_min; } samplers; } vk;
static int gl3_texture_count, max_level;
enum {
    GL_ZERO, GL_ONE, GL_DST_COLOR, GL_SRC_COLOR, GL_ONE_MINUS_DST_COLOR,
    GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
    GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE,
    GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T,
    GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, GL_REPEAT, GL_LINEAR, GL_NEAREST,
    GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER,
    VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
    VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
};
#define IMGFLAG_MIPMAP 1
static void qglGenTextures(int n, GLuint *tex) { (void)n; *tex = 1; }
static void qglBindTexture(int target, GLuint tex) { (void)target; (void)tex; }
static void qglTexParameteri(int target, int name, int value) {
    (void)target;
    if (name == GL_TEXTURE_MAX_LEVEL) max_level = value;
}
static VkDescriptorSet GL3_DescriptorFromTexture(GLuint tex) { return tex; }
""" + defines + "\n" + blend + "\n" + image + r"""
int main(void) {
    image_t tex = {0};
    assert(GL3_BlendFactor(GLS_SRCBLEND_DST_COLOR) == GL_DST_COLOR);
    assert(GL3_BlendFactor(GLS_SRCBLEND_ONE_MINUS_DST_COLOR) == GL_ONE_MINUS_DST_COLOR);
    assert(GL3_BlendFactor(GLS_DSTBLEND_SRC_COLOR) == GL_SRC_COLOR);
    assert(GL3_BlendFactor(GLS_DSTBLEND_ONE_MINUS_SRC_COLOR) == GL_ONE_MINUS_SRC_COLOR);
    tex.flags = IMGFLAG_MIPMAP;
    vk_create_image(&tex, 8, 2, 2);
    assert(max_level == 1);
    vk_create_image(&tex, 8, 8, 4);
    assert(max_level == 3);
    tex.flags = 0;
    vk_create_image(&tex, 8, 8, 1);
    assert(max_level == 0);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "state.c"
            executable = Path(tmp) / ("state.exe" if os.name == "nt" else "state")
            path.write_text(harness)
            subprocess.run([COMPILER, "-std=c99", str(path), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    unittest.main()
