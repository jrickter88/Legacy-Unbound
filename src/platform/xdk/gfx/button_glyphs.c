/* Button glyphs for the controller in hand.
 *
 * The game's prompts ("Back", "Select", "Accept", ...) draw four round
 * face-button pictures from its own data: the Xbox A, B, X and Y, green,
 * red, blue and yellow. On the Switch the Xbox controls sit on the Switch
 * buttons in the same places (A, the bottom button, is the Switch's B, and
 * so on), so each picture is swapped at upload for a Switch button drawn
 * here: dark grey, a light letter, in the same tilted oval as the
 * original, naming the Switch button in that place.
 *
 * The pictures are found by a hash of their texel data, 32 x 32 P8 as the
 * game loads them, so nothing from the disc is kept here, only the four
 * hashes. Which of the four a texture is comes from the colour the game's
 * own palette gives it, so a wrong guess about which hash is which can't
 * swap two letters.
 *
 * [controller] glyphs (GDL_GLYPHS): switch, xbox or auto (the letters on
 * the pad in hand, gdl_pad_layout.h). The Switch build shows Switch
 * buttons, Android goes by the pad, the others show the original pictures. */
#include "d3d_internal.h"
#include "gdl_buttons.h"
#include "gdl_pad_layout.h"
#include "gdl_platform.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define G 32 /* glyph size */
#define SS 4 /* subsamples per pixel, each way */

static const uint64_t face_hashes[] = {
    0x251D6CC562EAB987ull, /* BUTTON_X: the Xbox A */
    0x69829B24BD36AC8Cull, /* BUTTON_O: the Xbox B */
    0x1B91BC7AC71E09B4ull, /* BUTTON_SQ or BUTTON_TRI */
    0x9B5B438967316843ull, /* the other */
};
#define NHASHES (sizeof(face_hashes) / sizeof(face_hashes[0]))
static int logged[NHASHES];

enum { FACE_A, FACE_B, FACE_X, FACE_Y, NFACES }; /* Xbox buttons */

/* The Switch button in each Xbox button's place. */
static const char switch_letter[NFACES] = {'B', 'A', 'Y', 'X'};

static int mode = -1; /* 1 = Switch glyphs */
static uint32_t glyph[NFACES][G * G];
static int drawn[NFACES];

int gdl_button_glyphs_on(void)
{
    if (mode < 0) {
        /* The default when gdl.ini doesn't say (yet): the Switch's first
         * run, or one whose gdl.ini couldn't be written, showed Xbox buttons. */
        mode = gdl_glyphs_switch();
    }
    return mode;
}

void gdl_button_glyphs_set(int on)
{
    mode = on ? 1 : 0;
}

/* ---- Drawing ---- */

typedef struct {
    float x0, y0, x1, y1;
} Seg;

static float seg_dist2(float px, float py, const Seg *s)
{
    float dx = s->x1 - s->x0, dy = s->y1 - s->y0;
    float l2 = dx * dx + dy * dy, t = 0.0f, ex, ey;

    if (l2 > 0.0f) {
        t = ((px - s->x0) * dx + (py - s->y0) * dy) / l2;
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    }
    ex = px - (s->x0 + t * dx);
    ey = py - (s->y0 + t * dy);
    return ex * ex + ey * ey;
}

/* A right-facing half circle as segments, from the top to the bottom. */
static int bowl(Seg *out, float cx, float cy, float r, float stem)
{
    const int n = 10;
    const float pi = 3.14159265f;
    int i, k = 0;
    float px = stem, py = cy - r;

    for (i = 0; i <= n; i++) {
        float a = -pi / 2 + pi * (float)i / (float)n;
        float x = cx + r * cosf(a), y = cy + r * sinf(a);
        out[k++] = (Seg){px, py, x, y};
        px = x;
        py = y;
    }
    out[k++] = (Seg){px, py, stem, cy + r};
    return k;
}

