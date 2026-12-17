/* OpenGL 3.3 core (OpenGL ES 3.2 with GDL_GLES) renderer entry points for the SDL layer. The Direct3D 8
 * layer (src/platform/xdk/gfx) draws into its own framebuffer object; each
 * frame end presents that to the window, or clears when no device exists. */
#include "gdl_platform.h"
#include "gdl_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef GDL_GLES
#include <SDL.h>
#endif

/* src/platform/xdk/gfx: blits the device's back buffer into the window's
 * framebuffer. Returns 0 when there is no device yet. */
int gdl_d3d_present(int width, int height);

static int ready;

int gdl_gl_init(void)
{
    const char *version;

    if (gdl_gl_load() != 0)
        return -1;
    version = (const char *)GLF(GetString)(GL_VERSION);
    if (!version) {
        fprintf(stderr, "gdl: GL context has no version string\n");
        return -1;
    }
    fprintf(stderr, "gdl: GL %s (%s)\n", version, (const char *)GLF(GetString)(GL_RENDERER));
    {
        /* The largest back buffer side, for the scale cap
         * (gdl_config_apply_caps; gl_d3d.c's max_scale checks it again). */
        GLint rb = 0, tex = 0;
        GLF(GetIntegerv)(GL_MAX_RENDERBUFFER_SIZE, &rb);
        GLF(GetIntegerv)(GL_MAX_TEXTURE_SIZE, &tex);
        gdl_config.gpu_size = tex > 0 && (tex < rb || rb <= 0) ? tex : rb;
    }
#ifdef GDL_GLES
    {
        /* "OpenGL ES 3.2 ...": below 3.2, GLSL ES 3.00 and what the
         * extensions give (gdl_gl.h). */
        extern int gdl_glsl_es_version; /* d3d_shader.c */
        int major = 3, minor = 2;
        sscanf(version, "OpenGL ES %d.%d", &major, &minor);
        gdl_gles_minor = major > 3 ? 2 : minor;
        if (gdl_gles_minor < 2) {
            /* EGL hands back a pointer for any name, so the core
             * glDrawElementsBaseVertex "loaded" though ES 3.2 is the first
             * to have it: the emulator's drew nothing at all. Only an
             * extension's, else none (gl_d3d.c rebases the indices). */
            void *bv = NULL;
            if (SDL_GL_ExtensionSupported("GL_OES_draw_elements_base_vertex"))
                bv = SDL_GL_GetProcAddress("glDrawElementsBaseVertexOES");
            else if (SDL_GL_ExtensionSupported("GL_EXT_draw_elements_base_vertex"))
                bv = SDL_GL_GetProcAddress("glDrawElementsBaseVertexEXT");
            memcpy(&gdl_glf.DrawElementsBaseVertex, &bv, sizeof bv);
            gdl_glsl_es_version = gdl_gles_minor == 1 ? 310 : 300;
            gdl_gles_border = SDL_GL_ExtensionSupported("GL_EXT_texture_border_clamp") ||
                              SDL_GL_ExtensionSupported("GL_OES_texture_border_clamp");
            fprintf(stderr, "gdl: GLES 3.%d: GLSL ES %d, base vertex %s, border clamp %s\n", gdl_gles_minor,
                    gdl_glsl_es_version, GLF(DrawElementsBaseVertex) ? "yes" : "no (indices rebased)",
                    gdl_gles_border ? "yes" : "no (edge clamp)");
        }
    }
#endif
    ready = 1;
    return 0;
}

int gdl_gl_ready(void)
{
    return ready;
}

#ifdef GDL_GLES
/* GL errors at each frame end, the first 20 logged: ES drivers differ
 * more than desktop ones, and a refused call otherwise shows only as a
 * black screen. */
static void log_errors(void)
{
    static int n;
    GLenum e;
    while (n < 20 && (e = GLF(GetError)()) != GL_NO_ERROR)
        fprintf(stderr, "gdl: GL error 0x%04X before frame end %d\n", e, ++n);
}
#endif

void gdl_gl_begin_frame(int width, int height)
{
#ifdef GDL_GLES
    log_errors();
#endif
    if (gdl_d3d_present(width, height))
        return;
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, 0);
    GLF(Viewport)(0, 0, width, height);
    GLF(ClearColor)(0.0f, 0.0f, 0.0f, 1.0f);
    GLF(Clear)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

int gdl_gl_read_window(void *rgb, int width, int height)
{
    GLint read_fb = 0;

    if (!ready || !rgb || width <= 0 || height <= 0)
        return -1;
    GLF(GetIntegerv)(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, 0);
#ifdef GDL_GLES
    /* ES reads RGBA bytes for certain, not RGB: read those and pack. */
    {
        unsigned char *rgba = (unsigned char *)malloc((size_t)width * height * 4), *out = (unsigned char *)rgb;
        size_t i, n = (size_t)width * height;
        if (!rgba) {
            GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
            return -1;
        }
        GLF(ReadPixels)(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        for (i = 0; i < n; i++) {
            out[i * 3] = rgba[i * 4];
            out[i * 3 + 1] = rgba[i * 4 + 1];
            out[i * 3 + 2] = rgba[i * 4 + 2];
        }
        free(rgba);
    }
#else
    GLF(PixelStorei)(GL_PACK_ALIGNMENT, 1);
    GLF(ReadPixels)(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    GLF(PixelStorei)(GL_PACK_ALIGNMENT, 4);
#endif
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    return 0;
}

unsigned gdl_gl_swap_begin(void)
{
    GLint was = 0;

    if (!ready)
        return 0;
    GLF(GetIntegerv)(GL_DRAW_FRAMEBUFFER_BINDING, &was);
    if (was)
        GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, 0);
    return (unsigned)was;
}

void gdl_gl_swap_end(unsigned was)
{
    if (ready && was)
        GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, (GLuint)was);
}

int gdl_gl_save_window(const char *path, int width, int height)
{
    unsigned char *px;
    FILE *f = NULL;
    int y;

    if (!ready || width <= 0 || height <= 0)
        return -1;
    px = (unsigned char *)malloc((size_t)width * height * 3);
    if (!px)
        return -1;
    if (gdl_gl_read_window(px, width, height) == 0)
        f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", width, height);
        for (y = height - 1; y >= 0; y--)
            fwrite(px + (size_t)y * width * 3, 1, (size_t)width * 3, f);
        fclose(f);
    }
    free(px);
    return f ? 0 : -1;
}
