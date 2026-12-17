/* The [video] settings for the game's Options > Graphics page
 * (gdl_video_options.h). The table holds each option's gdl.ini values in
 * the order the page steps through them, the words the page shows for
 * them, and whether the renderer takes a change at once.
 *
 * Live: the internal resolution (gl_d3d.c reads gdl_config.scale at every
 * present), the aspect (gdl_d3d_present), the screen filter, fullscreen,
 * vsync, MSAA (the back buffer is made again at the next present) and
 * anisotropy (each texture takes it as it is next bound). Restart-only:
 * 60 fps interpolation (d3d_interp.c and the timer decide it once) and
 * the HD texture pack (the textures the game has loaded stay as they were
 * uploaded). */
#include "gdl_video_options.h"

#include "gdl_platform.h"

#include <SDL.h>
#ifdef __ANDROID__
#include <SDL_system.h>
#include <jni.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Choice {
    const char *value; /* in gdl.ini */
    const char *word;  /* on the page */
} Choice;

typedef struct Option {
    const char *label;
    const char *env;
    const Choice *choices;
    int n;
    int restart;
    /* The running game's choice, as an index into choices (-1: none of
     * them, the file's own value is shown). */
    int (*running)(const struct Option *o);
    void (*apply)(const char *value);
    /* The highest number this device is offered (NULL: all of them). */
    int (*cap)(void);
    /* Choice c's words when they change as the game runs (NULL: the
     * table's). */
    const char *(*word)(int c);
} Option;

/* The choice whose number is the largest at or below n (else the first). */
static int find_number(const Option *o, int n)
{
    int i, best = 0;

    for (i = 0; i < o->n; i++)
        if (atoi(o->choices[i].value) <= n)
            best = i;
    return best;
}

static const Choice interpolate_choices[] = {{"1", "60 fps"}, {"0", "30 fps"}};
static int interpolate_running(const Option *o)
{
    (void)o;
    return gdl_config.interpolate ? 0 : 1;
}

#ifdef __SWITCH__
static const Choice scale_choices[] = {{"0", "Auto"}, {"1", "1x"}, {"2", "2x"}, {"3", "3x"}};
#else
static const Choice scale_choices[] = {{"0", "Auto"}, {"1", "1x"}, {"2", "2x"}, {"3", "3x"},
                                       {"4", "4x"},   {"6", "6x"}, {"8", "8x"}};
#endif
static int scale_running(const Option *o)
{
    return find_number(o, gdl_config.scale);
}
static void scale_apply(const char *v)
{
    gdl_config.scale = gdl_config.scale_asked = atoi(v);
}
static int scale_cap(void)
{
    return gdl_config.scale_cap > 0 ? gdl_config.scale_cap : gdl_scale_platform_max();
}
/* The back buffer's real pixels: as wide as the renderer draws it (wider
 * with widescreen on) by 480 lines, at that scale; Auto with the lines it
 * is drawing now (its width too would run off the scroll on a wide
 * screen, src/game/menu_fit.c). */
static const char *scale_word(int c)
{
    static char buf[24];
    int n = atoi(scale_choices[c].value), w = gdl_video_view_w > 0 ? gdl_video_view_w : 640;

    if (n == 0) {
        if (gdl_video_view_scale <= 0)
            return scale_choices[c].word;
        snprintf(buf, sizeof buf, "Auto (%dp)", 480 * gdl_video_view_scale);
    } else {
        snprintf(buf, sizeof buf, "%dx%d", w * n, 480 * n);
    }
    return buf;
}

/* On: as wide as the window (Hor+); Off: the original 4:3. stretch or a
 * fixed W:H from the file shows as it is (W/H) until stepped; the page
 * doesn't offer them. */
static const Choice aspect_choices[] = {{"auto", "On"}, {"4:3", "Off"}};
static int aspect_running(const Option *o)
{
    (void)o;
    if (gdl_config.aspect_auto)
        return 0;
    if (!gdl_config.stretch && gdl_config.aspect == 0.0f)
        return 1;
    return -1;
}
static void aspect_apply(const char *v)
{
    gdl_config_set_aspect(v);
}

static const Choice filter_choices[] = {{"linear", "Smooth"}, {"nearest", "Sharp"}};
static int filter_running(const Option *o)
{
    (void)o;
    return gdl_config.filter_nearest ? 1 : 0;
}
static void filter_apply(const char *v)
{
    gdl_config.filter_nearest = strcmp(v, "nearest") == 0;
}

static const Choice msaa_choices[] = {{"0", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}};
static int msaa_running(const Option *o)
{
    return find_number(o, gdl_config.msaa);
}
static int msaa_cap(void)
{
    return gdl_msaa_cap();
}
static void msaa_apply(const char *v)
{
    gdl_config.msaa = atoi(v);
}