/* The letter's strokes, in a 32 x 32 box. */
static int letter_segs(char c, Seg *s)
{
    int n = 0;

    switch (c) {
    case 'A':
        s[n++] = (Seg){10.0f, 23.5f, 16.0f, 8.5f};
        s[n++] = (Seg){16.0f, 8.5f, 22.0f, 23.5f};
        s[n++] = (Seg){12.4f, 18.5f, 19.6f, 18.5f};
        break;
    case 'B':
        s[n++] = (Seg){11.5f, 8.5f, 11.5f, 23.5f};
        n += bowl(s + n, 16.5f, 12.0f, 3.5f, 11.5f);
        n += bowl(s + n, 17.0f, 19.5f, 4.0f, 11.5f);
        break;
    case 'X':
        s[n++] = (Seg){10.5f, 8.5f, 21.5f, 23.5f};
        s[n++] = (Seg){21.5f, 8.5f, 10.5f, 23.5f};
        break;
    case 'Y':
        s[n++] = (Seg){10.5f, 8.5f, 16.0f, 16.0f};
        s[n++] = (Seg){21.5f, 8.5f, 16.0f, 16.0f};
        s[n++] = (Seg){16.0f, 16.0f, 16.0f, 23.5f};
        break;
    /* The rest name the shoulder buttons and + on the controller picture
     * (controller_picture.c). */
    case 'Z':
        s[n++] = (Seg){10.5f, 8.5f, 21.5f, 8.5f};
        s[n++] = (Seg){21.5f, 8.5f, 10.5f, 23.5f};
        s[n++] = (Seg){10.5f, 23.5f, 21.5f, 23.5f};
        break;
    case 'L':
        s[n++] = (Seg){11.5f, 8.5f, 11.5f, 23.5f};
        s[n++] = (Seg){11.5f, 23.5f, 21.0f, 23.5f};
        break;
    case 'R':
        s[n++] = (Seg){11.5f, 8.5f, 11.5f, 23.5f};
        n += bowl(s + n, 16.5f, 12.25f, 3.75f, 11.5f);
        s[n++] = (Seg){15.0f, 16.0f, 21.5f, 23.5f};
        break;
    case '+':
        s[n++] = (Seg){16.0f, 9.5f, 16.0f, 22.5f};
        s[n++] = (Seg){9.5f, 16.0f, 22.5f, 16.0f};
        break;
    case '-':
        s[n++] = (Seg){9.5f, 16.0f, 22.5f, 16.0f};
        break;
    }
    return n;
}

static int in_letter(float x, float y, const Seg *s, int n, float half)
{
    int i;
    for (i = 0; i < n; i++)
        if (seg_dist2(x, y, s + i) <= half * half)
            return 1;
    return 0;
}

int gdl_button_letter_hit(char c, float x, float y, float half)
{
    Seg segs[32];
    int n = letter_segs(c, segs);
    return in_letter(x, y, segs, n, half);
}

static uint32_t rgba(float r, float g, float b, float a)
{
    uint32_t R = (uint32_t)(r * 255.0f + 0.5f), Gc = (uint32_t)(g * 255.0f + 0.5f);
    uint32_t B = (uint32_t)(b * 255.0f + 0.5f), A = (uint32_t)(a * 255.0f + 0.5f);
    /* Bytes R, G, B, A in memory, as the decoders write them. */
    uint8_t px[4] = {(uint8_t)R, (uint8_t)Gc, (uint8_t)B, (uint8_t)A};
    uint32_t v;
    memcpy(&v, px, 4);
    return v;
}

/* A label of one or two letters, the second pair smaller side by side. */
static int in_label(const char *label, float x, float y, float half)
{
    Seg segs[32];
    size_t n = strlen(label), i;

    if (n <= 1)
        return n && in_letter(x, y, segs, letter_segs(label[0], segs), half);
    for (i = 0; i < 2; i++) {
        const float k = 0.62f, cx = i ? 21.0f : 11.0f;
        float u = (x - cx) / k + 16.0f, v = (y - 16.0f) / k + 16.0f;
        if (in_letter(u, v, segs, letter_segs(label[i], segs), half / k))
            return 1;
    }
    return 0;
}

/* A glossy face button with the label in light grey: an oval tilted like
 * the game's own, with a dark rim and the label's shadow. body is its
 * colour (the Xbox's buttons), or NULL for the Switch's dark grey. */
