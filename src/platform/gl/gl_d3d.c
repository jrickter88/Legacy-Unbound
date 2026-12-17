/* GL 3.3 core backend for the Direct3D layer (src/platform/xdk/gfx): the
 * back buffer as a framebuffer object, cached GL state, generated programs
 * and texture uploads. Every entry point does nothing without a context. */
#include "gdl_gl.h"
#include "gdl_platform.h"
#include "gdl_loadstats.h"
#include "../xdk/gfx/d3d_internal.h"
#include "gdl_texpack.h"
#include "gdl_rt.h"
#include "gdl_video_options.h"

/* GDL_RENDER_THREAD: the viewport the render thread was last sent; the
 * device's own is the main thread's. */
static D3DVIEWPORT8 rt_vp;

static const D3DVIEWPORT8 *cur_vp(void);


#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

/* GDL_RENDER_THREAD: GL from the wrong thread while the render thread
 * holds the context (a debugging check). */
static void rt_check(const char *fn)
{
    if (gdl_rt_posting()) {
        fprintf(stderr, "gdl: render thread: GL from another thread in %s\n", fn);
        fflush(stderr);
        *(volatile int *)0 = 0;
    }
}
#define RT_CHECK() rt_check(__func__)

#define RING_BYTES (16u << 20)

typedef struct Prog {
    GLuint id;
    GLint mvp, mv, rhw, rhwz, fog, fogcolor, tfactor, alpharef;
    GLint mat_d, mat_a, mat_s, mat_e, ambient, power;
    GLint lpos, ldir, ldif, lspc, lamb, latt, lspot;
    GLint vbase, rstart, rslot; /* GdlShaderKey.tex0_slots */
    int have_u;       /* last is what the program's uniforms hold */
    int last_nlights;
    GdlUniforms last;
} Prog;

/* Cached GL state; -1 means unknown. */
typedef struct GlCache {
    int blend, depth_test, depth_mask, cull, stencil, scissor;
    GLenum blend_s, blend_d, blend_eq, depth_func, front_face;
    GLenum st_func, st_fail, st_zfail, st_pass;
    GLint st_ref;
    GLuint st_mask, st_wmask;
    int color_mask;
    GLuint prog;
    int unit;
    GLuint tex[GDL_MAX_STAGES + GDL_TEX0_SLOTS - 1];
} GlCache;

static struct {
    int ready;
    int w, h;  /* the D3D back buffer's size, in game pixels */
    int vw;    /* its width as drawn: w, or wider for GDL_ASPECT (Hor+) */
    int scale; /* internal resolution: GL pixels per game pixel */
    GLuint fbo, color, depth;
    /* GDL_INTERPOLATE (d3d_interp.c): the in-between frame is drawn into
     * ifbo, and the game's own frame is kept in hfbo until it is shown.
     * target is where draws and clears go: fbo, or ifbo while the
     * in-between frame is drawn. */
    GLuint target;
    GLuint ifbo, icolor, idepth, hfbo, hcolor;
    int extra;  /* ifbo and hfbo exist */
    int held;   /* hfbo holds a frame not yet shown */
    /* GDL_MSAA: fbo and ifbo hold multisample renderbuffers (ms_color,
     * ims_color, and depth and idepth multisampled too), and resolved()
     * averages them into color and icolor, through resolve and iresolve,
     * before they are shown or read. Without MSAA resolve is fbo and
     * iresolve is ifbo. */
    GLuint resolve, ms_color, iresolve, ims_color;
    int samples; /* MSAA samples per pixel; 0 = off */
    int aniso;   /* GDL_ANISOTROPY, clamped to what the GL allows; 1 = off */
    /* gdl_config's msaa and anisotropy that samples and aniso were made
     * from: Options > Graphics changes them as the game runs. */
    int msaa_asked, aniso_asked;
    GLuint vao, vbo, ibo;
    /* vbo and ibo are rings the draws stream into, so a draw costs a
     * mapped copy instead of a fresh buffer each (docs/gfx.md). */
    GLintptr voff, ioff;
    int have_layout;  /* the attribute pointers match layout */
    int bound;        /* fbo, vao and vbo are bound */
    GdlFvfLayout layout;
    GdlProgCache cache;
    GlCache gc;
    uint32_t *decode;
    size_t decode_cap;
    /* GL_ARB_buffer_storage: both rings mapped once for good, a fence per
     * quarter so a quarter is only written again once the GPU is done
     * with what was drawn from it. [0] vertices, [1] indices. */
    int persistent;
    struct {
        uint8_t *map;
        GLsync fence[4];
        int quarter;
    } ring[2];
} B;

int gdl_glb_program_count;

#define RING_QUARTER (RING_BYTES / 4u)

/* Sets the rings up persistently mapped where the GL has
 * GL_ARB_buffer_storage and GDL_GFX_STREAM doesn't ask otherwise; 0 if
 * not (the caller then sizes them with BufferData). */
static int ring_persistent(void)
{
    typedef void(GDL_GLAPI * BufferStorageFn)(GLenum, GLsizeiptr, const void *, GLbitfield);
    BufferStorageFn storage;
    const char *e = getenv("GDL_GFX_STREAM");
    GLbitfield f = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
    if ((e && strcmp(e, "persistent") != 0) || !SDL_GL_ExtensionSupported("GL_ARB_buffer_storage"))
        return 0;
    storage = (BufferStorageFn)SDL_GL_GetProcAddress("glBufferStorage");
    if (!storage)
        return 0;
    storage(GL_ARRAY_BUFFER, RING_BYTES, NULL, f);
    storage(GL_ELEMENT_ARRAY_BUFFER, RING_BYTES, NULL, f);
    B.ring[0].map = (uint8_t *)GLF(MapBufferRange)(GL_ARRAY_BUFFER, 0, RING_BYTES, f);
    B.ring[1].map = (uint8_t *)GLF(MapBufferRange)(GL_ELEMENT_ARRAY_BUFFER, 0, RING_BYTES, f);
    if (!B.ring[0].map || !B.ring[1].map) {
        fprintf(stderr, "gdl: persistent buffers didn't map; streaming instead\n");
        return 0;
    }
    B.persistent = 1;
    fprintf(stderr, "gdl: vertex streaming through persistently mapped rings\n");
    return 1;
}

int gdl_glb_available(void)
{
    return B.ready;
}

static void cache_invalidate(void)
{
    memset(&B.gc, 0xFF, sizeof(B.gc));
    B.have_layout = 0;
    B.bound = 0;
}

/* The largest scale the GL can make a framebuffer for, at most 8. */
static int max_scale(void)
{
    GLint rb = 0, tex = 0;
    int n = 8;

    GLF(GetIntegerv)(GL_MAX_RENDERBUFFER_SIZE, &rb);
    GLF(GetIntegerv)(GL_MAX_TEXTURE_SIZE, &tex);
    if (tex > 0 && tex < rb)
        rb = tex;
    while (n > 1 && rb > 0 && (B.vw * n > rb || B.h * n > rb))
        n--;
    return n;
}

/* A game x coordinate (0..w) in GL pixels of the back buffer. */
static GLint gx(LONG x)
{
    return (GLint)((long long)x * B.vw * B.scale / B.w);
}

/* GDL_ASPECT wider than the game's own: the width the back buffer is drawn
 * at, so its pixels stay square at that aspect: a multiple of 4 (whole
 * RGB rows for glReadPixels), never narrower. */
static int wide_width(float aspect, int w, int h)
{
    int vw;

    if (aspect > 32.0f / 9.0f)
        aspect = 32.0f / 9.0f;
    if (aspect <= 0.0f || aspect * h <= (float)w)
        return w;
    vw = (int)(aspect * h + 0.5f) & ~3;
    return vw > w ? vw : w;
}

float gdl_glb_x_squeeze(void)
{
    return B.ready && B.vw ? (float)B.w / (float)B.vw : 1.0f;
}

/* GDL_SCALE=N, or with 0 (auto) the smallest whole scale whose image is at
 * least as tall as the window shows it, so it is only ever scaled down. */
static int want_scale(int shown_h)
{
    int n = gdl_config.scale > 0 ? gdl_config.scale : (shown_h + B.h - 1) / B.h;

    if (n < 1)
        n = 1;
    if (n > max_scale())
        n = max_scale();
    return n;
}

static void alloc_storage(void);
static int hd_pack_there(void);
static void free_extra(void);

/* A renderbuffer's storage, multisampled with GDL_MSAA. */
static void rb_storage(GLuint rb, GLenum fmt, int w, int h)
{
    GLF(BindRenderbuffer)(GL_RENDERBUFFER, rb);
    if (B.samples)
        GLF(RenderbufferStorageMultisample)(GL_RENDERBUFFER, B.samples, fmt, w, h);
    else
        GLF(RenderbufferStorage)(GL_RENDERBUFFER, fmt, w, h);
}

/* GDL_MSAA: 2, 4, 8 or 16 samples, at most the GL's GL_MAX_SAMPLES; 0 or
 * 1 is off. */
static int want_samples(void)
{
    GLint max = 0;
    int n = gdl_config.msaa;

    if (n <= 1)
        return 0;
    GLF(GetIntegerv)(GL_MAX_SAMPLES, &max);
    if (n > max)
        n = max;
    while (n & (n - 1)) /* a power of two, rounded down */
        n &= n - 1;
    return n > 1 ? n : 0;
}

/* GDL_ANISOTROPY: up to the GL's maximum, where the GL has anisotropic
 * filtering (GL 4.6, or the EXT or ARB extension); 1 is off. */
static int want_aniso(void)
{
    GLint max = 0;
    int n = gdl_config.anisotropy;

    if (n <= 1)
        return 1;
    if (!SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic") &&
        !SDL_GL_ExtensionSupported("GL_ARB_texture_filter_anisotropic"))
        return 1;
    GLF(GetIntegerv)(GL_MAX_TEXTURE_MAX_ANISOTROPY, &max);
    if (n > max)
        n = max;
    return n > 1 ? n : 1;
}

/* A draw framebuffer: color (multisampled: ms_color, else the texture
 * tex) and depth. With MSAA also the resolve framebuffer on tex. 0 when
 * complete. */
static int make_draw_fbo(GLuint *fbo, GLuint *resolve, GLuint tex, GLuint ms_color, GLuint depth)
{
    GLF(GenFramebuffers)(1, fbo);
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, *fbo);
    if (B.samples)
        GLF(FramebufferRenderbuffer)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms_color);
    else
        GLF(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLF(FramebufferRenderbuffer)(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    if (GLF(CheckFramebufferStatus)(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return -1;
    *resolve = *fbo;
    if (B.samples) {
        GLF(GenFramebuffers)(1, resolve);
        GLF(BindFramebuffer)(GL_FRAMEBUFFER, *resolve);
        GLF(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        if (GLF(CheckFramebufferStatus)(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            return -1;
    }
    return 0;
}

static void free_draw_fbo(GLuint *fbo, GLuint *resolve)
{
    if (*resolve && *resolve != *fbo)
        GLF(DeleteFramebuffers)(1, resolve);
    if (*fbo)
        GLF(DeleteFramebuffers)(1, fbo);
    *fbo = *resolve = 0;
}

/* The single-sample framebuffer holding what draw (fbo or ifbo) has:
 * with MSAA its samples averaged into resolve or iresolve first. */
static GLuint resolved(GLuint draw)
{
    GLuint to = draw == B.ifbo ? B.iresolve : B.resolve;
    int w = B.vw * B.scale, h = B.h * B.scale;

    if (!B.samples || to == draw)
        return draw;
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, draw);
    GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, to);
    if (B.gc.scissor != 0) {
        GLF(Disable)(GL_SCISSOR_TEST);
        B.gc.scissor = 0;
    }
    if (B.gc.color_mask != 15) {
        GLF(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        B.gc.color_mask = 15;
    }
    GLF(BlitFramebuffer)(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    B.bound = 0;
    return to;
}

/* The game's back buffer at B.samples; 0 when complete. */
static int make_back_buffer(void)
{
    GLF(GenTextures)(1, &B.color);
    GLF(GenRenderbuffers)(1, &B.depth);
    if (B.samples)
        GLF(GenRenderbuffers)(1, &B.ms_color);
    alloc_storage();
    return make_draw_fbo(&B.fbo, &B.resolve, B.color, B.ms_color, B.depth);
}

static void free_back_buffer(void)
{
    free_draw_fbo(&B.fbo, &B.resolve);
    if (B.ms_color)
        GLF(DeleteRenderbuffers)(1, &B.ms_color);
    if (B.depth)
        GLF(DeleteRenderbuffers)(1, &B.depth);
    if (B.color)
        GLF(DeleteTextures)(1, &B.color);
    B.ms_color = B.depth = B.color = 0;
}

/* The back buffer's colour and depth storage at B.scale. */
static void alloc_storage(void)
{
    int w = B.vw * B.scale, h = B.h * B.scale;

    GLF(BindTexture)(GL_TEXTURE_2D, B.color);
    GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    rb_storage(B.depth, GL_DEPTH24_STENCIL8, w, h);
    if (B.samples)
        rb_storage(B.ms_color, GL_RGBA8, w, h);
    if (B.extra) {
        GLF(BindTexture)(GL_TEXTURE_2D, B.icolor);
        GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        GLF(BindTexture)(GL_TEXTURE_2D, B.hcolor);
        GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        rb_storage(B.idepth, GL_DEPTH24_STENCIL8, w, h);
        if (B.samples)
            rb_storage(B.ims_color, GL_RGBA8, w, h);
        B.held = 0;
        gdl_interp_reset(); /* recorded at the old size */
    }
    /* That moved the active unit's binding behind the cache's back. */
    if (B.gc.unit >= 0 && B.gc.unit < GDL_MAX_STAGES + GDL_TEX0_SLOTS - 1)
        B.gc.tex[B.gc.unit] = (GLuint)-1;
}

static int glb_device_init_body(int width, int height)
{
    if (!gdl_gl_ready() || !gdl_gl_loaded())
        return 0;
    if (B.ready)
        gdl_glb_device_shutdown();
    B.w = width;
    B.h = height;
    /* GDL_ASPECT=auto starts at 4:3 and takes the window's shape at the
     * first present. */
    B.vw = wide_width(gdl_config.aspect, width, height);
    if (B.vw != width)
        fprintf(stderr, "gdl: widescreen: %dx%d drawn %d wide\n", width, height, B.vw);
    B.scale = want_scale(height);
    gdl_video_view_w = B.vw;
    gdl_video_view_scale = B.scale;
    B.samples = want_samples();
    B.aniso = want_aniso();
    B.msaa_asked = gdl_config.msaa;
    B.aniso_asked = gdl_config.anisotropy;
    gdl_video_hd_pack = hd_pack_there;
    if (make_back_buffer() != 0) {
        int had = B.samples;
        free_back_buffer();
        B.samples = 0;
        if (had)
            fprintf(stderr, "gdl: no %dx MSAA back buffer; MSAA off\n", had);
        if (!had || make_back_buffer() != 0) {
            fprintf(stderr, "gdl: D3D back buffer FBO incomplete\n");
            return -1;
        }
    }
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.fbo);
    if (B.samples)
        fprintf(stderr, "gdl: MSAA %dx\n", B.samples);
    if (B.aniso > 1)
        fprintf(stderr, "gdl: anisotropic filtering %dx\n", B.aniso);
    B.target = B.fbo;
    GLF(GenVertexArrays)(1, &B.vao);
    GLF(BindVertexArray)(B.vao);
    GLF(GenBuffers)(1, &B.vbo);
    GLF(GenBuffers)(1, &B.ibo);
    GLF(BindBuffer)(GL_ARRAY_BUFFER, B.vbo);
    GLF(BindBuffer)(GL_ELEMENT_ARRAY_BUFFER, B.ibo);
    B.voff = B.ioff = 0;
    memset(B.ring, 0, sizeof(B.ring));
    if (!ring_persistent())
        B.persistent = 0;
    if (!B.persistent) {
        GLF(BufferData)(GL_ARRAY_BUFFER, RING_BYTES, NULL, GL_STREAM_DRAW);
        GLF(BufferData)(GL_ELEMENT_ARRAY_BUFFER, RING_BYTES, NULL, GL_STREAM_DRAW);
    }
    GLF(PixelStorei)(GL_UNPACK_ALIGNMENT, 4);
    GLF(PixelStorei)(GL_PACK_ALIGNMENT, 4);
    cache_invalidate();
    B.ready = 1;
    return 0;
}

static void destroy_prog(void *p, void *user)
{
    (void)user;
    GLF(DeleteProgram)(((Prog *)p)->id);
    free(p);
}

static void overlay_free(void);

static void glb_device_shutdown_body(void)
{
    if (!B.ready)
        return;
    gdl_glb_flush();
    overlay_free();
    gdl_prog_cache_clear(&B.cache, destroy_prog, NULL);
    GLF(DeleteBuffers)(1, &B.vbo);
    GLF(DeleteBuffers)(1, &B.ibo);
    GLF(DeleteVertexArrays)(1, &B.vao);
    if (B.extra)
        free_extra();
    free_back_buffer();
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, 0);
    free(B.decode);
    memset(&B, 0, sizeof(B));
}

/* GDL_INTERPOLATE's framebuffers, made the first time they are wanted;
 * 0 when they exist. */
static int make_extra(void)
{
    if (B.extra)
        return 0;
    GLF(GenTextures)(1, &B.icolor);
    GLF(GenTextures)(1, &B.hcolor);
    GLF(GenRenderbuffers)(1, &B.idepth);
    if (B.samples)
        GLF(GenRenderbuffers)(1, &B.ims_color);
    GLF(GenFramebuffers)(1, &B.hfbo);
    B.extra = 1;
    alloc_storage();
    B.bound = 0;
    if (make_draw_fbo(&B.ifbo, &B.iresolve, B.icolor, B.ims_color, B.idepth) != 0)
        goto fail;
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.hfbo);
    GLF(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, B.hcolor, 0);
    if (GLF(CheckFramebufferStatus)(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        goto fail;
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.fbo);
    fprintf(stderr, "gdl: interpolate: a frame between each two of the game's\n");
    return 0;
fail:
    fprintf(stderr, "gdl: interpolate: framebuffers incomplete; off\n");
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.fbo);
    B.extra = -1;
    return -1;
}

static void free_extra(void)
{
    if (B.extra <= 0)
        return;
    free_draw_fbo(&B.ifbo, &B.iresolve);
    GLF(DeleteFramebuffers)(1, &B.hfbo);
    GLF(DeleteTextures)(1, &B.icolor);
    GLF(DeleteTextures)(1, &B.hcolor);
    GLF(DeleteRenderbuffers)(1, &B.idepth);
    if (B.ims_color)
        GLF(DeleteRenderbuffers)(1, &B.ims_color);
    B.hfbo = B.icolor = B.hcolor = B.idepth = B.ims_color = 0;
    B.extra = 0;
}

/* A new GDL_MSAA from Options > Graphics, between frames: the back
 * buffer (and the in-between frame's, if made) again at n samples, or
 * without MSAA if the GL can't make that. The next frame starts with a
 * clear, as every frame does. */
static void set_samples(int n)
{
    int had_extra = B.extra > 0, interp = B.target == B.ifbo && B.ifbo;

    gdl_glb_flush();
    free_extra();
    free_back_buffer();
    B.samples = n;
    if (make_back_buffer() != 0) {
        free_back_buffer();
        if (B.samples)
            fprintf(stderr, "gdl: no %dx MSAA back buffer; MSAA off\n", B.samples);
        B.samples = 0;
        if (make_back_buffer() != 0)
            fprintf(stderr, "gdl: D3D back buffer FBO incomplete\n");
    }
    if (had_extra)
        make_extra();
    B.held = 0;
    if (B.extra > 0)
        gdl_interp_reset(); /* recorded into the old buffers */
    B.target = interp && B.extra > 0 ? B.ifbo : B.fbo;
    B.bound = 0;
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.target);
    if (B.samples)
        fprintf(stderr, "gdl: MSAA %dx\n", B.samples);
    else
        fprintf(stderr, "gdl: MSAA off\n");
}

static int glb_set_target_body(int interp)
{
    GLuint t = B.fbo;

    if (!B.ready)
        return -1;
    if (interp) {
        if (B.extra < 0 || make_extra() != 0)
            return -1;
        t = B.ifbo;
    }
    gdl_glb_flush();
    B.target = t;
    B.bound = 0;
    return 0;
}

/* The video overlay (D3DDevice_EnableOverlay and UpdateOverlay), the movie
 * player's way of showing a picture (src/platform/movie/play.c). On the
 * Xbox the overlay is a surface the video output lays over the frame; here
 * the surface's texels are copied into a GL texture of its own when
 * UpdateOverlay names it, and shown in place of the back buffer at each
 * frame end. Its dst rectangle, in the game's 640x480, is the 4:3
 * picture: pillarboxed in a wider window, never widened by GDL_ASPECT.
 * Being its own texture, no movie frame reaches the texture cache, the HD
 * pack or GDL_TEX_DUMP. */
static struct {
    const GdlTexture *tex; /* NULL: no overlay */
    RECT src, dst;
    GLuint gl, fbo;
    int w, h;
} OV;

static void overlay_free(void)
{
    if (OV.fbo)
        GLF(DeleteFramebuffers)(1, &OV.fbo);
    if (OV.gl)
        GLF(DeleteTextures)(1, &OV.gl);
    memset(&OV, 0, sizeof(OV));
}

static void glb_overlay_body(const GdlTexture *t, const RECT *src, const RECT *dst)
{
    int w, h;

    OV.tex = NULL;
    if (!t || !B.ready || t->compressed)
        return;
    w = t->level_w[0];
    h = t->level_h[0];
    if ((size_t)w * (size_t)h > B.decode_cap) {
        uint32_t *nb = (uint32_t *)realloc(B.decode, (size_t)w * (size_t)h * sizeof(uint32_t));
        if (!nb)
            return;
        B.decode = nb;
        B.decode_cap = (size_t)w * (size_t)h;
    }
    if (gdl_texfmt_decode(t->fmt, t->mem + t->level_off[0], w, h, t->level_pitch[0], NULL, B.decode) != 0)
        return;
    gdl_glb_flush();
    if (!OV.gl) {
        GLF(GenTextures)(1, &OV.gl);
        GLF(GenFramebuffers)(1, &OV.fbo);
    }
    if (B.gc.unit != 0) {
        GLF(ActiveTexture)(GL_TEXTURE0);
        B.gc.unit = 0;
    }
    GLF(BindTexture)(GL_TEXTURE_2D, OV.gl);
    B.gc.tex[0] = OV.gl;
    GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, B.decode);
    if (OV.w != w || OV.h != h) {
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        GLF(BindFramebuffer)(GL_FRAMEBUFFER, OV.fbo);
        GLF(FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, OV.gl, 0);
        GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.target ? B.target : B.fbo);
        B.bound = 0;
        OV.w = w;
        OV.h = h;
    }
    OV.tex = t;
    if (src) {
        OV.src = *src;
    } else {
        OV.src.left = OV.src.top = 0;
        OV.src.right = w;
        OV.src.bottom = h;
    }
    if (dst) {
        OV.dst = *dst;
    } else {
        OV.dst.left = OV.dst.top = 0;
        OV.dst.right = B.w;
        OV.dst.bottom = B.h;
    }
}