static const Choice aniso_choices[] = {{"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}};
static int aniso_running(const Option *o)
{
    return find_number(o, gdl_config.anisotropy);
}
static void aniso_apply(const char *v)
{
    gdl_config.anisotropy = atoi(v);
}

#ifndef __SWITCH__
static const Choice onoff_choices[] = {{"1", "On"}, {"0", "Off"}};
/* Android is always the whole screen (platform.c). */
#ifndef __ANDROID__
static int fullscreen_running(const Option *o)
{
    (void)o;
    return gdl_platform_fullscreen() ? 0 : 1;
}
static void fullscreen_apply(const char *v)
{
    gdl_platform_set_fullscreen(atoi(v));
}
#endif
static int vsync_running(const Option *o)
{
    (void)o;
    return gdl_config.vsync ? 0 : 1;
}
static void vsync_apply(const char *v)
{
    gdl_config.vsync = atoi(v) != 0 && !gdl_config.headless;
    gdl_platform_set_vsync(gdl_config.vsync);
    /* Off, the swap interval goes back to what gdl_platform_init set, as
     * a run that starts with vsync off has it. */
    if (!gdl_config.vsync && !gdl_config.headless)
        SDL_GL_SetSwapInterval(1);
}
#endif

/* The HD texture pack (docs/hd-textures.md), from the next start. On
 * Android, with no pack, the line offers to import one: the launcher
 * builds it on the PC, and the player picks it with Android's picker
 * (HdPack.java), which copies it next to gdl.ini. */
static const Choice hd_choices[] = {{"auto", "On"}, {"off", "Off"}};
static int hd_running(const Option *o)
{
    (void)o;
    return gdl_hd_textures_off() ? 1 : 0;
}
/* With no pack there is nothing to turn on: the line says so and doesn't
 * step. */
static int hd_none(void)
{
    return gdl_video_hd_pack && !gdl_video_hd_pack();
}
/* The line with no pack: the desktop's and the Switch's, and Android's,
 * where A imports one. */
static const char *const hd_none_words[] = {"No pack", "Import pack"};
#ifdef __ANDROID__
#define HD_NONE_WORD hd_none_words[1]
#else
#define HD_NONE_WORD hd_none_words[0]
#endif
static const char *hd_word(int c)
{
    return hd_none() ? HD_NONE_WORD : hd_choices[c].word;
}
#ifdef __ANDROID__
/* GameActivity.importHdPack: the picker, over the game. */
static void hd_import(void)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act = env ? (jobject)SDL_AndroidGetActivity() : NULL;
    jclass cls;
    jmethodID m;

    if (!act)
        return;
    cls = (*env)->GetObjectClass(env, act);
    m = (*env)->GetMethodID(env, cls, "importHdPack", "()V");
    if (m)
        (*env)->CallVoidMethod(env, act, m);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        fprintf(stderr, "gdl: graphics: no HD pack picker\n");
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}
#endif
int (*gdl_video_hd_pack)(void);

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const Option options[] = {
    {"Frame Rate", "GDL_INTERPOLATE", interpolate_choices, N(interpolate_choices), 1, interpolate_running, NULL, NULL, NULL},
    {"Resolution", "GDL_SCALE", scale_choices, N(scale_choices), 0, scale_running, scale_apply, scale_cap, scale_word},
    {"Widescreen", "GDL_ASPECT", aspect_choices, N(aspect_choices), 0, aspect_running, aspect_apply, NULL, NULL},
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    {"Fullscreen", "GDL_FULLSCREEN", onoff_choices, N(onoff_choices), 0, fullscreen_running, fullscreen_apply, NULL, NULL},
#endif
#ifndef __SWITCH__
    {"Vsync", "GDL_VSYNC", onoff_choices, N(onoff_choices), 0, vsync_running, vsync_apply, NULL, NULL},
#endif
    {"Anti Aliasing", "GDL_MSAA", msaa_choices, N(msaa_choices), 0, msaa_running, msaa_apply, msaa_cap, NULL},
    {"Anisotropy", "GDL_ANISOTROPY", aniso_choices, N(aniso_choices), 0, aniso_running, aniso_apply, NULL, NULL},
    {"Screen Filter", "GDL_FILTER", filter_choices, N(filter_choices), 0, filter_running, filter_apply, NULL, NULL},
    {"HD Textures", "GDL_HD_TEXTURES", hd_choices, N(hd_choices), 1, hd_running, NULL, NULL, hd_word},
};
#define NOPTIONS N(options)

static struct {
    int cur;     /* the page's choice; -1 shows other_value */
    int running; /* the running game's choice when the page opened */
    int changed; /* stepped since the page opened */
    int unsaved; /* stepped, but not in gdl.ini yet */
    char other_value[32];
} state[NOPTIONS];
static int started;

int gdl_video_option_count(void)
{
    return NOPTIONS;
}

const char *gdl_video_option_label(int i)
{
    return i >= 0 && i < NOPTIONS ? options[i].label : "";
}

int gdl_video_view_w, gdl_video_view_scale;

static const char *word(const Option *o, int c)
{
    return o->word ? o->word(c) : o->choices[c].word;
}

const char *gdl_video_option_value(int i)
{
    if (i < 0 || i >= NOPTIONS)
        return "";
    return state[i].cur >= 0 ? word(&options[i], state[i].cur) : state[i].other_value;
}

void gdl_video_option_each_word(int i, void (*fn)(const char *word, void *ctx), void *ctx)
{
    const Option *o;
    int c;

    if (i < 0 || i >= NOPTIONS)
        return;
    o = &options[i];
    for (c = 0; c < o->n; c++)
        fn(o->word && o->word != hd_word ? o->word(c) : o->choices[c].word, ctx);
    if (o->word == hd_word)
        for (c = 0; c < N(hd_none_words); c++)
            fn(hd_none_words[c], ctx);
}

int gdl_video_option_restart(int i)
{
    return i >= 0 && i < NOPTIONS && options[i].restart;
}

int gdl_video_option_pending(int i)
{
    return i >= 0 && i < NOPTIONS && options[i].restart && state[i].cur != state[i].running;
}

void gdl_video_options_open(void)
{
    int i, h = gdl_platform_screen_height();

    /* The screen the window is on now, which may not be the one it
     * started on. */
    if (h > 0)
        gdl_config_screen_changed(h);

    for (i = 0; i < NOPTIONS; i++) {
        const Option *o = &options[i];
        int run = o->running(o);
        /* A restart-only option keeps what the page chose earlier this
         * run, so a pending change still shows; the rest show the game. */
        if (!started || !o->restart || !state[i].changed) {
            state[i].cur = run;
            state[i].running = run;
        }
        if (!started) {
            const char *v = gdl_setting(o->env);
            char *c;
            snprintf(state[i].other_value, sizeof state[i].other_value, "%s", v ? v : "");
            for (c = state[i].other_value; *c; c++)
                if (*c == ':') /* the font has no ':' */
                    *c = '/';
        }
        if (!o->restart)
            state[i].changed = 0;
    }
    started = 1;
}

void gdl_video_option_step(int i, int dir)
{
    const Option *o;
    int c;

    if (i < 0 || i >= NOPTIONS)
        return;
    o = &options[i];
    if (o->word == hd_word && hd_none()) {
#ifdef __ANDROID__
        hd_import();
#endif
        return;
    }
    c = state[i].cur;
    if (c < 0) {
        c = 0;
    } else {
        /* Past the choices above the cap (Auto, 0, is never above it). */
        int k, cap = o->cap ? o->cap() : 0;
        for (k = 0; k < o->n; k++) {
            c = (c + (dir < 0 ? o->n - 1 : 1)) % o->n;
            if (!o->cap || atoi(o->choices[c].value) <= cap)
                break;
        }
    }
    state[i].cur = c;
    state[i].changed = 1;
    if (o->apply)
        o->apply(o->choices[c].value);
    /* Saved now, not when the page closes: a game closed on the page
     * (Android's Recents) keeps it. */
    state[i].unsaved = !gdl_config_path()[0] || gdl_setting_save(o->env, o->choices[c].value) != 0;
    if (!state[i].unsaved && getenv(o->env) && *getenv(o->env))
        fprintf(stderr, "gdl: graphics: %s is set in the environment, which wins over gdl.ini\n", o->env);
    fprintf(stderr, "gdl: graphics: %s %s%s\n", o->label, word(o, c),
            o->restart && c != state[i].running ? " (after a restart)" : "");
}

int gdl_video_options_close(void)
{
    int i, saved = 0, failed = 0;

    for (i = 0; i < NOPTIONS; i++) {
        const Option *o = &options[i];
        const char *v;
        if (!state[i].changed || state[i].cur < 0)
            continue;
        v = o->choices[state[i].cur].value;
        if (!o->restart)
            state[i].changed = 0;
        if (!gdl_config_path()[0]) {
            failed = 1;
            continue;
        }
        /* Each step saved its own (gdl_video_option_step); only one that
         * couldn't is written again. */
        if (!state[i].unsaved || gdl_setting_save(o->env, v) == 0) {
            state[i].unsaved = 0;
            saved++;
        } else {
            failed = 1;
        }
    }
    if (saved)
        fprintf(stderr, "gdl: graphics: %d setting%s in %s\n", saved, saved == 1 ? "" : "s", gdl_config_path());
    if (failed && !gdl_config_path()[0])
        fprintf(stderr, "gdl: graphics: no settings file (headless without GDL_CONFIG); nothing saved\n");
    return failed && !saved ? -1 : saved;
}