static void draw_glyph(uint32_t *out, const char *label, const float *body)
{
    const float cx = 15.5f, cy = 16.0f, ra = 14.6f, rb = 12.6f;
    const float ang = -0.52f, ca = cosf(ang), sa = sinf(ang);
    int x, y, i, j;

    for (y = 0; y < G; y++) {
        for (x = 0; x < G; x++) {
            float acc_r = 0, acc_g = 0, acc_b = 0, acc_a = 0;
            for (j = 0; j < SS; j++) {
                for (i = 0; i < SS; i++) {
                    float px = (float)x + ((float)i + 0.5f) / SS, py = (float)y + ((float)j + 0.5f) / SS;
                    float dx = px - cx, dy = py - cy;
                    float u = (dx * ca - dy * sa) / ra, v = (dx * sa + dy * ca) / rb;
                    float d = u * u + v * v, k, r, g, b;
                    if (d > 1.0f)
                        continue;
                    if (d > 0.80f) { /* rim */
                        r = g = b = 0.06f;
                    } else {
                        /* body: lighter at the top left, a soft highlight */
                        float t = (py - 3.0f) / 26.0f, hx = px - 11.0f, hy = py - 9.5f;
                        float hl = 1.0f - (hx * hx + hy * hy) / 40.0f;
                        k = 0.36f - 0.20f * t;
                        if (hl > 0.0f)
                            k += 0.22f * hl;
                        if (body) {
                            r = body[0] * (k + 0.55f);
                            g = body[1] * (k + 0.55f);
                            b = body[2] * (k + 0.55f);
                        } else {
                            r = g = k;
                            b = k + 0.02f;
                        }
                        if (in_label(label, px - 0.9f, py - 0.9f, 1.7f) && !in_label(label, px, py, 1.6f))
                            r = g = b = 0.05f; /* shadow, down and right */
                        if (in_label(label, px, py, 1.6f)) {
                            r = g = 0.93f;
                            b = 0.94f;
                        }
                        r = r > 1.0f ? 1.0f : r;
                        g = g > 1.0f ? 1.0f : g;
                        b = b > 1.0f ? 1.0f : b;
                    }
                    acc_r += r;
                    acc_g += g;
                    acc_b += b;
                    acc_a += 1.0f;
                }
            }
            if (acc_a > 0.0f)
                out[y * G + x] = rgba(acc_r / acc_a, acc_g / acc_a, acc_b / acc_a, acc_a / (SS * SS));
            else
                out[y * G + x] = 0;
        }
    }
}

/* ---- What each picture shows ---- */

/* The game's own pictures, as decoded when they were first uploaded, for
 * a remap that puts one Xbox button where another was. */
static uint32_t original[NFACES][G * G];
static unsigned have_original;
static uint32_t drawn_sig[NFACES];

void gdl_button_glyph_keep(int face, const uint32_t *decoded)
{
    if (face < 0 || face >= NFACES || (have_original & (1u << face)))
        return;
    memcpy(original[face], decoded, sizeof original[face]);
    have_original |= 1u << face;
}

uint32_t gdl_button_glyph_sig(int face)
{
    char label[4];
    int shows = gdl_buttons_face_shows(face, label);
    uint32_t sig = (uint32_t)gdl_button_glyphs_on() | (uint32_t)(shows + 1) << 1;

    if (shows == 4)
        sig |= (uint32_t)(unsigned char)label[0] << 4 | (uint32_t)(unsigned char)label[1] << 12;
    if (shows >= 0 && shows < NFACES && !gdl_button_glyphs_on() && (have_original & (1u << shows)))
        sig |= 1u << 20;
    return sig | 1u << 31;
}

int gdl_button_glyph_swapped(int face)
{
    char label[4];
    return gdl_button_glyphs_on() || gdl_buttons_face_shows(face, label) >= 0;
}