/* The overlay into the window, over the 4:3 picture at (x, y, w, h). */
static void show_overlay(int x, int y, int w, int h)
{
    int gw = B.w ? B.w : 640, gh = B.h ? B.h : 480;
    int x0 = x + (int)((long long)OV.dst.left * w / gw), x1 = x + (int)((long long)OV.dst.right * w / gw);
    int y0 = y + h - (int)((long long)OV.dst.top * h / gh), y1 = y + h - (int)((long long)OV.dst.bottom * h / gh);

    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, OV.fbo);
    /* Texel row 0 is the picture's top, drawn at the top of the window:
     * the destination's y runs downwards. */
    GLF(BlitFramebuffer)(OV.src.left, OV.src.top, OV.src.right, OV.src.bottom, x0, y0, x1, y1,
                         GL_COLOR_BUFFER_BIT, gdl_config.filter_nearest ? GL_NEAREST : GL_LINEAR);
}

/* The picture in fbo to the window, letterboxed to its aspect; the height
 * it is shown at. */
static int show(GLuint fbo, int width, int height)
{
    int dw, dh, dx, dy;

    gdl_glb_flush();
    B.bound = 0;
    GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, 0);
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, fbo);
    if (B.gc.scissor != 0) {
        GLF(Disable)(GL_SCISSOR_TEST);
        B.gc.scissor = 0;
    }
    if (B.gc.color_mask != 15) {
        GLF(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        B.gc.color_mask = 15;
    }
    fbo = resolved(fbo);
    GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, 0);
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, fbo);
    GLF(Viewport)(0, 0, width, height);
    GLF(ClearColor)(0.0f, 0.0f, 0.0f, 1.0f);
    GLF(Clear)(GL_COLOR_BUFFER_BIT);
    if (gdl_config.stretch) {
        dw = width;
        dh = height;
    } else if ((long long)width * B.h > (long long)height * B.vw) {
        dh = height;
        dw = (int)((long long)height * B.vw / B.h);
    } else {
        dw = width;
        dh = (int)((long long)width * B.h / B.vw);
    }
    dx = (width - dw) / 2;
    dy = (height - dh) / 2;
    if (OV.tex) {
        /* The overlay covers the picture; the back buffer isn't shown. */
        int ow = gdl_config.stretch ? dw : (int)((long long)dw * B.w / B.vw);
        show_overlay(dx + (dw - ow) / 2, dy, ow, dh);
    } else {
        GLF(BlitFramebuffer)(0, 0, B.vw * B.scale, B.h * B.scale, dx, dy, dx + dw, dy + dh, GL_COLOR_BUFFER_BIT,
                             gdl_config.filter_nearest ? GL_NEAREST : GL_LINEAR);
    }
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.fbo);
    return dh;
}

/* GDL_INTERPOLATE: the game's frame held back at the last frame end, to
 * the window. 0 when there is none (shown already, or none held). */
static int d3d_present_held_body(int width, int height)
{
    if (!B.ready || !B.held)
        return 0;
    B.held = 0;
    show(B.hfbo, width, height);
    gdl_glb_viewport(cur_vp());
    return 1;
}

/* LAN play's notice while a frame waits for another console
 * (src/game/net_screen.c): the game's last frame to the window again, with
 * a band of rgba (bw x bh, first row the top, R G B A bytes) over its
 * lower middle. The GL state the renderer keeps track of stays right. 0
 * when there is no frame to show. */
static int d3d_show_notice_body(int width, int height, const uint32_t *rgba, int bw, int bh)
{
    static GLuint tex, fbo;
    int dh, dw, dx, dy;

    if (!B.ready || width <= 0 || height <= 0 || bw <= 0 || bh <= 0)
        return 0;
    show(B.fbo, width, height);
    if (!tex) {
        GLF(GenTextures)(1, &tex);
        GLF(GenFramebuffers)(1, &fbo);
    }
    GLF(BindTexture)(GL_TEXTURE_2D, tex);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    /* That moved the active unit's binding behind the cache's back. */
    if (B.gc.unit >= 0 && B.gc.unit < GDL_MAX_STAGES)
        B.gc.tex[B.gc.unit] = (GLuint)-1;
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, fbo);
    GLF(FramebufferTexture2D)(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, 0);
    /* An eighth of the window's height, centred, a sixth up from the
     * bottom; never wider than the window. */
    dh = height / 8;
    dw = dh * bw / bh;
    if (dw > width) {
        dw = width;
        dh = dw * bh / bw;
    }
    dx = (width - dw) / 2;
    dy = height / 6;
    GLF(BlitFramebuffer)(0, 0, bw, bh, dx, dy + dh, dx + dw, dy, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.fbo);
    B.bound = 0;
    gdl_glb_viewport(cur_vp());
    return 1;
}

/* Called by gdl_gl_begin_frame at each frame end: the back buffer to the
 * window, letterboxed to its aspect. With GDL_INTERPOLATE the in-between
 * frame (d3d_interp.c) goes to the window instead, if one could be made,
 * and the back buffer is copied aside to be shown half a frame later. */
static int present_body(int width, int height);

static int d3d_present_body(int width, int height)
{
    static int first = 1;
    uint64_t t0 = first ? gdl_ls_t0() : 0;
    int r = present_body(width, height);

    /* The GL driver's own start-up lands on the first frame's first sync. */
    if (first && r) {
        first = 0;
        gdl_ls_step("first present (GL driver start-up)", t0);
    }
    return r;
}

/* GDL_RT_STATS: the render thread's frame ends: how many, their gaps in all
 * (us), and the gaps over 42 ms (a vblank late), for gdl_rt_report. */
uint64_t gdl_frame_gaps[3];

static void frame_gap(void)
{
    static uint64_t last;
    uint64_t now = SDL_GetPerformanceCounter();
    double ms = last ? (double)(now - last) * 1000.0 / (double)SDL_GetPerformanceFrequency() : 0.0;
    last = now;
    if (ms > 0.0 && ms < 1000.0) {
        gdl_frame_gaps[0]++;
        gdl_frame_gaps[1] += (uint64_t)(ms * 1000.0);
        gdl_frame_gaps[2] += ms > 42.0;
    }
}

static int present_body(int width, int height)
{
    int dh, s;
    GLuint src = B.fbo;

    if (!B.ready)
        return 0;
    gdl_glb_flush();
    if (gdl_rt_here())
        frame_gap();
    if (gdl_interp_on()) {
        /* A frame held at the last frame end and never shown means the
         * game didn't wait for this one (a load): no frame in between. */
        int ok = !B.held;
        B.held = 0;
        if (gdl_interp_frame_end(ok, cur_vp())) {
            int w = B.vw * B.scale, h = B.h * B.scale;
            GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, B.fbo);
            GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, B.hfbo);
            if (B.gc.scissor != 0) {
                GLF(Disable)(GL_SCISSOR_TEST);
                B.gc.scissor = 0;
            }
            /* Some drivers apply the colour write mask to blits: a mask the
             * game left on would corrupt the held picture (LU #6). */
            if (B.gc.color_mask != 15) {
                GLF(ColorMask)(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                B.gc.color_mask = 15;
            }
            GLF(BlitFramebuffer)(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            B.bound = 0;
            B.held = 1;
            src = B.ifbo;
        }
    }
    dh = show(src, width, height);
    /* A new scale takes effect from the next frame, which starts with a
     * clear like every frame. */
    /* GDL_ASPECT=auto: as wide as the window shows it (up to 32:9), never
     * narrower than the game's own 4:3. A fixed aspect is checked here
     * too, so a change from Options > Graphics (gdl_config_set_aspect)
     * takes effect from the next frame. */
    if (width > 0 && height > 0) {
        int vw = gdl_config.aspect_auto ? wide_width((float)width / (float)height, B.w, B.h)
                                        : wide_width(gdl_config.aspect, B.w, B.h);
        if (vw != B.vw) {
            B.vw = vw;
            alloc_storage();
            fprintf(stderr, "gdl: widescreen: %dx%d drawn %d wide%s\n", B.w, B.h, B.vw,
                    gdl_config.aspect_auto ? " (auto)" : "");
        }
    }
    s = want_scale(dh);
    if (s != B.scale) {
        B.scale = s;
        alloc_storage();
        fprintf(stderr, "gdl: internal resolution %dx%d (%dx)\n", B.vw * s, B.h * s, s);
    }
    /* Options > Graphics: anti-aliasing and anisotropy from the next
     * frame. Textures take the new anisotropy as they are next bound. */
    if (gdl_config.msaa != B.msaa_asked) {
        int n;
        B.msaa_asked = gdl_config.msaa;
        n = want_samples();
        if (n != B.samples)
            set_samples(n);
    }
    if (gdl_config.anisotropy != B.aniso_asked) {
        B.aniso_asked = gdl_config.anisotropy;
        B.aniso = want_aniso();
        fprintf(stderr, "gdl: anisotropic filtering %dx\n", B.aniso);
    }
    gdl_video_view_w = B.vw;
    gdl_video_view_scale = B.scale;
    gdl_glb_viewport(cur_vp());
    return 1;
}

static void glb_viewport_body(const D3DVIEWPORT8 *vp)
{
    if (!B.ready)
        return;
    gdl_glb_flush();
    GLF(Viewport)(gx((LONG)vp->X), (B.h - (GLint)(vp->Y + vp->Height)) * B.scale,
                  gx((LONG)(vp->X + vp->Width)) - gx((LONG)vp->X), (GLsizei)vp->Height * B.scale);
    GLF(DepthRange)(vp->MinZ, vp->MaxZ);
}

static void set_cap(int *cached, GLenum cap, int on)
{
    if (*cached == on)
        return;
    if (on)
        GLF(Enable)(cap);
    else
        GLF(Disable)(cap);
    *cached = on;
}

static void set_color_mask(DWORD cw)
{
    int m = ((cw & 0x00010000) ? 1 : 0) | ((cw & 0x00000100) ? 2 : 0) | ((cw & 0x00000001) ? 4 : 0) |
            ((cw & 0x01000000) ? 8 : 0);
    if (B.gc.color_mask == m)
        return;
    GLF(ColorMask)((GLboolean)(m & 1), (GLboolean)((m >> 1) & 1), (GLboolean)((m >> 2) & 1),
                   (GLboolean)((m >> 3) & 1));
    B.gc.color_mask = m;
}

static void set_depth_mask(int on)
{
    if (B.gc.depth_mask == on)
        return;
    GLF(DepthMask)((GLboolean)on);
    B.gc.depth_mask = on;
}

static void set_stencil_wmask(GLuint m)
{
    if (B.gc.st_wmask == m)
        return;
    GLF(StencilMask)(m);
    B.gc.st_wmask = m;
}