const uint32_t *gdl_button_glyph_pixels(int xbox_face)
{
    static const float colours[NFACES][3] = {
        {0.30f, 0.62f, 0.12f}, {0.70f, 0.14f, 0.12f}, {0.14f, 0.30f, 0.80f}, {0.85f, 0.74f, 0.12f}};
    char label[4];
    uint32_t sig;
    int shows;

    if (xbox_face < 0 || xbox_face >= NFACES)
        return NULL;
    sig = gdl_button_glyph_sig(xbox_face);
    if (drawn[xbox_face] && drawn_sig[xbox_face] == sig)
        return glyph[xbox_face];
    shows = gdl_buttons_face_shows(xbox_face, label);
    if (shows == 4) {
        draw_glyph(glyph[xbox_face], label, NULL);
    } else if (shows >= 0 && !gdl_button_glyphs_on()) {
        /* The Xbox button in that place: the game's picture of it. */
        if (have_original & (1u << shows)) {
            memcpy(glyph[xbox_face], original[shows], sizeof glyph[xbox_face]);
        } else {
            static const char xbox_letter[] = "ABXY";
            char l[2] = {xbox_letter[shows], 0};
            draw_glyph(glyph[xbox_face], l, colours[shows]);
        }
    } else {
        char l[2] = {switch_letter[shows >= 0 ? shows : xbox_face], 0};
        draw_glyph(glyph[xbox_face], l, NULL);
    }
    drawn[xbox_face] = 1;
    drawn_sig[xbox_face] = sig;
    return glyph[xbox_face];
}

/* Which Xbox button a decoded picture shows, by its colour. */
int gdl_button_glyph_face_by_colour(const uint32_t *px)
{
    double r = 0, g = 0, b = 0;
    int i;

    for (i = 0; i < G * G; i++) {
        uint8_t c[4];
        memcpy(c, &px[i], 4);
        if (c[3] < 128)
            continue;
        r += c[0];
        g += c[1];
        b += c[2];
    }
    if (b > r && b > g)
        return FACE_X; /* blue */
    if (r > 1.6 * g && r > 1.6 * b)
        return FACE_B; /* red */
    if (r > 0.7 * g && g > 1.4 * b)
        return r > 0.85 * g ? FACE_Y : FACE_A; /* yellow, or green */
    return g > r && g > b ? FACE_A : -1;
}

int gdl_button_glyph_face(const GdlTexture *t, const uint32_t *decoded)
{
    uint64_t h;
    size_t i;

    if (t->fmt != D3DFMT_P8 || t->width != G || t->height != G || t->level_size[0] != G * G)
        return -1;
    h = gdl_texfmt_hash64(GDL_TEXFMT_FNV64_INIT, t->mem + t->level_off[0], G * G);
    for (i = 0; i < NHASHES; i++) {
        if (face_hashes[i] == h) {
            int face = gdl_button_glyph_face_by_colour(decoded);
            if (!logged[i]) {
                static const char names[] = "ABXY";
                logged[i] = 1;
                if (gdl_button_glyphs_on())
                    fprintf(stderr, "gdl: glyphs: picture %d is the Xbox %c, shown as the Switch %c\n", (int)i,
                            face >= 0 ? names[face] : '?', face >= 0 ? switch_letter[face] : '?');
                else
                    fprintf(stderr, "gdl: glyphs: picture %d is the Xbox %c\n", (int)i,
                            face >= 0 ? names[face] : '?');
            }
            return face;
        }
    }
    return -1;
}

void gdl_button_glyph_level(int face, int level, int w, int h, uint32_t *out)
{
    const uint32_t *src = gdl_button_glyph_pixels(face);
    int step = 1 << level, x, y, i, j;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            unsigned acc[4] = {0, 0, 0, 0}, n = 0;
            for (j = 0; j < step; j++) {
                for (i = 0; i < step; i++) {
                    int sx = x * step + i, sy = y * step + j, k;
                    uint8_t c[4];
                    if (sx >= G || sy >= G)
                        continue;
                    memcpy(c, &src[sy * G + sx], 4);
                    for (k = 0; k < 4; k++)
                        acc[k] += c[k];
                    n++;
                }
            }
            if (n) {
                uint8_t c[4];
                for (i = 0; i < 4; i++)
                    c[i] = (uint8_t)((acc[i] + n / 2) / n);
                memcpy(&out[y * w + x], c, 4);
            } else {
                out[y * w + x] = 0;
            }
        }
    }
}