static void glb_clear_body(const D3DVIEWPORT8 *vp, DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color,
                           float z, DWORD stencil)
{
    GLbitfield mask = 0;
    float c[4];
    DWORD i, n;

    if (!B.ready)
        return;
    gdl_glb_flush();
    B.bound = 0;
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.target);
    if (flags & D3DCLEAR_TARGET) {
        DWORD cw = ((flags & D3DCLEAR_TARGET_R) ? 0x00010000u : 0) | ((flags & D3DCLEAR_TARGET_G) ? 0x100u : 0) |
                   ((flags & D3DCLEAR_TARGET_B) ? 1u : 0) | ((flags & D3DCLEAR_TARGET_A) ? 0x01000000u : 0);
        gdl_color_to_vec4(color, c);
        GLF(ClearColor)(c[0], c[1], c[2], c[3]);
        set_color_mask(cw);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (flags & D3DCLEAR_ZBUFFER) {
        GLF(ClearDepth)(z);
        set_depth_mask(1);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    if (flags & D3DCLEAR_STENCIL) {
        GLF(ClearStencil)((GLint)stencil);
        set_stencil_wmask(0xFF);
        mask |= GL_STENCIL_BUFFER_BIT;
    }
    if (!mask)
        return;
    set_cap(&B.gc.scissor, GL_SCISSOR_TEST, 1);
    n = rects && count ? count : 1;
    for (i = 0; i < n; i++) {
        LONG x1 = (LONG)vp->X, y1 = (LONG)vp->Y, x2 = (LONG)(vp->X + vp->Width), y2 = (LONG)(vp->Y + vp->Height);
        if (rects && count) {
            x1 = rects[i].x1, y1 = rects[i].y1, x2 = rects[i].x2, y2 = rects[i].y2;
        }
        if (x2 <= x1 || y2 <= y1)
            continue;
        GLF(Scissor)(gx(x1), (B.h - y2) * B.scale, gx(x2) - gx(x1), (y2 - y1) * B.scale);
        GLF(Clear)(mask);
    }
}

/* ---- Programs ---- */

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = GLF(CreateShader)(type);
    GLint ok = 0;

    GLF(ShaderSource)(s, 1, &src, NULL);
    GLF(CompileShader)(s);
    GLF(GetShaderiv)(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLF(GetShaderInfoLog)(s, sizeof(log), NULL, log);
        fprintf(stderr, "gdl: %s shader failed:\n%s\n%s\n", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log,
                src);
        GLF(DeleteShader)(s);
        return 0;
    }
    return s;
}

static void *make_prog_body(const GdlShaderKey *key, void *user);

static void *make_prog(const GdlShaderKey *key, void *user)
{
    uint64_t t0 = gdl_ls_t0();
    void *pr = make_prog_body(key, user);

    gdl_ls_add(GDL_LS_PROG, t0, 0);
    return pr;
}

static void *make_prog_body(const GdlShaderKey *key, void *user)
{
    static char vs[16384], fs[16384];
    GLuint v, f, p;
    GLint ok = 0;
    Prog *pr;
    int s;

    (void)user;
    RT_CHECK();
    if (gdl_gen_glsl(key, vs, sizeof(vs), fs, sizeof(fs)) != 0)
        return NULL;
    v = compile(GL_VERTEX_SHADER, vs);
    f = compile(GL_FRAGMENT_SHADER, fs);
    if (!v || !f)
        return NULL;
    p = GLF(CreateProgram)();
    GLF(AttachShader)(p, v);
    GLF(AttachShader)(p, f);
    GLF(LinkProgram)(p);
    GLF(DeleteShader)(v);
    GLF(DeleteShader)(f);
    GLF(GetProgramiv)(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLF(GetProgramInfoLog)(p, sizeof(log), NULL, log);
        fprintf(stderr, "gdl: program link failed: %s\n", log);
        GLF(DeleteProgram)(p);
        return NULL;
    }
    pr = (Prog *)calloc(1, sizeof(*pr));
    if (!pr)
        return NULL;
    pr->id = p;
#define LOC(name) pr->name = GLF(GetUniformLocation)(p, "u_" #name)
    LOC(mvp); LOC(mv); LOC(rhw); LOC(rhwz); LOC(fog); LOC(fogcolor); LOC(tfactor); LOC(alpharef);
    LOC(mat_d); LOC(mat_a); LOC(mat_s); LOC(mat_e); LOC(ambient); LOC(power);
    LOC(lpos); LOC(ldir); LOC(ldif); LOC(lspc); LOC(lamb); LOC(latt); LOC(lspot);
    LOC(vbase); LOC(rstart); LOC(rslot);
#undef LOC
    GLF(UseProgram)(p);
    B.gc.prog = p;
    for (s = 0; s < GDL_MAX_STAGES; s++) {
        char name[16];
        GLint loc;
        snprintf(name, sizeof(name), "u_tex%d", s);
        loc = GLF(GetUniformLocation)(p, name);
        if (loc >= 0)
            GLF(Uniform1i)(loc, s);
    }
    for (s = 1; s < GDL_TEX0_SLOTS; s++) {
        char name[16];
        GLint loc;
        snprintf(name, sizeof(name), "u_tex0s%d", s);
        loc = GLF(GetUniformLocation)(p, name);
        if (loc >= 0)
            GLF(Uniform1i)(loc, GDL_MAX_STAGES + s - 1);
    }
    gdl_glb_program_count++;
    return pr;
}

static void set_uniforms(Prog *p, const GdlUniforms *u, int nlights)
{
    /* Most draws repeat the last draw's uniforms with this program. */
    if (p->have_u && p->last_nlights == nlights && memcmp(&p->last, u, sizeof(*u)) == 0)
        return;
    p->last = *u;
    p->last_nlights = nlights;
    p->have_u = 1;
#define V4(name) if (p->name >= 0) GLF(Uniform4fv)(p->name, 1, u->name)
    if (p->mvp >= 0) GLF(UniformMatrix4fv)(p->mvp, 1, GL_FALSE, u->mvp);
    if (p->mv >= 0) GLF(UniformMatrix4fv)(p->mv, 1, GL_FALSE, u->mv);
    V4(rhw); V4(rhwz); V4(fog); V4(fogcolor); V4(tfactor);
    V4(mat_d); V4(mat_a); V4(mat_s); V4(mat_e); V4(ambient);
#undef V4
    if (p->alpharef >= 0) GLF(Uniform1f)(p->alpharef, u->alpharef);
    if (p->power >= 0) GLF(Uniform1f)(p->power, u->power);
    if (nlights) {
#define VL(name) if (p->name >= 0) GLF(Uniform4fv)(p->name, nlights, u->name[0])
        VL(lpos); VL(ldir); VL(ldif); VL(lspc); VL(lamb); VL(latt); VL(lspot);
#undef VL
    }
}

/* ---- Textures ---- */

static GLenum wrap_mode(DWORD a)
{
    switch (a) {
    case D3DTADDRESS_MIRROR: return GL_MIRRORED_REPEAT;
    case D3DTADDRESS_CLAMP:
    case D3DTADDRESS_CLAMPTOEDGE: return GL_CLAMP_TO_EDGE;
#ifdef GDL_GLES
    case D3DTADDRESS_BORDER: return gdl_gles_border ? GL_CLAMP_TO_BORDER : GL_CLAMP_TO_EDGE;
#else
    case D3DTADDRESS_BORDER: return GL_CLAMP_TO_BORDER;
#endif
    default: return GL_REPEAT;
    }
}

static uint64_t tex_uploads, tex_upload_pixels;

/* ---- HD texture packs (docs/hd-textures.md) ----
 * A texture whose top level, as decoded, is in the pack is uploaded from
 * the pack instead: its levels as stored (BC7), or decoded to RGBA8 on a
 * GPU without BC7. GDL_HD_TEXTURES: auto (hd-textures.gtp next to gdl.ini,
 * or on the Switch in the app's folder), off, or a pack's path.
 * GDL_TEX_DUMP=<dir> writes each texture's top level once, named by its
 * key, as <key>_<w>x<h>_<fmt>.tga (32-bit, alpha kept): for checking keys
 * and packs. */

#ifdef __SWITCH__
const char *gdl_nx_path(const char *leaf);
#endif

static struct {
    int tried, off;
    GdlTexPack *pack;
    int bc7; /* 1 the GPU takes BC7, -1 it doesn't, 0 not tried yet */
    unsigned char *buf;
    size_t cap;
    uint32_t *rgba;
    size_t rgba_cap;
    const char *dump;
    uint64_t *dumped;
    size_t ndumped, dumped_cap;
    uint64_t used, missed;
    /* For the log (gdl_hd_textures_report): the pack's textures on the GPU
     * now and at most, and the time spent reading and uploading them. */
    uint64_t gpu_bytes, gpu_peak;
    double ms_total, ms_max;
    /* Where the time goes (the log's "hd upload" line): reads on the
     * render thread, reads the helper made ahead, GL calls. */
    uint64_t t_read, t_gl, nlev, rbytes, prefetched, t_pf_wait;
    /* Immutable storage for BC7 textures (glTexStorage2D, then each level
     * with glCompressedTexSubImage2D): on the Switch's driver each level of
     * a texture made level by level cost about 0.3 ms, and a quarter less
     * this way. GDL_HD_STORAGE=0: level by level. */
    int storage;
    void(GDL_GLAPI *tex_storage)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
    void(GDL_GLAPI *ctex_sub)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei, const void *);
} HD;

/* ---- HD pack reads ahead (GDL_HD_PREFETCH, on unless 0) ----
 * With the render thread, a level's textures reach it as a queue of
 * uploads, each with a copy of the game's bits. A helper thread (on the
 * interpolation helper's core: idle while a level loads) works down the
 * same queue ahead of the render thread: it decodes the top level, looks it
 * up in the pack and reads it, so the render thread finds the bytes in
 * memory and only uploads. On the Switch the pack reads were 0.56 s of the
 * A1 load (an SD card read for each texture), all on the render thread
 * before. The render thread checks the key itself and reads as before when
 * the helper's isn't the one it needs.
 *
 * Each upload the main thread posts takes a slot, in order. A slot is
 * queued (the helper may take it), busy (the helper is on it: the render
 * thread waits; the upload's bits in the queue stay put until it is done),
 * ready (the bytes are read, or there were none), or taken (the render
 * thread got to it first). The render thread frees it after the upload. */
#define PF_SLOTS 256
#define PF_MAX_BYTES (48u << 20) /* read ahead and not yet uploaded, at most */
enum { PF_FREE, PF_QUEUED, PF_BUSY, PF_READY, PF_TAKEN };

typedef struct PfSlot {
    SDL_atomic_t state;
    uint32_t seq; /* the upload's number (PFQ.posted when it was posted) */
    const void *c; /* the RtUpload */
    uint64_t key;
    const GdlTexPackEntry *e;
    unsigned char *buf; /* the entry's bytes, or NULL */
} PfSlot;

static PfSlot PF[PF_SLOTS];
static struct {
    int state; /* 0 not tried, 1 running, -1 off */
    SDL_Thread *th;
    SDL_sem *go;
    SDL_mutex *rd;        /* the pack's FILE: a seek and a read at a time */
    SDL_atomic_t pack;    /* 1 once HD.pack is open (the helper may use it) */
    SDL_atomic_t posted;  /* uploads posted (main thread) */
    SDL_atomic_t bytes;   /* read ahead, not yet freed */
    uint32_t next;        /* the main thread's next upload number */
} PFQ;

static int hd_pack_read(const GdlTexPackEntry *e, void *buf)
{
    int r;
    if (PFQ.rd)
        SDL_LockMutex(PFQ.rd);
    r = gdl_texpack_read(HD.pack, e, buf);
    if (PFQ.rd)
        SDL_UnlockMutex(PFQ.rd);
    return r;
}

static int hd_try(const char *path)
{
    if (!path || !*path)
        return 0;
    HD.pack = gdl_texpack_open(path);
    if (HD.pack) {
        const GdlTexPackHeader *h = gdl_texpack_header(HD.pack);
        printf("gdl: hd textures: %s (%u textures, %ux)\n", path, (unsigned)h->count, (unsigned)h->scale);
    }
    return HD.pack != NULL;
}

static void hd_open_body(void);

/* The pack's place next to gdl.ini (the launcher builds it there). */
static int hd_user_pack(char *path, size_t size)
{
    const char *cfg = gdl_config_path();
    size_t n = cfg ? strlen(cfg) : 0;

    while (n > 0 && cfg[n - 1] != '/' && cfg[n - 1] != '\\')
        n--;
    if (n == 0 || n + sizeof GDL_TEXPACK_FILE >= size)
        return 0;
    snprintf(path, size, "%.*s%s", (int)n, cfg, GDL_TEXPACK_FILE);
    return 1;
}

#ifdef __ANDROID__
/* Android: where adb can put one too, the app's external files folder
 * (adb push hd-textures.gtp /sdcard/Android/data/<package>/files/). */
static int hd_adb_pack(char *path, size_t size)
{
    const char *ext = SDL_AndroidGetExternalStoragePath();

    if (!ext || !*ext)
        return 0;
    snprintf(path, size, "%s/%s", ext, GDL_TEXPACK_FILE);
    return 1;
}
#endif

static void hd_open(void)
{
    hd_open_body();
    if (HD.pack)
        SDL_AtomicSet(&PFQ.pack, 1);
}

static void hd_open_body(void)
{
    const char *v = gdl_setting("GDL_HD_TEXTURES");
    const char *d = getenv("GDL_TEX_DUMP");

    HD.tried = 1;
    {
        const char *m = getenv("GDL_HD_STORAGE");
        void *p;
        p = SDL_GL_GetProcAddress("glTexStorage2D");
        memcpy(&HD.tex_storage, &p, sizeof p);
        p = SDL_GL_GetProcAddress("glCompressedTexSubImage2D");
        memcpy(&HD.ctex_sub, &p, sizeof p);
        HD.storage = HD.tex_storage && HD.ctex_sub && !(m && m[0] == '0');
    }
    HD.dump = d && *d ? d : NULL;
    HD.off = v && SDL_strcasecmp(v, "off") == 0;
    if (HD.off)
        return;
    if (v && *v && SDL_strcasecmp(v, "auto") != 0) {
        if (!hd_try(v))
            printf("gdl: hd textures: %s is not a texture pack\n", v);
        return;
    }
    {
        char path[1024];
        if (hd_user_pack(path, sizeof path) && hd_try(path))
            return;
#ifdef __ANDROID__
        if (hd_adb_pack(path, sizeof path) && hd_try(path))
            return;
#endif
    }
#ifdef __SWITCH__
    hd_try(gdl_nx_path("/" GDL_TEXPACK_FILE));
#endif
}

static int file_there(const char *path)
{
    FILE *f = path && *path ? fopen(path, "rb") : NULL;

    if (f)
        fclose(f);
    return f != NULL;
}

/* Options > Graphics > HD Textures: 1 if there is a pack to turn on or
 * off. The open one; else, where the game hasn't looked (hd_textures =
 * off, or no texture yet), a file where it would. */
static int hd_pack_there(void)
{
    const char *v = gdl_setting("GDL_HD_TEXTURES");
    char path[1024];

    if (HD.pack)
        return 1;
#ifndef __ANDROID__
    if (HD.tried && !HD.off)
        return 0;
#endif
    /* On Android a pack imported as the game runs (HdPack.java) is there
     * for the next start. */
    if (v && *v && SDL_strcasecmp(v, "auto") != 0 && SDL_strcasecmp(v, "off") != 0)
        return file_there(v);
    if (hd_user_pack(path, sizeof path) && file_there(path))
        return 1;
#ifdef __ANDROID__
    return hd_adb_pack(path, sizeof path) && file_there(path);
#elif defined(__SWITCH__)
    return file_there(gdl_nx_path("/" GDL_TEXPACK_FILE));
#else
    return 0;
#endif
}

static void hd_dump(uint64_t key, int w, int h, uint32_t fmt, const uint32_t *rgba)
{
    char path[1024];
    unsigned char hdr[18];
    FILE *f;
    size_t i;

    for (i = 0; i < HD.ndumped; i++)
        if (HD.dumped[i] == key)
            return;
    if (HD.ndumped == HD.dumped_cap) {
        size_t nc = HD.dumped_cap ? HD.dumped_cap * 2 : 256;
        uint64_t *nd = (uint64_t *)realloc(HD.dumped, nc * sizeof(uint64_t));
        if (!nd)
            return;
        HD.dumped = nd;
        HD.dumped_cap = nc;
    }
    HD.dumped[HD.ndumped++] = key;
    snprintf(path, sizeof(path), "%s/%016llx_%dx%d_%s.tga", HD.dump, (unsigned long long)key, w, h,
             gdl_texfmt_name(fmt));
    f = fopen(path, "wb");
    if (!f)
        return;
    memset(hdr, 0, sizeof(hdr));
    hdr[2] = 2;
    hdr[12] = (unsigned char)w; hdr[13] = (unsigned char)(w >> 8);
    hdr[14] = (unsigned char)h; hdr[15] = (unsigned char)(h >> 8);
    hdr[16] = 32;
    hdr[17] = 0x28; /* top-left origin, 8 alpha bits */
    fwrite(hdr, 1, sizeof(hdr), f);
    for (i = 0; i < (size_t)w * (size_t)h; i++) {
        const unsigned char *s = (const unsigned char *)(rgba + i);
        unsigned char px[4];
        px[0] = s[2]; px[1] = s[1]; px[2] = s[0]; px[3] = s[3];
        fwrite(px, 1, 4, f);
    }
    fclose(f);
}

void gdl_hd_textures_report(void)
{
    if (!HD.pack)
        return;
    printf("gdl: hd textures: %llu from the pack, %llu not in it; %.1f MB on the GPU (%.1f MB at most); "
           "%.0f ms reading and uploading, %.1f ms at most\n",
           (unsigned long long)HD.used, (unsigned long long)HD.missed, HD.gpu_bytes / 1048576.0,
           HD.gpu_peak / 1048576.0, HD.ms_total, HD.ms_max);
    {
        double f = 1000.0 / (double)SDL_GetPerformanceFrequency();
        printf("gdl: hd upload: %llu read ahead (%.0f ms waiting for them), %.0f ms reading here (%.1f MB), "
               "%.0f ms in GL (%llu levels%s)\n",
               (unsigned long long)HD.prefetched, HD.t_pf_wait * f, HD.t_read * f, HD.rbytes / 1048576.0,
               HD.t_gl * f, (unsigned long long)HD.nlev, HD.storage ? ", immutable storage" : "");
    }
}

int gdl_hd_textures_off(void)
{
    const char *v;

    if (HD.tried)
        return HD.off;
    v = gdl_setting("GDL_HD_TEXTURES");
    return v && SDL_strcasecmp(v, "off") == 0;
}

/* The slot of the upload the render thread is on (rt_upload), if the
 * helper read ahead for it. */
static PfSlot *pf_cur;

/* Uploads t from the pack if its top level (rgba) is there; 1 if it was. */
static int hd_upload(GdlTexture *t, const uint32_t *rgba)
{
    const GdlTexPackEntry *e;
    const unsigned char *p, *data;
    uint64_t key, t0, tg, gpu = 0;
    int w, h, l;
    double ms;

    if (!HD.tried)
        hd_open();
    if (!HD.pack && !HD.dump)
        return 0;
    key = gdl_texpack_key(rgba, t->level_w[0], t->level_h[0]);
    if (HD.dump)
        hd_dump(key, t->level_w[0], t->level_h[0], t->fmt, rgba);
    if (!HD.pack)
        return 0;
    t0 = SDL_GetPerformanceCounter();
    if (pf_cur && pf_cur->buf && pf_cur->key == key) {
        e = pf_cur->e;
        data = pf_cur->buf;
        HD.prefetched++;
    } else {
        e = gdl_texpack_find(HD.pack, key);
        if (!e || e->levels < 1 || e->levels > 16) {
            HD.missed++;
            return 0;
        }
        if (e->size > HD.cap) {
            unsigned char *nb = (unsigned char *)realloc(HD.buf, e->size);
            if (!nb)
                return 0;
            HD.buf = nb;
            HD.cap = e->size;
        }
        if (hd_pack_read(e, HD.buf) != 0)
            return 0;
        data = HD.buf;
        HD.t_read += SDL_GetPerformanceCounter() - t0;
        HD.rbytes += e->size;
    }
    tg = SDL_GetPerformanceCounter();
    p = data;
    w = e->width;
    h = e->height;
    if (e->format == GDL_TEXPACK_BC7 && HD.bc7 > 0 && HD.storage && !t->immut) {
        /* Immutable: a later upload of this texture makes a new one
         * (upload_texture_body). */
        HD.tex_storage(GL_TEXTURE_2D, e->levels, GL_COMPRESSED_RGBA_BPTC_UNORM, w, h);
        for (l = 0; l < e->levels; l++) {
            uint32_t sz = gdl_texpack_level_size(e->format, w, h);
            if ((size_t)(p - data) + sz > e->size)
                break;
            HD.ctex_sub(GL_TEXTURE_2D, l, 0, 0, w, h, GL_COMPRESSED_RGBA_BPTC_UNORM, (GLsizei)sz, p);
            gpu += sz;
            p += sz;
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
        t->immut = 1;
    } else {
        for (l = 0; l < e->levels; l++) {
            uint32_t sz = gdl_texpack_level_size(e->format, w, h);
            if ((size_t)(p - data) + sz > e->size)
                break;
            if (e->format == GDL_TEXPACK_BC7 && HD.bc7 >= 0) {
                int tries = 16;
                while (HD.bc7 == 0 && tries-- > 0 && GLF(GetError)() != GL_NO_ERROR) {
                }
                GLF(CompressedTexImage2D)(GL_TEXTURE_2D, l, GL_COMPRESSED_RGBA_BPTC_UNORM, w, h, 0, (GLsizei)sz, p);
                if (HD.bc7 == 0) {
                    HD.bc7 = GLF(GetError)() == GL_NO_ERROR ? 1 : -1;
                    if (HD.bc7 < 0)
                        printf("gdl: hd textures: the GPU has no BC7; decoding them instead\n");
                }
            }
            if (e->format == GDL_TEXPACK_BC7 && HD.bc7 < 0) {
                size_t need = (size_t)w * (size_t)h;
                if (need > HD.rgba_cap) {
                    uint32_t *nb = (uint32_t *)realloc(HD.rgba, need * 4);
                    if (!nb)
                        return 0;
                    HD.rgba = nb;
                    HD.rgba_cap = need;
                }
                gdl_texpack_bc7_to_rgba(p, w, h, HD.rgba);
                GLF(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, HD.rgba);
            } else if (e->format == GDL_TEXPACK_RGBA8) {
                GLF(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
            }
            gpu += e->format == GDL_TEXPACK_BC7 && HD.bc7 >= 0 ? sz : (uint64_t)w * h * 4;
            p += sz;
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
    }
    HD.nlev += (uint64_t)l;
    HD.t_gl += SDL_GetPerformanceCounter() - tg;
    if (l == 0)
        return 0;
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, l - 1);
    t->hd = 1;
    HD.gpu_bytes += gpu;
    t->hd_bytes = (uint32_t)gpu;
    if (HD.gpu_bytes > HD.gpu_peak)
        HD.gpu_peak = HD.gpu_bytes;
    ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    HD.ms_total += ms;
    if (ms > HD.ms_max)
        HD.ms_max = ms;
    HD.used++;
    return 1;
}

static void upload_texture_body(GdlTexture *t, const GdlPalette *pal);

static void upload_texture(GdlTexture *t, const GdlPalette *pal)
{
    uint64_t t0 = gdl_ls_t0();

    upload_texture_body(t, pal);
    gdl_ls_add(GDL_LS_TEX, t0, (uint64_t)t->width * (uint64_t)t->height);
}

static void upload_texture_body(GdlTexture *t, const GdlPalette *pal)
{
    uint32_t palette[256];
    int l, glyph = -1, piece = -1, face;

    RT_CHECK();
    tex_uploads++;
    tex_upload_pixels += (uint64_t)t->width * (uint64_t)t->height;
    size_t need = (size_t)t->width * (size_t)t->height;

    if (t->gl_tex && t->immut == 1) {
        /* An HD upload's storage can't be specified again: a new texture,
         * and level by level from now on (a texture uploaded again, a
         * palette animation, would otherwise make a new one each time).
         * Batches hold the GdlTexture, not the name. */
        int s;
        for (s = 0; s < GDL_MAX_STAGES + GDL_TEX0_SLOTS - 1; s++)
            if (B.gc.tex[s] == t->gl_tex)
                B.gc.tex[s] = (GLuint)-1;
        GLF(DeleteTextures)(1, &t->gl_tex);
        t->gl_tex = 0;
        t->immut = 2;
    }
    if (!t->gl_tex) {
        GLF(GenTextures)(1, &t->gl_tex);
        t->samp_wrap_s = t->samp_wrap_t = t->samp_min = t->samp_mag = t->samp_aniso = 0;
    }
    if (need > B.decode_cap) {
        uint32_t *nb = (uint32_t *)realloc(B.decode, need * sizeof(uint32_t));
        if (!nb)
            return;
        B.decode = nb;
        B.decode_cap = need;
    }
    memset(palette, 0, sizeof(palette));
    if (pal)
        memcpy(palette, pal->colors, (size_t)pal->count * sizeof(uint32_t));
    GLF(BindTexture)(GL_TEXTURE_2D, t->gl_tex);
    HD.gpu_bytes -= t->hd_bytes;
    t->hd_bytes = 0;
    t->hd = 0;
    for (l = 0; l < t->levels; l++) {
        int w = t->level_w[l], h = t->level_h[l];
        if (glyph >= 0) {
            gdl_button_glyph_level(glyph, l, w, h, B.decode);
        } else if (piece >= 0) {
            gdl_controller_piece_level(piece, l, w, h, B.decode);
        } else {
            uint64_t t0 = gdl_ls_t0();
            int bad = gdl_texfmt_decode(t->fmt, t->mem + t->level_off[l], w, h, t->level_pitch[l],
                                        t->paletted ? palette : NULL, B.decode) != 0;
            gdl_ls_add(GDL_LS_DECODE, t0, (uint64_t)w * (uint64_t)h);
            if (bad)
                memset(B.decode, 0xFF, (size_t)w * (size_t)h * 4);
            /* The game's face-button pictures, as the Switch's or as the
             * remapped buttons (button_glyphs.c), before an HD pack's copy,
             * which is the Xbox picture upscaled. */
            else if (l == 0 && t->paletted && (face = gdl_button_glyph_face(t, B.decode)) >= 0) {
                t->glyph_face = face + 1;
                gdl_button_glyph_keep(face, B.decode);
                t->glyph_sig = gdl_button_glyph_sig(face);
                if (gdl_button_glyph_swapped(face)) {
                    glyph = face;
                    gdl_button_glyph_level(glyph, 0, w, h, B.decode);
                } else if (hd_upload(t, B.decode)) {
                    t->dirty = 0;
                    t->upload_pal = pal;
                    t->upload_pal_ver = pal ? pal->version : 0;
                    return;
                }
            }
            /* And the controller picture, as a Pro Controller (controller_picture.c). */
            else if (l == 0 && t->paletted && gdl_button_glyphs_on() &&
                     (piece = gdl_controller_piece(t)) >= 0)
                gdl_controller_piece_level(piece, 0, w, h, B.decode);
            else if (l == 0 && hd_upload(t, B.decode)) {
                t->dirty = 0;
                t->upload_pal = pal;
                t->upload_pal_ver = pal ? pal->version : 0;
                return;
            }
        }
        GLF(TexImage2D)(GL_TEXTURE_2D, l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, B.decode);
    }
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, t->levels - 1);
    t->dirty = 0;
    t->upload_pal = pal;
    t->upload_pal_ver = pal ? pal->version : 0;
}

static void bind_stage(int s, GdlTexture *t, const GdlPalette *pal, const DWORD *ts)
{
    GLenum ws, wt, mag, min;

    if (B.gc.unit != s) {
        GLF(ActiveTexture)(GL_TEXTURE0 + (GLenum)s);
        B.gc.unit = s;
    }
    /* On the render thread the main thread decides on uploads and posts
     * them with a copy of the bits (rt_upload). */
    if (!gdl_rt_here()) {
        /* A face-button picture whose button was remapped since its upload. */
        if (t->glyph_face && t->glyph_sig != gdl_button_glyph_sig(t->glyph_face - 1))
            t->dirty = 1;
        if (t->dirty || (t->paletted && (t->upload_pal != pal || (pal && t->upload_pal_ver != pal->version)))) {
            upload_texture(t, pal);
            B.gc.tex[s] = t->gl_tex;
        }
    }
    if (B.gc.tex[s] != t->gl_tex) {
        GLF(BindTexture)(GL_TEXTURE_2D, t->gl_tex);
        B.gc.tex[s] = t->gl_tex;
    }
    ws = wrap_mode(ts[D3DTSS_ADDRESSU]);
    wt = wrap_mode(ts[D3DTSS_ADDRESSV]);
    mag = ts[D3DTSS_MAGFILTER] == D3DTEXF_POINT ? GL_NEAREST : GL_LINEAR;
    min = ts[D3DTSS_MINFILTER] == D3DTEXF_POINT ? GL_NEAREST : GL_LINEAR;
    if (t->levels > 1 && ts[D3DTSS_MIPFILTER] != D3DTEXF_NONE) {
        int lin = ts[D3DTSS_MIPFILTER] != D3DTEXF_POINT;
        min = min == GL_NEAREST ? (lin ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST)
                                : (lin ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST);
    }
    /* An HD texture is several times the game's size, so it is always
     * drawn through its mips, even where the game's own had none. */
    if (t->hd && (min == GL_LINEAR || min == GL_NEAREST))
        min = min == GL_LINEAR ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST;
    if (t->samp_wrap_s != ws) {
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)ws);
        t->samp_wrap_s = ws;
    }
    if (t->samp_wrap_t != wt) {
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)wt);
        t->samp_wrap_t = wt;
    }
    if (t->samp_mag != mag) {
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)mag);
        t->samp_mag = mag;
    }
    if (t->samp_min != min) {
        GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)min);
        t->samp_min = min;
    }
    /* GDL_ANISOTROPY on smoothed textures; point-sampled ones stay as the
     * game set them. */
    if (B.aniso > 1 || t->samp_aniso > 1) { /* > 1 before: turned down since */
        uint32_t a = min == GL_NEAREST || min == GL_NEAREST_MIPMAP_NEAREST ? 1u : (uint32_t)B.aniso;
        if (t->samp_aniso != a) {
            GLfloat f = (GLfloat)a;
            GLF(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, &f);
            t->samp_aniso = a;
        }
    }
    if (ws == GL_CLAMP_TO_BORDER) {
        float c[4];
        gdl_color_to_vec4(ts[D3DTSS_BORDERCOLOR], c);
        GLF(TexParameterfv)(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, c);
    }
}

static void glb_texture_free_body(GdlTexture *t)
{
    int s;

    if (OV.tex == t)
        OV.tex = NULL; /* its surface is gone: the overlay is off */
    HD.gpu_bytes -= t->hd_bytes;
    t->hd_bytes = 0;

    if (!B.ready || !t->gl_tex)
        return;
    gdl_glb_flush();
    for (s = 0; s < GDL_MAX_STAGES + GDL_TEX0_SLOTS - 1; s++)
        if (B.gc.tex[s] == t->gl_tex)
            B.gc.tex[s] = (GLuint)-1;
    GLF(DeleteTextures)(1, &t->gl_tex);
    t->gl_tex = 0;
}

/* ---- Draw ---- */

static void apply_render_state(const DWORD *rs)
{
    int blend = rs[D3DRS_ALPHABLENDENABLE] != 0;
    int depth = rs[D3DRS_ZENABLE] != D3DZB_FALSE;

    set_cap(&B.gc.scissor, GL_SCISSOR_TEST, 0);
    set_cap(&B.gc.blend, GL_BLEND, blend);
    if (blend) {
        GLenum s = (GLenum)rs[D3DRS_SRCBLEND], d = (GLenum)rs[D3DRS_DESTBLEND], eq = (GLenum)rs[D3DRS_BLENDOP];
        if (B.gc.blend_s != s || B.gc.blend_d != d) {
            GLF(BlendFunc)(s, d);
            B.gc.blend_s = s;
            B.gc.blend_d = d;
        }
        if (B.gc.blend_eq != eq) {
            GLF(BlendEquation)(eq);
            B.gc.blend_eq = eq;
        }
    }
    set_cap(&B.gc.depth_test, GL_DEPTH_TEST, depth);
    if (depth && B.gc.depth_func != (GLenum)rs[D3DRS_ZFUNC]) {
        GLF(DepthFunc)((GLenum)rs[D3DRS_ZFUNC]);
        B.gc.depth_func = (GLenum)rs[D3DRS_ZFUNC];
    }
    set_depth_mask(depth && rs[D3DRS_ZWRITEENABLE] != 0);
    set_color_mask(rs[D3DRS_COLORWRITEENABLE]);
    /* D3D culls faces wound like CULLMODE; call that winding GL's front. */
    set_cap(&B.gc.cull, GL_CULL_FACE, rs[D3DRS_CULLMODE] == D3DCULL_CW || rs[D3DRS_CULLMODE] == D3DCULL_CCW);
    if (B.gc.cull && B.gc.front_face != (GLenum)rs[D3DRS_CULLMODE]) {
        GLF(FrontFace)((GLenum)rs[D3DRS_CULLMODE]);
        GLF(CullFace)(GL_FRONT);
        B.gc.front_face = (GLenum)rs[D3DRS_CULLMODE];
    }
    set_cap(&B.gc.stencil, GL_STENCIL_TEST, rs[D3DRS_STENCILENABLE] != 0);
    if (B.gc.stencil) {
        GLenum f = (GLenum)rs[D3DRS_STENCILFUNC];
        GLint ref = (GLint)rs[D3DRS_STENCILREF];
        GLuint m = (GLuint)rs[D3DRS_STENCILMASK];
        if (B.gc.st_func != f || B.gc.st_ref != ref || B.gc.st_mask != m) {
            GLF(StencilFunc)(f, ref, m);
            B.gc.st_func = f, B.gc.st_ref = ref, B.gc.st_mask = m;
        }
        if (B.gc.st_fail != rs[D3DRS_STENCILFAIL] || B.gc.st_zfail != rs[D3DRS_STENCILZFAIL] ||
            B.gc.st_pass != rs[D3DRS_STENCILPASS]) {
            GLF(StencilOp)((GLenum)rs[D3DRS_STENCILFAIL], (GLenum)rs[D3DRS_STENCILZFAIL],
                           (GLenum)rs[D3DRS_STENCILPASS]);
            B.gc.st_fail = (GLenum)rs[D3DRS_STENCILFAIL];
            B.gc.st_zfail = (GLenum)rs[D3DRS_STENCILZFAIL];
            B.gc.st_pass = (GLenum)rs[D3DRS_STENCILPASS];
        }
        set_stencil_wmask((GLuint)rs[D3DRS_STENCILWRITEMASK]);
    }
}

/* Copies n bytes into the ring bound at target, at the next multiple of
 * align, and returns where; -1 if it can't. Past the end the ring starts
 * again on fresh storage (orphaned), so a draw never writes over bytes an
 * earlier draw may still be reading. */
static int stream_mode; /* 0 unset, 1 BufferSubData, 2 unsynchronized map */

static GLintptr stream(GLenum target, GLintptr *off, const void *data, size_t n, size_t align)
{
    GLintptr o = (GLintptr)((((size_t)*off + align - 1) / align) * align);
    int wrap;

    if (n == 0 || n > RING_BYTES)
        return -1;
    if (B.persistent) {
        int k = target == GL_ARRAY_BUFFER ? 0 : 1, q;
        if ((size_t)o + n > RING_BYTES)
            o = 0;
        /* Entering a new quarter: fence the one being left, and wait until
         * the GPU has finished with what was drawn from this one last time
         * round (the ring is 16 MB; a frame uses well under one). */
        q = (int)(((size_t)o + n - 1) / RING_QUARTER);
        if (q != B.ring[k].quarter) {
            int from = B.ring[k].quarter;
            if (B.ring[k].fence[from])
                GLF(DeleteSync)(B.ring[k].fence[from]);
            B.ring[k].fence[from] = GLF(FenceSync)(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            while (from != q) {
                from = (from + 1) & 3;
                if (B.ring[k].fence[from]) {
                    GLF(ClientWaitSync)(B.ring[k].fence[from], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
                    GLF(DeleteSync)(B.ring[k].fence[from]);
                    B.ring[k].fence[from] = 0;
                }
            }
            B.ring[k].quarter = q;
        }
        memcpy(B.ring[k].map + o, data, n);
        *off = o + (GLintptr)n;
        return o;
    }
    if (!stream_mode) {
        /* GDL_GFX_STREAM=map or subdata. Mapping is cheap on Mesa (the
         * Switch) and costly on desktop drivers, where BufferSubData is.
         * Apple's GL (4.1 over Metal, no buffer storage) waits in each
         * BufferSubData for the GPU: A1 took 19 ms of draws a frame that
         * way and 0.6 ms mapped, so the game kept no time for the frame
         * in between (29.2 pictures a second, 54 mapped). */
        /* GDL_GFX_STREAM=append (Android's default) or orphan. Mali drivers
         * copy the whole 16 MB ring when a buffer the GPU still reads is
         * written: on an RG552 (Mali-T860) BufferSubData grew GPU memory by
         * GBs until Android killed the game, and maps with an invalidate
         * bit kept a driver thread copying, at 8 of the game's 30 frames a
         * second. Unsynchronized maps of untouched ranges without one
         * (append) copy nothing: 59 pictures a second in A1, against 53
         * with each draw's bytes in a buffer of their own (orphan). */
        const char *e = getenv("GDL_GFX_STREAM");
        if (e && strcmp(e, "orphan") == 0)
            stream_mode = 3;
        else if (e && strcmp(e, "append") == 0)
            stream_mode = 4;
#if defined(__SWITCH__) || defined(__APPLE__)
        else
            stream_mode = e && strcmp(e, "subdata") == 0 ? 1 : 2;
#elif defined(GDL_GLES)
        else
            stream_mode = e && strcmp(e, "map") == 0 ? 2 : e && strcmp(e, "subdata") == 0 ? 1 : 4;
#else
        else
            stream_mode = e && strcmp(e, "map") == 0 ? 2 : 1;
#endif
    }
    if (stream_mode == 3) {
        GLF(BufferData)(target, (GLsizeiptr)n, data, GL_STREAM_DRAW);
        *off = 0;
        return 0;
    }
    wrap = (size_t)o + n > RING_BYTES;
    if (wrap)
        o = 0;
    if (stream_mode == 4) {
        /* GDL_GFX_STREAM=append: unsynchronized maps of ranges nothing has
         * used since the ring was last orphaned, no invalidate bits; the
         * whole ring orphaned when it wraps. */
        void *p;
        if (wrap)
            GLF(BufferData)(target, RING_BYTES, NULL, GL_STREAM_DRAW);
        p = GLF(MapBufferRange)(target, o, (GLsizeiptr)n, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
        if (!p)
            return -1;
        memcpy(p, data, n);
        GLF(UnmapBuffer)(target);
    } else if (stream_mode == 2) {
        GLbitfield f = GL_MAP_WRITE_BIT | (wrap ? GL_MAP_INVALIDATE_BUFFER_BIT
                                                : GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
        void *p = GLF(MapBufferRange)(target, o, (GLsizeiptr)n, f);
        if (!p)
            return -1;
        memcpy(p, data, n);
        GLF(UnmapBuffer)(target);
    } else {
        if (wrap)
            GLF(BufferData)(target, RING_BYTES, NULL, GL_STREAM_DRAW);
        GLF(BufferSubData)(target, o, (GLsizeiptr)n, data);
    }
    *off = o + (GLintptr)n;
    return o;
}

static void set_attribs(const GdlFvfLayout *l)
{
    int i, stride = l->stride;

#define ATTR(loc, off, n, type, norm)                                                                  \
    do {                                                                                               \
        if ((off) >= 0) {                                                                              \
            GLF(EnableVertexAttribArray)(loc);                                                         \
            GLF(VertexAttribPointer)(loc, n, type, norm, stride, (const void *)(intptr_t)(off));       \
        } else {                                                                                       \
            GLF(DisableVertexAttribArray)(loc);                                                        \
        }                                                                                              \
    } while (0)
    ATTR(0, l->pos_off, l->pos_comps, GL_FLOAT, GL_FALSE);
    ATTR(1, l->normal_off, 3, GL_FLOAT, GL_FALSE);
    ATTR(2, l->diffuse_off, 4, GL_UNSIGNED_BYTE, GL_TRUE);
    ATTR(3, l->specular_off, 4, GL_UNSIGNED_BYTE, GL_TRUE);
    for (i = 0; i < 4; i++)
        ATTR((GLuint)(4 + i), i < l->ntex ? l->tex_off[i] : -1, l->tex_comps[i] ? l->tex_comps[i] : 2, GL_FLOAT,
             GL_FALSE);
#undef ATTR
}

/* The GL side of one draw, with the state it was made under: shader key,
 * uniforms, D3D render and texture state, textures and palettes. */
/* GL draws made, and the draws the game asked for (gdl_glb_report). */
static uint64_t gl_draws, game_draws, gl_ticks;
static uint64_t why_n[8]; /* GDL_GFX_WHY */

static void submit_gl(const GdlShaderKey *key, const GdlFvfLayout *layout, const GdlUniforms *u, const DWORD *rs,
                      const DWORD (*ts)[D3DTSS_MAX], GdlTexture *const *tex, const GdlPalette *const *pal,
                      unsigned gl_mode, const uint8_t *verts, size_t vbytes, const uint32_t *idx, int nidx,
                      int count);

static void post_submit(const GdlShaderKey *key, const GdlFvfLayout *layout, const GdlUniforms *u, const DWORD *rs,
                        const DWORD (*ts)[D3DTSS_MAX], GdlTexture *const *tex, const GdlPalette *const *pal,
                        unsigned gl_mode, const uint8_t *verts, size_t vbytes, const uint32_t *idx, int nidx,
                        int count);

/* A batch across stage 0 texture changes (key->tex0_slots), for submit_gl:
 * its textures and palettes by slot, and where each run of draws starts
 * (in vertices from the batch's first) with its slot. */
typedef struct Tex0Slots {
    int nslot, nrun;
    GdlTexture *tex[GDL_TEX0_SLOTS];
    const GdlPalette *pal[GDL_TEX0_SLOTS];
    GLint rstart[GDL_TEX0_RUNS], rslot[GDL_TEX0_RUNS];
} Tex0Slots;
static const Tex0Slots *submit_slots;
static uint64_t tex0_batches, tex0_runs; /* gdl_glb_report */

static void submit(const GdlShaderKey *key, const GdlFvfLayout *layout, const GdlUniforms *u, const DWORD *rs,
                   const DWORD (*ts)[D3DTSS_MAX], GdlTexture *const *tex, const GdlPalette *const *pal,
                   unsigned gl_mode, const uint8_t *verts, size_t vbytes, const uint32_t *idx, int nidx, int count)
{
    uint64_t t0;

    if (gdl_rt_posting()) {
        post_submit(key, layout, u, rs, ts, tex, pal, gl_mode, verts, vbytes, idx, nidx, count);
        return;
    }
    t0 = SDL_GetPerformanceCounter();
    submit_gl(key, layout, u, rs, ts, tex, pal, gl_mode, verts, vbytes, idx, nidx, count);
    gl_ticks += SDL_GetPerformanceCounter() - t0;
    gl_draws++;
}

/* Running totals, for the interpolation report's second-pass share. */
void gdl_glb_counts(uint64_t *game, uint64_t *gl, uint64_t *ticks)
{
    *game = game_draws;
    *gl = gl_draws;
    *ticks = gl_ticks;
}

void gdl_glb_report(void)
{
    if (!game_draws)
        return;
    if (why_n[7])
        fprintf(stderr, "gdl: gfx: of %llu state checks: key %llu, mvp %llu, other uniforms %llu, texture %llu, "
                        "palette %llu, render state %llu, texture state %llu\n",
                (unsigned long long)why_n[7], (unsigned long long)why_n[0], (unsigned long long)why_n[1],
                (unsigned long long)why_n[2], (unsigned long long)why_n[3], (unsigned long long)why_n[4],
                (unsigned long long)why_n[5], (unsigned long long)why_n[6]);
    fprintf(stderr, "gdl: gfx: %llu texture uploads, %llu pixels\n", (unsigned long long)tex_uploads,
            (unsigned long long)tex_upload_pixels);
    if (tex0_batches)
        fprintf(stderr, "gdl: gfx: %llu batches across stage 0 texture changes, %.1f runs each\n",
                (unsigned long long)tex0_batches, (double)tex0_runs / (double)tex0_batches);
    fprintf(stderr, "gdl: gfx: %llu draws from the game, %llu to GL (%.1f each), %.2f s in GL submits\n",
            (unsigned long long)game_draws, (unsigned long long)gl_draws, (double)game_draws / (gl_draws ? gl_draws : 1),
            (double)gl_ticks / (double)SDL_GetPerformanceFrequency());
}

/* GDL_RT_STATS=1: submit_gl's time by part, ticks (gdl_glb_prof_report). */
static int gp_on = -1;
static uint64_t gp_t[6], gp_n, gp_last;
#define GP_MARK(i)                                                                                     \
    do {                                                                                               \
        if (gp_on > 0) {                                                                               \
            uint64_t now_ = SDL_GetPerformanceCounter();                                               \
            gp_t[i] += now_ - gp_last;                                                                 \
            gp_last = now_;                                                                            \
        }                                                                                              \
    } while (0)

/* GDL_RT_STATS: draws posted with a state change, those with a part that
 * changed, and the state's bytes posted (post_draw). */
static uint64_t parts_draws, parts_sent, parts_bytes_sent;

void gdl_glb_prof_report(void)
{
    double f = (double)SDL_GetPerformanceFrequency() / 1000.0;
    if (gp_on < 0) {
        const char *e = getenv("GDL_RT_STATS");
        gp_on = e && e[0] == '1';
    }
    if (gp_on <= 0)
        return;
    if (why_n[7])
        printf("gdl: gfx: of %llu breaks: key %llu, mvp %llu, other uniforms %llu, texture %llu, palette %llu, "
               "render state %llu, texture state %llu\n",
               (unsigned long long)why_n[7], (unsigned long long)why_n[0], (unsigned long long)why_n[1],
               (unsigned long long)why_n[2], (unsigned long long)why_n[3], (unsigned long long)why_n[4],
               (unsigned long long)why_n[5], (unsigned long long)why_n[6]);
    printf("gdl: gl submit: per frame %.1f submits; ms: program+state %.2f, uniforms %.2f, textures %.2f, "
           "vertices+indices %.2f, layout, run uniforms and indices %.2f, draw call %.2f\n",
           gp_n / 300.0, gp_t[0] / f / 300, gp_t[1] / f / 300, gp_t[2] / f / 300, gp_t[3] / f / 300,
           gp_t[4] / f / 300, gp_t[5] / f / 300);
    if (parts_draws)
        printf("gdl: render thread state: per frame %.1f draws with a state change, %.1f sent, %.1f KB of state\n",
               parts_draws / 300.0, parts_sent / 300.0, parts_bytes_sent / 1024.0 / 300.0);
    parts_draws = parts_sent = parts_bytes_sent = 0;
    memset(gp_t, 0, sizeof(gp_t));
    gp_n = 0;
}

static void submit_gl(const GdlShaderKey *key, const GdlFvfLayout *layout, const GdlUniforms *u, const DWORD *rs,
                      const DWORD (*ts)[D3DTSS_MAX], GdlTexture *const *tex, const GdlPalette *const *pal,
                      unsigned gl_mode, const uint8_t *verts, size_t vbytes, const uint32_t *idx, int nidx,
                      int count)
{
    size_t stride = (size_t)layout->stride;
    GLintptr vo, io;
    Prog *p;
    int s;

    if (gp_on > 0) {
        gp_last = SDL_GetPerformanceCounter();
        gp_n++;
    }
    p = (Prog *)gdl_prog_cache_get(&B.cache, key, make_prog, NULL);
    if (!p)
        return;
    /* The FBO, VAO and ring stay bound between draws; present, clear and
     * read-back clear B.bound when they bind something else. */
    if (!B.bound) {
        GLF(BindFramebuffer)(GL_FRAMEBUFFER, B.target);
        GLF(BindVertexArray)(B.vao);
        GLF(BindBuffer)(GL_ARRAY_BUFFER, B.vbo);
        B.bound = 1;
    }
    apply_render_state(rs);
    if (B.gc.prog != p->id) {
        GLF(UseProgram)(p->id);
        B.gc.prog = p->id;
    }
    GP_MARK(0);
    set_uniforms(p, u, key->nlights);
    GP_MARK(1);
    for (s = 0; s < GDL_MAX_STAGES; s++)
        if (key->stage[s].has_tex && tex[s])
            bind_stage(s, key->tex0_slots && s == 0 ? submit_slots->tex[0] : tex[s],
                       key->tex0_slots && s == 0 ? submit_slots->pal[0] : pal[s], ts[s]);
    if (key->tex0_slots)
        for (s = 1; s < submit_slots->nslot; s++)
            bind_stage(GDL_MAX_STAGES + s - 1, submit_slots->tex[s], submit_slots->pal[s], ts[0]);
    GP_MARK(2);

    vo = stream(GL_ARRAY_BUFFER, &B.voff, verts, vbytes, stride);
    GP_MARK(3);
    if (vo < 0)
        return;
    if (key->tex0_slots) {
        /* runs past the batch's: never reached */
        GLint rs_[GDL_TEX0_RUNS], rl_[GDL_TEX0_RUNS];
        int r;
        for (r = 0; r < GDL_TEX0_RUNS; r++) {
            rs_[r] = r < submit_slots->nrun ? submit_slots->rstart[r] : 0x7FFFFFFF;
            rl_[r] = r < submit_slots->nrun ? submit_slots->rslot[r] : 0;
        }
        if (p->vbase >= 0)
            GLF(Uniform1i)(p->vbase, (GLint)(vo / (GLintptr)stride));
        if (p->rstart >= 0)
            GLF(Uniform1iv)(p->rstart, GDL_TEX0_RUNS, rs_);
        if (p->rslot >= 0)
            GLF(Uniform1iv)(p->rslot, GDL_TEX0_RUNS, rl_);
    }
    /* The pointers start at the ring's start; each draw's vertices sit at a
     * whole number of strides from it. */
    if (!B.have_layout || memcmp(&B.layout, layout, sizeof(B.layout)) != 0) {
        set_attribs(layout);
        B.layout = *layout;
        B.have_layout = 1;
    }
    if (idx) {
#ifdef GDL_GLES
        if (!GLF(DrawElementsBaseVertex)) {
            static uint32_t *rebased;
            static int cap;
            uint32_t base = (uint32_t)(vo / (GLintptr)stride);
            int i;
            if (nidx > cap) {
                uint32_t *n = (uint32_t *)realloc(rebased, (size_t)nidx * 4);
                if (!n)
                    return;
                rebased = n;
                cap = nidx;
            }
            for (i = 0; i < nidx; i++)
                rebased[i] = idx[i] + base;
            idx = rebased;
        }
#endif
        io = stream(GL_ELEMENT_ARRAY_BUFFER, &B.ioff, idx, (size_t)nidx * 4, 4);
        if (io < 0)
            return;
        GP_MARK(4);
#ifdef GDL_GLES
        if (!GLF(DrawElementsBaseVertex)) {
            /* ES 3.0 without the extension: the base added to the indices. */
            GLF(DrawElements)(gl_mode, nidx, GL_UNSIGNED_INT, (const void *)io);
            GP_MARK(5);
            return;
        }
#endif
        GLF(DrawElementsBaseVertex)(gl_mode, nidx, GL_UNSIGNED_INT, (const void *)io, (GLint)(vo / (GLintptr)stride));
    } else {
        GP_MARK(4);
        GLF(DrawArrays)(gl_mode, (GLint)(vo / (GLintptr)stride), count);
    }
    GP_MARK(5);
}

/* Batching. The game draws a few vertices at a time (about 4,800 draws a
 * frame of 4 to 5 vertices in the replays), most of them in the same state
 * as the draw before. Each GL draw has a fixed cost that dominates on the
 * Switch, so consecutive non-indexed triangle draws in identical state
 * (the shader key, uniforms, D3D render and texture state, textures and
 * palettes) are gathered into one indexed triangle list and drawn when the
 * state changes or something needs the picture (gdl_glb_flush). Draws keep
 * their order, so the picture is the same. GDL_GFX_BATCH=0 turns it off. */
#define BATCH_VERTS 65536
static struct {
    int n, on;
    GdlShaderKey key;
    GdlFvfLayout layout;
    GdlUniforms u;
    DWORD rs[D3DRS_MAX];
    DWORD ts[GDL_MAX_STAGES][D3DTSS_MAX];
    GdlTexture *tex[GDL_MAX_STAGES];
    const GdlPalette *pal[GDL_MAX_STAGES];
    uint8_t *v;
    size_t vlen, vcap;
    uint32_t nverts;
    uint32_t *idx;
    size_t ilen, icap;
    /* Stage 0's textures so far (Q.tex[0] and Q.pal[0] are the current
     * run's): a draw that differs from the batch only there joins it, on
     * a slot of its own (GDL_GFX_BATCH_TEX=0 turns that off) */
    Tex0Slots slots;
    int tex_on;
} Q;

static void glb_flush_body(void)
{
    if (!Q.n)
        return;
    Q.n = 0;
    if (!B.ready)
        return;
    if (Q.slots.nslot > 1) {
        GdlShaderKey k = Q.key;
        k.tex0_slots = 1;
        submit_slots = &Q.slots;
        tex0_batches++;
        tex0_runs += (uint64_t)Q.slots.nrun;
        submit(&k, &Q.layout, &Q.u, Q.rs, (const DWORD(*)[D3DTSS_MAX])Q.ts, Q.tex, Q.pal, GL_TRIANGLES, Q.v,
               Q.vlen, Q.idx, (int)Q.ilen, 0);
        submit_slots = NULL;
        return;
    }
    submit(&Q.key, &Q.layout, &Q.u, Q.rs, (const DWORD(*)[D3DTSS_MAX])Q.ts, Q.tex, Q.pal, GL_TRIANGLES, Q.v,
           Q.vlen, Q.idx, (int)Q.ilen, 0);
}

/* The state a draw is batched under: the device's own on the main thread,
 * the render thread's copy of it there (rt_draw). */
typedef struct DrawCtx {
    const DWORD *rs;                 /* D3DRS_MAX */
    const DWORD *ts;                 /* GDL_MAX_STAGES * D3DTSS_MAX */
    GdlTexture *const *tex;          /* GDL_MAX_STAGES */
    const GdlPalette *const *pal;    /* GDL_MAX_STAGES */
} DrawCtx;

/* The slot for stage 0's texture now, a new one if there is room; -1 if
 * the batch can't take it (full, or the texture is in it already under
 * another palette: a texture has one upload at a time). */
static int tex0_slot(GdlTexture *t, const GdlPalette *pal)
{
    int i;
    for (i = 0; i < Q.slots.nslot; i++)
        if (Q.slots.tex[i] == t)
            return Q.slots.pal[i] == pal || !t->paletted ? i : -1;
    return Q.slots.nslot < GDL_TEX0_SLOTS ? Q.slots.nslot : -1;
}

/* GDL_GFX_WHY=1: which state broke each batch, for the report. */
static int why_on = -1;
static void why(const GdlDraw *d, const DrawCtx *x)
{
    int s, t = 0, p = 0;
    for (s = 0; s < GDL_MAX_STAGES; s++)
        t |= Q.tex[s] != x->tex[s], p |= Q.pal[s] != x->pal[s];
    why_n[0] += memcmp(&Q.key, d->key, sizeof(Q.key)) != 0;
    why_n[1] += memcmp(Q.u.mvp, d->u->mvp, sizeof(Q.u.mvp)) != 0;
    why_n[2] += memcmp(&Q.u, d->u, sizeof(Q.u)) != 0 && memcmp(Q.u.mvp, d->u->mvp, sizeof(Q.u.mvp)) == 0;
    why_n[3] += t;
    why_n[4] += p;
    why_n[5] += memcmp(Q.rs, x->rs, sizeof(Q.rs)) != 0;
    why_n[6] += memcmp(Q.ts, x->ts, sizeof(Q.ts)) != 0;
    why_n[7]++;
    {
        /* Breaks where only stage 0's texture or palette differs, and how
         * many of those swap for a texture of the same size and format. */
        static uint64_t only, dims, sizes[10][10];
        int other = memcmp(&Q.key, d->key, sizeof(Q.key)) != 0 || memcmp(&Q.u, d->u, sizeof(Q.u)) != 0 ||
                    memcmp(Q.ts, x->ts, sizeof(Q.ts)) != 0 ||
                    memcmp(Q.rs, x->rs, D3DRS_CULLMODE * sizeof(DWORD)) != 0;
        for (s = 1; s < GDL_MAX_STAGES; s++)
            other |= Q.tex[s] != x->tex[s] || Q.pal[s] != x->pal[s];
        if (!other && (t || p) && Q.tex[0] && x->tex[0]) {
            const GdlTexture *a = Q.tex[0], *b = x->tex[0];
            int lw = 0, lh = 0;
            only++;
            dims += a->width == b->width && a->height == b->height && a->fmt == b->fmt && a->levels == b->levels;
            while ((1 << lw) < b->width && lw < 9)
                lw++;
            while ((1 << lh) < b->height && lh < 9)
                lh++;
            sizes[lw][lh]++;
        }
        if (why_n[7] % 1000000 == 0) {
            fprintf(stderr, "gdl: gfx: breaks on stage 0 texture or palette alone: %llu, same size and format: %llu\n",
                    (unsigned long long)only, (unsigned long long)dims);
            for (s = 0; s < 100; s++)
                if (sizes[s / 10][s % 10] > only / 50)
                    fprintf(stderr, "gdl: gfx:   %dx%d: %llu\n", 1 << (s / 10), 1 << (s % 10),
                            (unsigned long long)sizes[s / 10][s % 10]);
        }
    }
}

/* 1: the batch's state; 2: the same but for stage 0's texture or palette,
 * which the batch can take on a slot of its own; 0: neither. */
static int same_state(const GdlDraw *d, const DrawCtx *x)
{
    int s, other0 = 0;
    if (why_on < 0) {
        const char *e = getenv("GDL_GFX_WHY");
        why_on = e && *e == '1';
    }
    if (memcmp(&Q.key, d->key, sizeof(Q.key)) != 0 || memcmp(&Q.layout, d->layout, sizeof(Q.layout)) != 0 ||
        memcmp(&Q.u, d->u, sizeof(Q.u)) != 0)
        return 0;
    for (s = 0; s < GDL_MAX_STAGES; s++)
        if (Q.tex[s] != x->tex[s] || Q.pal[s] != x->pal[s]) {
            if (s == 0 && Q.tex_on > 0 && Q.key.stage[0].has_tex && Q.tex[0] && x->tex[0] &&
                Q.slots.nrun < GDL_TEX0_RUNS && tex0_slot(x->tex[0], x->pal[0]) >= 0) {
                other0 = 1;
                continue;
            }
            return 0;
        }
    /* The game flips CULLMODE between CW and CCW from one draw to the next
     * (about half of all draws); a draw culled the other way joins the
     * batch with its triangles reversed (batch_append). The shaders don't
     * read the facing, so only the culling sees the winding. */
    if (Q.rs[D3DRS_CULLMODE] != x->rs[D3DRS_CULLMODE] &&
        (Q.rs[D3DRS_CULLMODE] == D3DCULL_NONE || x->rs[D3DRS_CULLMODE] == D3DCULL_NONE))
        return 0;
    if (memcmp(Q.rs, x->rs, D3DRS_CULLMODE * sizeof(DWORD)) != 0 ||
        memcmp(Q.rs + D3DRS_CULLMODE + 1, x->rs + D3DRS_CULLMODE + 1,
               (D3DRS_MAX - D3DRS_CULLMODE - 1) * sizeof(DWORD)) != 0 ||
        memcmp(Q.ts, x->ts, sizeof(Q.ts)) != 0)
        return 0;
    return other0 ? 2 : 1;
}

static int grow(void **buf, size_t *cap, size_t need)
{
    size_t n = *cap ? *cap : 4096;
    void *nb;
    if (need <= *cap)
        return 1;
    while (n < need)
        n *= 2;
    nb = realloc(*buf, n);
    if (!nb)
        return 0;
    *buf = nb;
    *cap = n;
    return 1;
}

/* Appends a non-indexed list, strip or fan as triangles; 0 if it can't. */
static int batch_append(const GdlDraw *d, const DrawCtx *x)
{
    size_t stride = (size_t)d->layout->stride, vb = stride * (size_t)d->count;
    int ntri = d->gl_mode == GL_TRIANGLES ? d->count / 3 : d->count - 2, i;
    uint32_t base = Q.nverts, *o;
    int flip = x->rs[D3DRS_CULLMODE] != Q.rs[D3DRS_CULLMODE];

    if (ntri <= 0)
        return 1;
    if (!grow((void **)&Q.v, &Q.vcap, Q.vlen + vb) ||
        !grow((void **)&Q.idx, &Q.icap, (Q.ilen + (size_t)ntri * 3) * sizeof(uint32_t)))
        return 0;
    memcpy(Q.v + Q.vlen, d->vertices + stride * (size_t)d->first, vb);
    Q.vlen += vb;
    Q.nverts += (uint32_t)d->count;
    o = Q.idx + Q.ilen;
    for (i = 0; i < ntri; i++, o += 3) {
        uint32_t a, b, c;
        if (d->gl_mode == GL_TRIANGLES)
            a = 3u * (uint32_t)i, b = a + 1, c = a + 2;
        else if (d->gl_mode == GL_TRIANGLE_FAN)
            a = 0, b = (uint32_t)i + 1, c = (uint32_t)i + 2;
        else if (i & 1) /* strips alternate winding, as GL draws them */
            a = (uint32_t)i + 1, b = (uint32_t)i, c = (uint32_t)i + 2;
        else
            a = (uint32_t)i, b = (uint32_t)i + 1, c = (uint32_t)i + 2;
        if (flip)
            o[0] = base + a, o[1] = base + c, o[2] = base + b;
        else
            o[0] = base + a, o[1] = base + b, o[2] = base + c;
    }
    Q.ilen += (size_t)ntri * 3;
    return 1;
}

static void glb_draw_body(const GdlDraw *d, const DrawCtx *x)
{
    size_t stride;
    int s;

    if (!B.ready)
        return;
    game_draws++;
    if (!Q.on) {
        const char *e = getenv("GDL_GFX_BATCH");
        Q.on = e && *e == '0' ? -1 : 1;
    }
    if (Q.on > 0 && !d->indices &&
        (d->gl_mode == GL_TRIANGLES || d->gl_mode == GL_TRIANGLE_STRIP || d->gl_mode == GL_TRIANGLE_FAN)) {
        /* Like the draw before, which is in the batch: only the culling
         * may need a look (same_state allows CW against CCW). */
        int like = d->same_as_last ||
                   (d->same_but_cull && Q.rs[D3DRS_CULLMODE] != D3DCULL_NONE &&
                    x->rs[D3DRS_CULLMODE] != D3DCULL_NONE);
        int same = 1;
        if (!Q.tex_on) {
            const char *e = getenv("GDL_GFX_BATCH_TEX");
            Q.tex_on = e && *e == '0' ? -1 : 1;
        }
        if (Q.n && !like)
            same = same_state(d, x);
        if (Q.n && !same && why_on > 0)
            why(d, x); /* what broke the batch */
        if (Q.n && (!same || Q.nverts + (uint32_t)d->count > BATCH_VERTS)) {
            glb_flush_body();
        } else if (Q.n && same == 2) {
            /* a new run, on stage 0's texture's slot */
            int sl = tex0_slot(x->tex[0], x->pal[0]);
            if (sl == Q.slots.nslot) {
                Q.slots.tex[sl] = x->tex[0];
                Q.slots.pal[sl] = x->pal[0];
                Q.slots.nslot++;
            }
            Q.slots.rstart[Q.slots.nrun] = (GLint)Q.nverts;
            Q.slots.rslot[Q.slots.nrun] = sl;
            Q.slots.nrun++;
            Q.tex[0] = x->tex[0];
            Q.pal[0] = x->pal[0];
        }
        if (!Q.n) {
            Q.key = *d->key;
            Q.layout = *d->layout;
            Q.u = *d->u;
            memcpy(Q.rs, x->rs, sizeof(Q.rs));
            memcpy(Q.ts, x->ts, sizeof(Q.ts));
            for (s = 0; s < GDL_MAX_STAGES; s++)
                Q.tex[s] = x->tex[s], Q.pal[s] = x->pal[s];
            Q.vlen = Q.ilen = 0;
            Q.nverts = 0;
            Q.slots.nslot = 1;
            Q.slots.nrun = 1;
            Q.slots.tex[0] = Q.tex[0];
            Q.slots.pal[0] = Q.pal[0];
            Q.slots.rstart[0] = 0;
            Q.slots.rslot[0] = 0;
        }
        if (batch_append(d, x)) {
            Q.n++;
            return;
        }
    }
    glb_flush_body();
    stride = (size_t)d->layout->stride;
    if (d->indices)
        submit(d->key, d->layout, d->u, x->rs, (const DWORD(*)[D3DTSS_MAX])x->ts, x->tex, x->pal, d->gl_mode,
               d->vertices, d->vertex_bytes, d->indices, d->nindices, 0);
    else
        submit(d->key, d->layout, d->u, x->rs, (const DWORD(*)[D3DTSS_MAX])x->ts, x->tex, x->pal, d->gl_mode,
               d->vertices + stride * (size_t)d->first, stride * (size_t)d->count, NULL, 0, d->count);
}

/* In game pixels: above 1x or widened, each takes the GL pixel at its
 * top-left corner. */
static int glb_read_back_body(int x, int y, int w, int h, uint8_t *rgba)
{
    uint32_t *big, *out = (uint32_t *)rgba;
    int s = B.scale, bw, i, j;

    if (!B.ready)
        return -1;
    gdl_glb_flush();
    B.bound = 0;
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, resolved(B.fbo));
    if (s == 1 && B.vw == B.w) {
        GLF(ReadPixels)(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        return 0;
    }
    bw = gx(x + w) - gx(x);
    big = (uint32_t *)malloc((size_t)bw * h * s * 4);
    if (!big)
        return -1;
    GLF(ReadPixels)(gx(x), y * s, bw, h * s, GL_RGBA, GL_UNSIGNED_BYTE, big);
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            out[j * w + i] = big[(size_t)j * s * bw + (size_t)(gx(x + i) - gx(x))];
    free(big);
    return 0;
}

int gdl_gl_back_buffer_size(int *w, int *h)
{
    if (!B.ready)
        return 0;
    gdl_glb_flush(); /* the caller reads the back buffer next (GDL_SHOT) */
    B.bound = 0;
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, resolved(B.fbo));
    *w = B.vw * B.scale;
    *h = B.h * B.scale;
    return 1;
}

/* GDL_DRAW_STATS=1: where a frame's drawing goes, for the render-thread
 * study (docs/render-thread.md). Every 300 frames: the draw window (the
 * frame's first draw to the end of its present, the swap not in it), the
 * time in the GL backend's entry points (draw, clear, viewport, flush and
 * present, each counted once however they nest), the GL submits within
 * that, the swap and the GPU wait after the present (platform.c), and the
 * texture uploads. What the window holds beyond the backend is the game's
 * own drawing code and the D3D layer above the backend. */
extern uint64_t gdl_swap_ticks[4]; /* platform.c */
extern uint64_t gdl_gpu_wait_us;   /* platform.c */
extern uint64_t gdl_ds_locks[3];   /* d3d_resource.c */
static struct {
    int on, depth;
    uint64_t t_in, backend, window, first, d3d;
    uint64_t gl0, up0, px0, sw0, gpu0, subs0, lk0[3];
    unsigned frames;
} DS = {-1};

static int ds_on(void)
{
    if (DS.on < 0) {
        const char *e = getenv("GDL_DRAW_STATS");
        DS.on = e && *e == '1';
    }
    return DS.on;
}

static void ds_in(void)
{
    if (DS.depth++ == 0) {
        DS.t_in = SDL_GetPerformanceCounter();
    }
}

static void ds_out(void)
{
    if (--DS.depth == 0)
        DS.backend += SDL_GetPerformanceCounter() - DS.t_in;
}

/* The D3D layer's draw and clear entry points (d3d_device.c), backend in. */
void gdl_draw_stats_d3d(uint64_t ticks)
{
    DS.d3d += ticks;
}

int gdl_draw_stats_on(void)
{
    return ds_on();
}

static void ds_frame(void)
{
    double f = (double)SDL_GetPerformanceFrequency() / 1000.0, n;
    uint64_t now = SDL_GetPerformanceCounter();

    if (DS.first)
        DS.window += now - DS.first;
    DS.first = 0;
    if (++DS.frames < 300)
        return;
    n = DS.frames;
    printf("gdl: draw stats: per frame %.2f ms draw window, %.2f in D3D draw/clear calls, %.2f in the GL backend "
           "(%.2f of it GL submits, %.1f submits), swap %.2f, GPU wait %.2f; %.1f texture uploads (%.0f pixels); "
           "%.2f texture locks, %.2f palette locks, %.2f resources freed\n",
           DS.window / f / n, DS.d3d / f / n, DS.backend / f / n, (gl_ticks - DS.gl0) / f / n,
           (double)(gl_draws - DS.subs0) / n, (gdl_swap_ticks[0] - DS.sw0) / f / n,
           (double)(gdl_gpu_wait_us - DS.gpu0) / 1000.0 / n, (double)(tex_uploads - DS.up0) / n,
           (double)(tex_upload_pixels - DS.px0) / n, (double)(gdl_ds_locks[0] - DS.lk0[0]) / n,
           (double)(gdl_ds_locks[1] - DS.lk0[1]) / n, (double)(gdl_ds_locks[2] - DS.lk0[2]) / n);
    fflush(stdout);
    DS.frames = 0;
    DS.window = DS.backend = DS.d3d = 0;
    DS.gl0 = gl_ticks;
    DS.subs0 = gl_draws;
    DS.up0 = tex_uploads;
    DS.px0 = tex_upload_pixels;
    DS.sw0 = gdl_swap_ticks[0];
    DS.gpu0 = gdl_gpu_wait_us;
    memcpy(DS.lk0, gdl_ds_locks, sizeof(DS.lk0));
}

#define DS_WRAP(call)                                                                                  \
    do {                                                                                               \
        if (ds_on()) {                                                                                 \
            ds_in();                                                                                   \
            call;                                                                                      \
            ds_out();                                                                                  \
        } else {                                                                                       \
            call;                                                                                      \
        }                                                                                              \
    } while (0)

static const D3DVIEWPORT8 *cur_vp(void)
{
    return gdl_rt_here() ? &rt_vp : &gdl_d3d_device()->viewport;
}

static void rt_viewport(void *p)
{
    rt_vp = *(const D3DVIEWPORT8 *)p;
    glb_viewport_body(&rt_vp);
}

/* The main thread: the render thread gets the device's viewport before
 * anything else after it takes the context. */
static int rt_seeded;

static void rt_seed(void)
{
    if (!rt_seeded) {
        rt_seeded = 1;
        gdl_rt_post(rt_viewport, &gdl_d3d_device()->viewport, sizeof(D3DVIEWPORT8));
    }
}

void gdl_glb_viewport(const D3DVIEWPORT8 *vp)
{
    if (gdl_rt_posting()) {
        rt_seeded = 1;
        gdl_glb_flush();
        gdl_rt_post(rt_viewport, vp, sizeof(*vp));
        return;
    }
    rt_seeded = 0;
    DS_WRAP(glb_viewport_body(vp));
}

#define RT_CLEAR_RECTS 32
typedef struct RtClear {
    D3DVIEWPORT8 vp;
    DWORD count, flags, stencil;
    D3DCOLOR color;
    float z;
    int have_rects;
    D3DRECT rects[RT_CLEAR_RECTS];
} RtClear;

static void rt_clear(void *p)
{
    RtClear *c = (RtClear *)p;
    glb_clear_body(&c->vp, c->count, c->have_rects ? c->rects : NULL, c->flags, c->color, c->z, c->stencil);
    gdl_interp_record_clear(&c->vp, c->count, c->have_rects ? c->rects : NULL, c->flags, c->color, c->z,
                            c->stencil);
}

void gdl_glb_clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
    if (gdl_rt_posting()) {
        RtClear c;
        memset(&c, 0, sizeof(c));
        rt_seed();
        gdl_glb_flush();
        if (rects && count > RT_CLEAR_RECTS) {
            fprintf(stderr, "gdl: render thread: a clear of %u rects; the first %d kept\n", (unsigned)count,
                    RT_CLEAR_RECTS);
            count = RT_CLEAR_RECTS;
        }
        c.vp = gdl_d3d_device()->viewport;
        c.count = count;
        c.flags = flags;
        c.stencil = stencil;
        c.color = color;
        c.z = z;
        c.have_rects = rects != NULL;
        if (rects && count)
            memcpy(c.rects, rects, count * sizeof(*rects));
        gdl_rt_post(rt_clear, &c, sizeof(c));
        return;
    }
    DS_WRAP(glb_clear_body(&gdl_d3d_device()->viewport, count, rects, flags, color, z, stencil));
}

void gdl_glb_clear_in(const D3DVIEWPORT8 *vp, DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color,
                      float z, DWORD stencil)
{
    DS_WRAP(glb_clear_body(vp, count, rects, flags, color, z, stencil));
}

static void rt_flush(void *p);

void gdl_glb_flush(void)
{
    /* With the render thread the batch is its own: a flush goes there. */
    if (gdl_rt_posting()) {
        gdl_rt_post(rt_flush, NULL, 0);
        return;
    }
    DS_WRAP(glb_flush_body());
}

static void post_draw(const GdlDraw *d);
static int rs_sent;

void gdl_glb_draw(const GdlDraw *d)
{
    struct D3DDevice *dev = gdl_d3d_device();
    DrawCtx x;

    /* The window opens at the first draw: the frame's first clear comes
     * before the game's wait for its tick (MBEndFrame). */
    if (DS.on > 0 && !DS.first)
        DS.first = SDL_GetPerformanceCounter();
    if (gdl_rt_posting()) {
        post_draw(d);
        return;
    }
    rs_sent = 0;
    rt_seeded = 0;
    x.rs = D3D__RenderState;
    x.ts = (const DWORD *)D3D__TextureState;
    x.tex = dev->texture;
    x.pal = (const GdlPalette *const *)dev->palette;
    DS_WRAP(glb_draw_body(d, &x));
}

int gdl_d3d_present(int width, int height)
{
    int r;
    DS_WRAP(r = d3d_present_body(width, height));
    if (DS.on > 0 && r)
        ds_frame();
    return r;
}

/* ---- GDL_RENDER_THREAD (src/platform/gl/rt.c) ----
 * A submit's copy: its state, then its vertices and indices. */
typedef struct RtSubmit {
    GdlShaderKey key;
    GdlFvfLayout layout;
    GdlUniforms u;
    DWORD rs[D3DRS_MAX];
    DWORD ts[GDL_MAX_STAGES][D3DTSS_MAX];
    GdlTexture *tex[GDL_MAX_STAGES];
    const GdlPalette *pal[GDL_MAX_STAGES];
    unsigned gl_mode;
    uint32_t vbytes;
    int nidx, count;
} RtSubmit;

static void rt_submit(void *p)
{
    RtSubmit *c = (RtSubmit *)p;
    const uint8_t *v = (const uint8_t *)(c + 1);
    const uint32_t *idx = c->nidx ? (const uint32_t *)(v + ((c->vbytes + 15u) & ~15u)) : NULL;
    uint64_t t0 = SDL_GetPerformanceCounter();

    submit_gl(&c->key, &c->layout, &c->u, c->rs, (const DWORD(*)[D3DTSS_MAX])c->ts, c->tex, c->pal, c->gl_mode, v,
              c->vbytes, idx, c->nidx, c->count);
    gl_ticks += SDL_GetPerformanceCounter() - t0;
    gl_draws++;
}

/* A texture upload with a copy of its bits and palette as they are now,
 * so the game may write them again at once (no drain at a lock). The main
 * thread owns dirty, upload_pal and upload_pal_ver; the render thread the GL
 * side (gl_tex, the sampler state, hd, glyph_face, glyph_sig). */
typedef struct RtUpload {
    GdlTexture *t;
    int have_pal;
    int pf; /* its read-ahead slot + 1, or 0 */
    GdlPalette pal;
    uint32_t bytes;
} RtUpload;

/* The read-ahead helper: each upload in order, as far as it has been posted. */
static int pf_main(void *arg)
{
    uint32_t n = 0;
    uint32_t *rgba = NULL;
    size_t cap = 0;
    (void)arg;
#ifdef __SWITCH__
    {
        int core = gdl_interp_helper_core();
        if (core >= 0)
            svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    }
#endif
    for (;;) {
        PfSlot *sl = &PF[n % PF_SLOTS];
        const RtUpload *c;
        const GdlTexture *t;
        uint32_t palette[256];
        size_t need;
        if ((uint32_t)SDL_AtomicGet(&PFQ.posted) == n) {
            SDL_SemWait(PFQ.go);
            continue;
        }
        if (sl->seq != n || !SDL_AtomicCAS(&sl->state, PF_QUEUED, PF_BUSY)) {
            n++; /* not given a slot, or the render thread got there first */
            continue;
        }
        n++;
        c = (const RtUpload *)sl->c;
        t = c->t;
        sl->buf = NULL;
        need = (size_t)t->level_w[0] * (size_t)t->level_h[0];
        if (SDL_AtomicGet(&PFQ.pack) && t->levels > 0 && need) {
            if (need > cap) {
                uint32_t *nb = (uint32_t *)realloc(rgba, need * 4);
                if (nb) {
                    rgba = nb;
                    cap = need;
                }
            }
            memset(palette, 0, sizeof palette);
            if (c->have_pal)
                memcpy(palette, c->pal.colors, (size_t)c->pal.count * sizeof(uint32_t));
            if (need <= cap &&
                gdl_texfmt_decode(t->fmt, (const uint8_t *)(c + 1) + t->level_off[0], t->level_w[0], t->level_h[0],
                                  t->level_pitch[0], t->paletted ? palette : NULL, rgba) == 0) {
                const GdlTexPackEntry *e;
                sl->key = gdl_texpack_key(rgba, t->level_w[0], t->level_h[0]);
                e = gdl_texpack_find(HD.pack, sl->key);
                if (e && e->levels >= 1 && e->levels <= 16) {
                    while ((uint32_t)SDL_AtomicGet(&PFQ.bytes) + e->size > PF_MAX_BYTES &&
                           SDL_AtomicGet(&PFQ.bytes) > 0)
                        SDL_Delay(1); /* the render thread frees as it uploads */
                    sl->buf = (unsigned char *)malloc(e->size);
                    if (sl->buf && hd_pack_read(e, sl->buf) != 0) {
                        free(sl->buf);
                        sl->buf = NULL;
                    }
                    if (sl->buf) {
                        sl->e = e;
                        SDL_AtomicAdd(&PFQ.bytes, (int)e->size);
                    }
                }
            }
        }
        SDL_MemoryBarrierRelease();
        SDL_AtomicSet(&sl->state, PF_READY);
    }
    return 0;
}

static int pf_on(void)
{
    if (PFQ.state == 0) {
        const char *e = getenv("GDL_HD_PREFETCH");
        PFQ.state = -1;
        if (!(e && e[0] == '0') && !gdl_hd_textures_off()) {
            PFQ.go = SDL_CreateSemaphore(0);
            PFQ.rd = SDL_CreateMutex();
            if (PFQ.go && PFQ.rd)
                PFQ.th = SDL_CreateThread(pf_main, "gdl hd read", NULL);
            if (PFQ.th) {
                SDL_DetachThread(PFQ.th);
                PFQ.state = 1;
                printf("gdl: hd textures: a helper thread reads the pack ahead of the uploads\n");
            }
        }
    }
    return PFQ.state > 0;
}

/* The main thread, posting upload c: a slot, if the one due is free. */
static void pf_post(RtUpload *c)
{
    uint32_t n = PFQ.next++;
    PfSlot *sl = &PF[n % PF_SLOTS];
    c->pf = 0;
    if (SDL_AtomicGet(&sl->state) == PF_FREE) {
        sl->seq = n;
        sl->c = c;
        sl->buf = NULL;
        SDL_AtomicSet(&sl->state, PF_QUEUED);
        c->pf = (int)(n % PF_SLOTS) + 1;
    }
    SDL_AtomicSet(&PFQ.posted, (int)(n + 1));
    SDL_SemPost(PFQ.go);
}

/* The render thread, at upload c: the helper's result, if it has one. */
static PfSlot *pf_take(const RtUpload *c)
{
    PfSlot *sl;
    uint64_t t0 = 0;
    if (!c->pf)
        return NULL;
    sl = &PF[c->pf - 1];
    for (;;) {
        int st = SDL_AtomicGet(&sl->state);
        if (st == PF_QUEUED && SDL_AtomicCAS(&sl->state, PF_QUEUED, PF_TAKEN))
            break;
        if (st == PF_READY) {
            SDL_MemoryBarrierAcquire();
            break;
        }
        if (!t0)
            t0 = SDL_GetPerformanceCounter();
        SDL_Delay(0); /* busy: the helper is reading it */
    }
    if (t0)
        HD.t_pf_wait += SDL_GetPerformanceCounter() - t0;
    return sl;
}

static void pf_free(PfSlot *sl)
{
    if (!sl)
        return;
    if (sl->buf) {
        SDL_AtomicAdd(&PFQ.bytes, -(int)sl->e->size);
        free(sl->buf);
        sl->buf = NULL;
    }
    SDL_AtomicSet(&sl->state, PF_FREE);
}

static void rt_upload(void *p)
{
    RtUpload *c = (RtUpload *)p;
    GdlTexture tc = *c->t, *t = c->t;
    int s;

    /* A batch still to be drawn that samples this texture draws first, with
     * what it was batched with (the main thread's batching flushed at the
     * draw that changed the texture's palette, before uploading it). */
    for (s = 0; s < GDL_MAX_STAGES && Q.n; s++)
        if (Q.tex[s] == t)
            glb_flush_body();
    for (s = 0; s < Q.slots.nslot && Q.n; s++)
        if (Q.slots.tex[s] == t)
            glb_flush_body();
    tc.mem = (uint8_t *)(c + 1);
    pf_cur = pf_take(c);
    upload_texture(&tc, c->have_pal ? &c->pal : NULL);
    pf_free(pf_cur);
    pf_cur = NULL;
    t->gl_tex = tc.gl_tex;
    t->immut = tc.immut;
    t->samp_wrap_s = tc.samp_wrap_s, t->samp_wrap_t = tc.samp_wrap_t;
    t->samp_min = tc.samp_min, t->samp_mag = tc.samp_mag, t->samp_aniso = tc.samp_aniso;
    t->hd = tc.hd;
    t->hd_bytes = tc.hd_bytes;
    t->glyph_face = tc.glyph_face;
    t->glyph_sig = tc.glyph_sig;
    /* The upload bound it to the active unit behind the cache's back. That
     * may be a texture batch's slot unit (GDL_MAX_STAGES on, after
     * submit_gl bound the slots): left cached, the next batch skipped its
     * bind there and the slot drew with this texture or a black one (the
     * bottom-right of the title screen on a Mac). */
    if (B.gc.unit >= 0 && B.gc.unit < GDL_MAX_STAGES + GDL_TEX0_SLOTS - 1)
        B.gc.tex[B.gc.unit] = (GLuint)-1;
}

static void maybe_post_upload(GdlTexture *t, const GdlPalette *pal)
{
    RtUpload *c;
    uint32_t bytes, size;

    if (t->glyph_face && t->glyph_sig != gdl_button_glyph_sig(t->glyph_face - 1))
        t->dirty = 1;
    if (!t->dirty && !(t->paletted && (t->upload_pal != pal || (pal && t->upload_pal_ver != pal->version))))
        return;
    bytes = t->levels > 0 ? t->level_off[t->levels - 1] + t->level_size[t->levels - 1] : 0;
    c = (RtUpload *)gdl_rt_alloc((uint32_t)sizeof(RtUpload) + bytes, &size);
    c->t = t;
    c->have_pal = pal != NULL;
    if (pal)
        c->pal = *pal;
    c->bytes = bytes;
    memcpy(c + 1, t->mem, bytes);
    c->pf = 0;
    if (pf_on())
        pf_post(c);
    gdl_rt_commit(c, size, rt_upload);
    t->dirty = 0;
    t->upload_pal = pal;
    t->upload_pal_ver = pal ? pal->version : 0;
}

static void post_submit(const GdlShaderKey *key, const GdlFvfLayout *layout, const GdlUniforms *u, const DWORD *rs,
                        const DWORD (*ts)[D3DTSS_MAX], GdlTexture *const *tex, const GdlPalette *const *pal,
                        unsigned gl_mode, const uint8_t *verts, size_t vbytes, const uint32_t *idx, int nidx,
                        int count)
{
    uint32_t vb = (uint32_t)((vbytes + 15u) & ~(size_t)15u), size;
    uint32_t ni = idx ? (uint32_t)nidx : 0;
    RtSubmit *c;
    int s;

    for (s = 0; s < GDL_MAX_STAGES; s++)
        if (key->stage[s].has_tex && tex[s])
            maybe_post_upload(tex[s], pal[s]);
    c = (RtSubmit *)gdl_rt_alloc((uint32_t)sizeof(RtSubmit) + vb + ni * 4u, &size);

    c->key = *key;
    c->layout = *layout;
    c->u = *u;
    memcpy(c->rs, rs, sizeof(c->rs));
    memcpy(c->ts, ts, sizeof(c->ts));
    for (s = 0; s < GDL_MAX_STAGES; s++)
        c->tex[s] = tex[s], c->pal[s] = pal[s];
    c->gl_mode = gl_mode;
    c->vbytes = (uint32_t)vbytes;
    c->nidx = (int)ni;
    c->count = count;
    memcpy(c + 1, verts, vbytes);
    if (ni)
        memcpy((uint8_t *)(c + 1) + vb, idx, (size_t)ni * 4);
    gdl_rt_commit(c, size, rt_submit);
}

/* Everything else runs there while the caller waits. */
typedef struct RtArgs {
    int i[5];
    const void *p[3];
    int r;
} RtArgs;

static void rt_device_init(void *p)
{
    RtArgs *a = (RtArgs *)p;
    a->r = glb_device_init_body(a->i[0], a->i[1]);
}

int gdl_glb_device_init(int width, int height)
{
    RtArgs a = {{width, height}};
    gdl_glb_flush();
    gdl_rt_call(rt_device_init, &a);
    return a.r;
}

static void rt_device_shutdown(void *p)
{
    (void)p;
    glb_device_shutdown_body();
}

void gdl_glb_device_shutdown(void)
{
    gdl_glb_flush();
    gdl_rt_call(rt_device_shutdown, NULL);
}

static void rt_set_target(void *p)
{
    RtArgs *a = (RtArgs *)p;
    a->r = glb_set_target_body(a->i[0]);
}

int gdl_glb_set_target(int interp)
{
    RtArgs a = {{interp}};
    gdl_glb_flush();
    gdl_rt_call(rt_set_target, &a);
    return a.r;
}

static void rt_overlay(void *p)
{
    RtArgs *a = (RtArgs *)p;
    glb_overlay_body((const GdlTexture *)a->p[0], (const RECT *)a->p[1], (const RECT *)a->p[2]);
}

void gdl_glb_overlay(const GdlTexture *t, const RECT *src, const RECT *dst)
{
    RtArgs a = {{0}, {t, src, dst}};
    gdl_glb_flush();
    gdl_rt_call(rt_overlay, &a);
}

static void rt_present_held(void *p)
{
    RtArgs *a = (RtArgs *)p;
    a->r = d3d_present_held_body(a->i[0], a->i[1]);
}

int gdl_d3d_present_held(int width, int height)
{
    RtArgs a = {{width, height}};
    if (gdl_rt_here())
        return d3d_present_held_body(width, height);
    gdl_glb_flush();
    gdl_rt_call(rt_present_held, &a);
    return a.r;
}

static void rt_show_notice(void *p)
{
    RtArgs *a = (RtArgs *)p;
    a->r = d3d_show_notice_body(a->i[0], a->i[1], (const uint32_t *)a->p[0], a->i[2], a->i[3]);
}

int gdl_d3d_show_notice(int width, int height, const uint32_t *rgba, int bw, int bh)
{
    RtArgs a = {{width, height, bw, bh}, {rgba}};
    gdl_glb_flush();
    gdl_rt_call(rt_show_notice, &a);
    return a.r;
}

static void rt_texture_free(void *p)
{
    glb_texture_free_body((GdlTexture *)p);
}

void gdl_glb_texture_free(GdlTexture *t)
{
    gdl_glb_flush();
    gdl_rt_call(rt_texture_free, t);
}

static void rt_read_back(void *p)
{
    RtArgs *a = (RtArgs *)p;
    a->r = glb_read_back_body(a->i[0], a->i[1], a->i[2], a->i[3], (uint8_t *)a->p[0]);
}

int gdl_glb_read_back(int x, int y, int w, int h, uint8_t *rgba)
{
    RtArgs a = {{x, y, w, h}, {rgba}};
    gdl_glb_flush();
    gdl_rt_call(rt_read_back, &a);
    return a.r;
}

/* ---- GDL_RENDER_THREAD: draws, batched there ----
 * A draw's copy: its counts, its vertices and indices, and the state it
 * was made under when that differs from the draw before (the D3D layer's
 * same_but_cull); else only the culling. The render thread keeps the
 * state it was last sent (RS) and batches as the main thread would. */
static struct {
    int valid;
    GdlShaderKey key;
    GdlFvfLayout layout;
    GdlUniforms u;
    DWORD rs[D3DRS_MAX];
    DWORD ts[GDL_MAX_STAGES][D3DTSS_MAX];
    GdlTexture *tex[GDL_MAX_STAGES];
    const GdlPalette *pal[GDL_MAX_STAGES];
} RS;

typedef struct RtDrawState {
    GdlShaderKey key;
    GdlFvfLayout layout;
    GdlUniforms u;
    DWORD rs[D3DRS_MAX];
    DWORD ts[GDL_MAX_STAGES][D3DTSS_MAX];
    GdlTexture *tex[GDL_MAX_STAGES];
    const GdlPalette *pal[GDL_MAX_STAGES];
} RtDrawState;

typedef struct RtDraw {
    unsigned gl_mode;
    int count, nindices, same_as_last, same_but_cull;
    unsigned parts; /* the state's parts that follow (P_*), those that changed */
    uint32_t vbytes;
    DWORD cull;
} RtDraw;

/* A draw's state goes in parts, only those that differ from what was sent
 * last: most state changes are a new transform or a texture, and the whole
 * state is about 2.5 KB. The render thread keeps the rest (RS). */
enum { P_KEY = 1, P_LAYOUT = 2, P_UX = 4, P_UR = 8, P_RS = 16, P_TS = 32, P_TEX = 64, P_EVERY = 127 }; /* not P_ALL: <sys/wait.h> has it (macOS) */
#define P_UX_BYTES offsetof(GdlUniforms, fog) /* mvp, mv, rhw, rhwz: the transform */
#define P_PAD(n) (((uint32_t)(n) + 15u) & ~15u)

static uint32_t parts_bytes(unsigned parts)
{
    uint32_t n = 0;
    if (parts & P_KEY)
        n += P_PAD(sizeof(GdlShaderKey));
    if (parts & P_LAYOUT)
        n += P_PAD(sizeof(GdlFvfLayout));
    if (parts & P_UX)
        n += P_PAD(P_UX_BYTES);
    if (parts & P_UR)
        n += P_PAD(sizeof(GdlUniforms) - P_UX_BYTES);
    if (parts & P_RS)
        n += P_PAD(sizeof(RS.rs));
    if (parts & P_TS)
        n += P_PAD(sizeof(RS.ts));
    if (parts & P_TEX)
        n += P_PAD(sizeof(RS.tex) + sizeof(RS.pal));
    return n;
}


static void rt_draw(void *p)
{
    static int named;
    RtDraw *c = (RtDraw *)p;
    uint8_t *q = (uint8_t *)(c + 1);
    GdlDraw d;
    DrawCtx x;

    if (!named) {
        named = 1;
        gdl_rt_stats_skip(rt_draw);
    }
    if (c->parts & P_KEY) {
        memcpy(&RS.key, q, sizeof(RS.key));
        q += P_PAD(sizeof(RS.key));
    }
    if (c->parts & P_LAYOUT) {
        memcpy(&RS.layout, q, sizeof(RS.layout));
        q += P_PAD(sizeof(RS.layout));
    }
    if (c->parts & P_UX) {
        memcpy(&RS.u, q, P_UX_BYTES);
        q += P_PAD(P_UX_BYTES);
    }
    if (c->parts & P_UR) {
        memcpy((uint8_t *)&RS.u + P_UX_BYTES, q, sizeof(RS.u) - P_UX_BYTES);
        q += P_PAD(sizeof(RS.u) - P_UX_BYTES);
    }
    if (c->parts & P_RS) {
        memcpy(RS.rs, q, sizeof(RS.rs));
        q += P_PAD(sizeof(RS.rs));
    }
    if (c->parts & P_TS) {
        memcpy(RS.ts, q, sizeof(RS.ts));
        q += P_PAD(sizeof(RS.ts));
    }
    if (c->parts & P_TEX) {
        memcpy(RS.tex, q, sizeof(RS.tex));
        memcpy((void *)RS.pal, q + sizeof(RS.tex), sizeof(RS.pal));
        q += P_PAD(sizeof(RS.tex) + sizeof(RS.pal));
    }
    RS.rs[D3DRS_CULLMODE] = c->cull;
    memset(&d, 0, sizeof(d));
    d.key = &RS.key;
    d.layout = &RS.layout;
    d.u = &RS.u;
    d.vertices = q;
    d.vertex_bytes = c->vbytes;
    d.gl_mode = c->gl_mode;
    d.count = c->count;
    d.same_as_last = c->same_as_last;
    d.same_but_cull = c->same_but_cull;
    if (c->nindices) {
        d.indices = (const uint32_t *)(q + ((c->vbytes + 15u) & ~15u));
        d.nindices = c->nindices;
    }
    x.rs = RS.rs;
    x.ts = &RS.ts[0][0];
    x.tex = RS.tex;
    x.pal = RS.pal;
    glb_draw_body(&d, &x);
    {
        GdlStateView sv;
        sv.rs = RS.rs;
        sv.ts = &RS.ts[0][0];
        sv.tex = RS.tex;
        sv.pal = (GdlPalette *const *)RS.pal;
        sv.vp = &rt_vp;
        gdl_interp_record_draw(&d, c->same_but_cull, &sv);
    }
}

void gdl_glb_draw_in(const GdlDraw *d, const GdlStateView *sv)
{
    DrawCtx x;
    x.rs = sv->rs;
    x.ts = sv->ts;
    x.tex = sv->tex;
    x.pal = (const GdlPalette *const *)sv->pal;
    DS_WRAP(glb_draw_body(d, &x));
}

static void post_draw(const GdlDraw *d)
{
    struct D3DDevice *dev = gdl_d3d_device();
    size_t stride = (size_t)d->layout->stride;
    const uint8_t *v = d->indices ? d->vertices : d->vertices + stride * (size_t)d->first;
    uint32_t vbytes = d->indices ? d->vertex_bytes : (uint32_t)(stride * (size_t)d->count);
    /* What the render thread was last sent (RS's copy on this side). */
    static RtDrawState sent;
    int state = !d->same_but_cull || !rs_sent;
    unsigned parts = 0;
    uint32_t n, size;
    RtDraw *c;
    uint8_t *q;
    int s;

    if (state) {
        GdlTexture *tex[GDL_MAX_STAGES];
        const GdlPalette *pal[GDL_MAX_STAGES];
        for (s = 0; s < GDL_MAX_STAGES; s++)
            tex[s] = dev->texture[s], pal[s] = dev->palette[s];
        if (!rs_sent)
            parts = P_EVERY;
        if (memcmp(&sent.key, d->key, sizeof(sent.key)))
            parts |= P_KEY;
        if (memcmp(&sent.layout, d->layout, sizeof(sent.layout)))
            parts |= P_LAYOUT;
        if (memcmp(&sent.u, d->u, P_UX_BYTES))
            parts |= P_UX;
        if (memcmp((const uint8_t *)&sent.u + P_UX_BYTES, (const uint8_t *)d->u + P_UX_BYTES,
                   sizeof(sent.u) - P_UX_BYTES))
            parts |= P_UR;
        if (memcmp(sent.rs, D3D__RenderState, sizeof(sent.rs)))
            parts |= P_RS;
        if (memcmp(sent.ts, D3D__TextureState, sizeof(sent.ts)))
            parts |= P_TS;
        if (memcmp(sent.tex, tex, sizeof(tex)) || memcmp((const void *)sent.pal, pal, sizeof(pal)))
            parts |= P_TEX;
        if (parts & P_KEY)
            sent.key = *d->key;
        if (parts & P_LAYOUT)
            sent.layout = *d->layout;
        if (parts & (P_UX | P_UR))
            sent.u = *d->u;
        if (parts & P_RS)
            memcpy(sent.rs, D3D__RenderState, sizeof(sent.rs));
        if (parts & P_TS)
            memcpy(sent.ts, D3D__TextureState, sizeof(sent.ts));
        if (parts & P_TEX) {
            memcpy(sent.tex, tex, sizeof(tex));
            memcpy((void *)sent.pal, pal, sizeof(pal));
        }
        parts_draws++;
        parts_sent += parts != 0;
    }
    n = (uint32_t)sizeof(RtDraw) + parts_bytes(parts) + ((vbytes + 15u) & ~15u) +
        (d->indices ? (uint32_t)d->nindices * 4u : 0);
    parts_bytes_sent += parts_bytes(parts);

    rt_seed();
    /* Uploads first, with a copy of the bits as they are now. */
    for (s = 0; s < GDL_MAX_STAGES; s++)
        if (d->key->stage[s].has_tex && dev->texture[s])
            maybe_post_upload(dev->texture[s], dev->palette[s]);
    c = (RtDraw *)gdl_rt_alloc(n, &size);
    q = (uint8_t *)(c + 1);
    c->gl_mode = d->gl_mode;
    c->count = d->count;
    c->nindices = d->indices ? d->nindices : 0;
    c->same_as_last = d->same_as_last && rs_sent;
    c->same_but_cull = d->same_but_cull && rs_sent;
    c->parts = parts;
    c->vbytes = vbytes;
    c->cull = D3D__RenderState[D3DRS_CULLMODE];
    if (parts & P_KEY) {
        memcpy(q, &sent.key, sizeof(sent.key));
        q += P_PAD(sizeof(sent.key));
    }
    if (parts & P_LAYOUT) {
        memcpy(q, &sent.layout, sizeof(sent.layout));
        q += P_PAD(sizeof(sent.layout));
    }
    if (parts & P_UX) {
        memcpy(q, &sent.u, P_UX_BYTES);
        q += P_PAD(P_UX_BYTES);
    }
    if (parts & P_UR) {
        memcpy(q, (const uint8_t *)&sent.u + P_UX_BYTES, sizeof(sent.u) - P_UX_BYTES);
        q += P_PAD(sizeof(sent.u) - P_UX_BYTES);
    }
    if (parts & P_RS) {
        memcpy(q, sent.rs, sizeof(sent.rs));
        q += P_PAD(sizeof(sent.rs));
    }
    if (parts & P_TS) {
        memcpy(q, sent.ts, sizeof(sent.ts));
        q += P_PAD(sizeof(sent.ts));
    }
    if (parts & P_TEX) {
        memcpy(q, sent.tex, sizeof(sent.tex));
        memcpy(q + sizeof(sent.tex), (const void *)sent.pal, sizeof(sent.pal));
        q += P_PAD(sizeof(sent.tex) + sizeof(sent.pal));
    }
    memcpy(q, v, vbytes);
    if (d->indices)
        memcpy(q + ((vbytes + 15u) & ~15u), d->indices, (size_t)d->nindices * 4);
    gdl_rt_commit(c, size, rt_draw);
    rs_sent = 1;
}

static void rt_flush(void *p)
{
    (void)p;
    glb_flush_body();
}
