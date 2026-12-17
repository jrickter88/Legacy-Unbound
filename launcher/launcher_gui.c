/* The launcher's window (launcher_gui.h). Each frame redraws everything
 * into an ARGB buffer from the state below; every clickable control adds
 * {id, rect} to a hit list while it draws, and input looks the pointer up
 * in the last frame's list. Layout is a fixed 960 x 600 space, scaled and
 * letterboxed into the window. */
#include "launcher_gui.h"

#include "gdl_invite.h"
#include "gdl_platform.h"
#include "launcher_core.h"
#include "lc_links.h"
#include "lc_update.h"
#include "texpack_build.h"
#include "texpack_review.h"
#include "ui_draw.h"
#include "ui_font.h"
#include "ui_icon.h"
#include "ui_notes.h"
#include "ui_report.h"
#include "ui_saves.h"
#include "ui_scene.h"

#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gdl_texpack.h"
#include "third_party/stb_image_write.h"

/* What the launcher calls the machine it runs on ("this PC" reads right
 * on a Linux machine or a Steam Deck too), and the port it is. */
#ifdef __APPLE__
#define LC_HERE "Mac"
#define LC_HERE_CAPS "MAC"
#define LC_PORT "Mac"
#define LC_PORT_CAPS "MAC"
#elif defined(__linux__)
#define LC_HERE "PC"
#define LC_HERE_CAPS "PC"
#define LC_PORT "Linux"
#define LC_PORT_CAPS "LINUX"
#else
#define LC_HERE "PC"
#define LC_HERE_CAPS "PC"
#define LC_PORT "PC"
#define LC_PORT_CAPS "PC"
#endif

#define LW 960.0f
#define LH 600.0f
#define SIDE_W 208.0f
#define HERO_HOME 352.0f
#define HERO_PAGE 236.0f
#define HERO_REVIEW 40.0f /* the review needs the room */
#define CAPTION_H 34.0f
#define BIND_TOP 60.0f     /* the bindings grid, below the hero */
#define BIND_LABEL_W 74.0f /* each binding's label, left of its field */

/* Theme. */
#define BG UI_RGB(18, 19, 28)
#define SIDE UI_RGB(13, 14, 21)
#define LINE UI_RGB(38, 40, 56)
#define CARD UI_RGB(27, 29, 42)
#define CARD_HOVER UI_RGB(34, 37, 54)
#define SEL UI_RGB(34, 37, 58)
#define TEXT UI_RGB(236, 230, 216)
#define TEXT2 UI_RGB(201, 195, 182)
#define MUTED UI_RGB(169, 163, 154)
#define DIM UI_RGB(120, 116, 110)
#define ACCENT UI_RGB(226, 178, 92)
#define ACCENT_HOVER UI_RGB(240, 203, 133)
#define ON_ACCENT UI_RGB(26, 20, 8)
#define OUTLINE UI_RGB(58, 61, 85)
#define OUTLINE_HOVER UI_RGB(96, 100, 130)
#define GOOD UI_RGB(111, 207, 151)
#define BAD UI_RGB(229, 115, 115)
#define TITLE UI_RGB(255, 248, 234)
#define EYEBROW UI_RGB(243, 226, 184)

enum {
    ID_NONE,
    ID_BLOCK,
    ID_MIN,
    ID_MAX,
    ID_CLOSE,
    ID_PLAY,
    ID_TO_GRAPHICS,
    ID_RECOMMEND,
    ID_OPEN_FOLDER,
    ID_TAB_KEYS,
    ID_TAB_PAD,
    ID_RESET_BINDS,
    ID_MODAL_YES,
    ID_MODAL_NO,
    ID_MODAL_ALT,
    ID_SIDE_TITLE,
    ID_REPORT,
    ID_HD_MODEL,
    ID_HD_USE,
    ID_HD_STYLE,
    ID_HD_FETCH,
    ID_HD_BUILD_PC,
    ID_HD_BUILD_NX,
    ID_HD_CANCEL,
    ID_HD_FOLDER,
    ID_HD_COPY,
    ID_HD_REVIEW,
    ID_RV_BACK,
    ID_RV_FOLDER,
    ID_RV_PREV,
    ID_RV_NEXT,
    ID_RV_CANCEL,
    ID_RV_WHOLE,
    ID_RV_THUMB_PREV,
    ID_RV_THUMB_NEXT,
    ID_RV_OVERVIEW,
    ID_RV_CLEAR,
    ID_RV_PICK_PREV,
    ID_RV_PICK_NEXT,
    ID_RV_PICK_CLOSE,
    ID_UPDATE,
    ID_PORTABLE,
    ID_SAVES_EXPORT,
    ID_SAVES_IMPORT,
    ID_SAVES_RESTORE,
    ID_SAVES_FOLDER,
    ID_NAV = 100,    /* + page */
    ID_DROP = 200,   /* + graphics row */
    ID_OPTION = 300, /* + choice */
    ID_BIND = 400,   /* + binding */
    ID_CARD = 500,   /* + card */
    ID_RV_TILE = 600,  /* + candidate */
    ID_RV_THUMB = 620, /* + thumbnail */
    ID_RV_GROUP = 640, /* + group tab */
    ID_RV_PICK = 680   /* + folder in the picker */
};

enum { PAGE_HOME, PAGE_GRAPHICS, PAGE_CONTROLS, PAGE_HD, NPAGES, PAGE_REVIEW = NPAGES };
static const char *const page_names[] = {"Play", "Graphics", "Controls", "HD textures"};
static const int page_icons[] = {0, 1, 2, 6};
static const char *const soon_names[] = {"Build (soon)", "Game data (soon)", "Mods (soon)"};

typedef struct {
    const char *label, *value;
} Choice;

typedef struct {
    const char *title, *env; /* GDL_WIDTH stands for the width x height pair */
    const Choice *choices;
    int n;
} Row;

static const Choice c_display[] = {{"Window", "0"}, {"Fullscreen", "1"}};
static const Choice c_size[] = {{"Fit the desktop", "0x0"},     {"640 x 480", "640x480"},
                                {"960 x 720", "960x720"},       {"1280 x 960", "1280x960"},
                                {"1600 x 1200", "1600x1200"},   {"1920 x 1440", "1920x1440"}};
static const Choice c_aspect[] = {{"Auto (fill the screen)", "auto"},  {"4:3 (the original)", "4:3"}, {"16:9 widescreen", "16:9"},
                                  {"16:10 widescreen", "16:10"},  {"21:9 ultrawide", "21:9"},
                                  {"Stretch to fill", "stretch"}};
static const Choice c_vsync[] = {{"Off", "0"}, {"On", "1"}};
static const Choice c_frames[] = {{"60 fps", "1"}, {"30 fps", "0"}};
/* Labelled with their real pixels for this screen (graphics_caps). */
static Choice c_scale[] = {{"Fit the screen", "0"}, {"1x", "1"}, {"2x", "2"}, {"3x", "3"},
                           {"4x", "4"},             {"6x", "6"}, {"8x", "8"}};
static const Choice c_filter[] = {{"Smooth", "linear"}, {"Sharp pixels", "nearest"}};
static const Choice c_aniso[] = {{"Off", "1"}, {"2x", "2"}, {"4x", "4"}, {"8x", "8"}, {"16x", "16"}};
static const Choice c_msaa[] = {{"Off", "0"}, {"2x MSAA", "2"}, {"4x MSAA", "4"}, {"8x MSAA", "8"}};
static const Choice c_hd_use[] = {{"On", "auto"}, {"Off", "off"}};
static const Choice c_volume[] = {{"100%", "100"}, {"80%", "80"}, {"60%", "60"},
                                  {"40%", "40"},   {"20%", "20"}, {"Muted", "0"}};
#define N(a) (int)(sizeof(a) / sizeof((a)[0]))

enum {
    ROW_DISPLAY,
    ROW_SIZE,
    ROW_ASPECT,
    ROW_VSYNC,
    ROW_VOLUME,
    ROW_FRAMES,
    ROW_SCALE,
    ROW_FILTER,
    ROW_ANISO,
    ROW_MSAA,
    NROWS
};
#define ROWS_PER_COLUMN 5
static Row rows[NROWS] = {
    {"Display", "GDL_FULLSCREEN", c_display, N(c_display)},
    {"Window size", "GDL_WIDTH", c_size, N(c_size)},
    {"Picture shape", "GDL_ASPECT", c_aspect, N(c_aspect)},
    {"Vsync", "GDL_VSYNC", c_vsync, N(c_vsync)},
    {"Volume", "GDL_VOLUME", c_volume, N(c_volume)},
    {"Frame rate", "GDL_INTERPOLATE", c_frames, N(c_frames)},
    {"Resolution", "GDL_SCALE", c_scale, N(c_scale)},
    {"Filter", "GDL_FILTER", c_filter, N(c_filter)},
    {"Textures", "GDL_ANISOTROPY", c_aniso, N(c_aniso)},
    {"Anti-aliasing", "GDL_MSAA", c_msaa, N(c_msaa)},
};

/* Controller buttons, by SDL's names (src/platform/xdk/xapi/pad.c). */
static const Choice c_pad[] = {
    {"A", "a"},         {"B", "b"},           {"X", "x"},           {"Y", "y"},
    {"Back", "back"},   {"Start", "start"},   {"Guide", "guide"},   {"L stick", "leftstick"},
    {"R stick", "rightstick"}, {"LB", "leftshoulder"}, {"RB", "rightshoulder"},
    {"Pad up", "dpup"}, {"Pad down", "dpdown"}, {"Pad left", "dpleft"}, {"Pad right", "dpright"},
    {"LT", "lefttrigger"}, {"RT", "righttrigger"}, {"(none)", ""}};

/* The Xbox controls, by gdl.ini key, as labels. */
static const Choice control_names[] = {
    {"A", "a"},          {"B", "b"},           {"X", "x"},           {"Y", "y"},
    {"Black", "black"},  {"White", "white"},   {"L trigger", "lt"},  {"R trigger", "rt"},
    {"Start", "start"},  {"Back", "back"},     {"L click", "ls"},    {"R click", "rs"},
    {"D-pad up", "dpad_up"}, {"D-pad down", "dpad_down"}, {"D-pad left", "dpad_left"},
    {"D-pad right", "dpad_right"}, {"L stick up", "left_up"}, {"L stick down", "left_down"},
    {"L stick left", "left_left"}, {"L stick right", "left_right"}, {"R stick up", "right_up"},
    {"R stick down", "right_down"}, {"R stick left", "right_left"}, {"R stick right", "right_right"}};

typedef struct {
    int id;
    float x, y, w, h;
} Hit;

#define MAX_HITS 256
#define MAX_BINDS 32

static struct {
    int page;
    float hero;
    double t, dt;
    int hover, pressed;
    float mx, my;
    int maximised;
    int typical; /* screenshots: a fixed PC */
    LcHardware hw;
    /* The open dropdown: a graphics row, or a controller binding. */
    int drop_row, drop_bind;
    float drop_x, drop_y, drop_w, drop_h;
    /* Controls. */
    int pad_tab, capture;
    int nbinds;
    const GdlSetting *binds[MAX_BINDS];
    /* Messages. */
    int modal;
    char modal_title[64], modal_text[600], modal_yes[32];
    void (*modal_cb)(void);
    /* An update's dialog: the release's notes under the text, scrolled
     * by the wheel and the arrow keys (modal_scroll_max from the last
     * frame). */
    const char *modal_notes;
    char modal_notes_head[64];
    /* A second choice beside the main one (the release page). */
    char modal_alt[32];
    void (*modal_alt_cb)(void);
    float modal_scroll, modal_scroll_max;
    char toast[160];
    double toast_until;
    int quit, launched;
    /* A dropdown of the HD page: its choices, and what picking one does. */
    const Choice *drop_ch;
    int drop_n, drop_cur;
    void (*drop_cb)(int i);
    /* HD textures. */
    int hd_building, hd_nx, hd_fetching;
    double hd_checked;
    int hd_count[2], hd_scale[2];
    int hd_built[2]; /* the style each pack was built with (tp_styles) */
    int hd_style;    /* the style the next build makes: [video] hd_style */
    uint64_t hd_bytes[2];
    char hd_model[64];
    char sd_drive[8];
    /* The review (PAGE_REVIEW). */
    int rv_folder, rv_tex, rv_thumb0;
    float rv_cx, rv_cy;
    int rv_picking, rv_group, rv_pick_page, rv_pick_first;
    /* "Report a problem" (docs/report.md): its pages over the window. */
    int report_on, report_opened;
    /* "Saves" (docs/cross-save.md): its pages over the window. */
    int saves_on;
} st;

static UiReport report;
static UiSaves saves;

static Hit hits[MAX_HITS], last_hits[MAX_HITS];
static int nhits, nlast_hits;

static void hit(int id, float x, float y, float w, float h)
{
    if (nhits < MAX_HITS) {
        hits[nhits].id = id;
        hits[nhits].x = x;
        hits[nhits].y = y;
        hits[nhits].w = w;
        hits[nhits].h = h;
        nhits++;
    }
}

/* The id under a layout point, newest first. */
static int hit_at(float x, float y)
{
    int i;

    for (i = nlast_hits - 1; i >= 0; i--) {
        const Hit *h = &last_hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return h->id;
    }
    return ID_NONE;
}

static void toast(const char *s)
{
    snprintf(st.toast, sizeof st.toast, "%s", s);
    st.toast_until = st.t + 6.0;
}

static float hero_target(void)
{
    return st.page == PAGE_HOME ? HERO_HOME : st.page == PAGE_REVIEW ? HERO_REVIEW : HERO_PAGE;
}

static void drop_close(void)
{
    st.drop_row = st.drop_bind = -1;
    st.drop_ch = NULL;
    st.drop_cb = NULL;
}

static void modal_open(const char *title, const char *text, const char *yes, void (*cb)(void))
{
    st.modal = 1;
    snprintf(st.modal_title, sizeof st.modal_title, "%s", title);
    snprintf(st.modal_text, sizeof st.modal_text, "%s", text);
    snprintf(st.modal_yes, sizeof st.modal_yes, "%s", yes ? yes : "");
    st.modal_cb = cb;
    st.modal_notes = NULL;
    st.modal_scroll = st.modal_scroll_max = 0;
    st.modal_alt[0] = 0;
    st.modal_alt_cb = NULL;
    drop_close();
    st.capture = -1;
}

/* ---- settings ---- */

static const char *saved(const char *env)
{
    const char *v = gdl_setting_saved(env);
    return v ? v : "";
}

static int known(const char *env)
{
    return gdl_setting_default(env) != NULL;
}

static void save(const char *env, const char *value)
{
    if (gdl_setting_save(env, value) != 0)
        modal_open("Something went wrong",
                   "The settings file couldn't be written. Check that the folder in Graphics, "
                   "Open the settings folder, isn't read-only.",
                   NULL, NULL);
}

/* The row's current value, as its choices write it. */
static void row_value(int r, char *out, int n)
{
    if (strcmp(rows[r].env, "GDL_WIDTH") == 0)
        snprintf(out, (size_t)n, "%sx%s", saved("GDL_WIDTH"), saved("GDL_HEIGHT"));
    else
        snprintf(out, (size_t)n, "%s", saved(rows[r].env));
}

static int choice_index(const Choice *ch, int n, const char *v)
{
    int i;

    for (i = 0; i < n; i++)
        if (SDL_strcasecmp(ch[i].value, v) == 0)
            return i;
    return -1;
}

static void row_set(int r, int i)
{
    const char *v = rows[r].choices[i].value;

    if (strcmp(rows[r].env, "GDL_WIDTH") == 0) {
        char w[16];
        const char *x = strchr(v, 'x');
        snprintf(w, sizeof w, "%.*s", (int)(x - v), v);
        save("GDL_WIDTH", w);
        save("GDL_HEIGHT", x + 1);
    } else {
        save(rows[r].env, v);
    }
}

/* The Resolution and Anti-aliasing choices this screen is offered
 * (docs/pc-settings.md), the same caps the game applies: Resolution up to
 * twice the screen's height, each labelled with its real pixels, as wide
 * as the picture shape draws them. The game opens on the first display,
 * whose size st.hw has. */
static void graphics_caps(void)
{
    static char labels[N(c_scale)][48];
    int i, cap = gdl_scale_device_cap(st.hw.screen_h, 0), vw = 640;
    const char *a = saved("GDL_ASPECT");
    float wa = 0.0f, ha = 0.0f;

    if (SDL_strcasecmp(a, "auto") == 0 || !*a) {
        if (st.hw.screen_w > 0 && st.hw.screen_h > 0)
            vw = gdl_view_width((float)st.hw.screen_w / (float)st.hw.screen_h);
    } else if (sscanf(a, "%f:%f", &wa, &ha) == 2 && wa > 0.0f && ha > 0.0f) {
        vw = gdl_view_width(wa / ha);
    }
    rows[ROW_SCALE].n = 0;
    for (i = 0; i < N(c_scale); i++) {
        int n = atoi(c_scale[i].value);
        if (n > cap)
            break;
        if (n == 0) {
            int s = gdl_scale_auto(st.hw.screen_h);
            if (st.hw.screen_h > 0)
                snprintf(labels[i], sizeof labels[i], "Fit the screen (%dx%d)", vw * s, 480 * s);
            else
                snprintf(labels[i], sizeof labels[i], "Fit the screen");
        } else {
            snprintf(labels[i], sizeof labels[i], "%dx%d", vw * n, 480 * n);
        }
        c_scale[i].label = labels[i];
        rows[ROW_SCALE].n = i + 1;
    }
    rows[ROW_MSAA].n = 0;
    for (i = 0; i < N(c_msaa); i++)
        if (atoi(c_msaa[i].value) <= gdl_msaa_cap())
            rows[ROW_MSAA].n = i + 1;
}

/* A gdl.ini value above its cap, lowered as the game would lower it. */
static void graphics_caps_apply(void)
{
    int r, rs[] = {ROW_SCALE, ROW_MSAA};

    graphics_caps();
    for (r = 0; r < 2; r++) {
        const Row *w = &rows[rs[r]];
        const char *v = saved(w->env);
        if (*v && w->n > 0 && atoi(v) > atoi(w->choices[w->n - 1].value))
            save(w->env, w->choices[w->n - 1].value);
    }
}

/* The choice that suits this PC, or -1. */
static int row_recommended(int r)
{
    switch (r) {
    case ROW_DISPLAY: return 0;
    case ROW_SIZE: return 0;   /* the largest 640x480 multiple that fits */
    case ROW_ASPECT: return 0; /* auto: as wide as the window or screen */
    case ROW_VSYNC: return lc_vsync_fps(st.hw.hz) > 0.0 ? 1 : 0;
    case ROW_FRAMES: return 0; /* 60 fps: a frame drawn between each two of the game's */
#ifdef __APPLE__
    case ROW_SCALE: return rows[r].n > 3 ? 3 : rows[r].n - 1; /* 3x: a Mac's GL has no time for 4x (docs/macos.md) */
#else
    case ROW_SCALE: return 0;
#endif
    case ROW_FILTER: return 0;
    case ROW_ANISO: return 4;  /* 16x */
    case ROW_MSAA: return rows[r].n > 2 ? 2 : rows[r].n - 1; /* 4x */
    case ROW_VOLUME: return 0;
    }
    return -1;
}

/* Why a row doesn't matter now, or NULL. */
static const char *row_dimmed(int r, char *buf, int n)
{
    if (r == ROW_SIZE && strcmp(saved("GDL_FULLSCREEN"), "1") == 0)
        return "Fullscreen uses the whole screen.";
    if (r == ROW_VSYNC && st.hw.hz > 0 && lc_vsync_fps(st.hw.hz) <= 0.0) {
        snprintf(buf, (size_t)n, "No vsync rate on a %d Hz screen is near the game's 29.4 fps.", st.hw.hz);
        return buf;
    }
    return NULL;
}

static void apply_recommended(void)
{
    int r;

    for (r = 0; r < NROWS; r++)
        if (known(rows[r].env) && row_recommended(r) >= 0)
            row_set(r, row_recommended(r));
}

static void collect_binds(void)
{
    const char *prefix = st.pad_tab ? "GDL_BUTTON_" : "GDL_KEY_";
    int i;

    st.nbinds = 0;
    for (i = 0; i < gdl_setting_count() && st.nbinds < MAX_BINDS; i++)
        if (strncmp(gdl_setting_at(i)->env, prefix, strlen(prefix)) == 0)
            st.binds[st.nbinds++] = gdl_setting_at(i);
}

static const char *control_label(const char *key)
{
    int i = choice_index(control_names, N(control_names), key);
    return i >= 0 ? control_names[i].label : key;
}

/* ---- updates (lc_update.h, docs/updater.md) ---- */

/* The check at start and the update, each on a thread of its own; the
 * frame loop watches upd.state. */
static LcUpdate upd;
static int upd_seen;     /* the last state upd_poll acted on */
static int upd_applying; /* the player pressed Update */

static void button(UiCanvas *c, int id, float x, float y, float w, float h, const char *label, int primary,
                   float size);
static float button_w(UiCanvas *c, const char *label, float size, float pad);

static int SDLCALL upd_check_thread(void *u)
{
    (void)u;
    lc_update_check(&upd);
    return 0;
}

static int SDLCALL upd_apply_thread(void *u)
{
    (void)u;
    lc_update_apply(&upd);
    return 0;
}

static void upd_start(void)
{
    SDL_Thread *t;

    upd.state = LU_APPLYING;
    upd_applying = 1;
    t = SDL_CreateThread(upd_apply_thread, "update", NULL);
    if (t)
        SDL_DetachThread(t);
    else
        upd.state = LU_AVAILABLE;
}

static void upd_poll(void)
{
    char err[600];
    int s = upd.state;

    if (s == upd_seen)
        return;
    upd_seen = s;
    if (s == LU_AVAILABLE && getenv("GDL_UPDATE_TEST_APPLY") && !lc_update_notify_only()) {
        /* Tests (update_e2e_mac.py --gui): as if Update were clicked, once;
         * the launcher it starts again doesn't. */
#ifdef _WIN32
        _putenv("GDL_UPDATE_TEST_APPLY=");
#else
        unsetenv("GDL_UPDATE_TEST_APPLY");
#endif
        upd_start();
        return;
    }
    if (s == LU_DONE) {
        if (lc_update_restart(err, sizeof err) == 0)
            st.quit = 1;
        else
            modal_open("Updated", err, NULL, NULL);
    } else if (s == LU_FAILED && upd_applying) {
        /* Only a failed update says so; a failed check stays quiet. */
        upd_applying = 0;
        modal_open("The update didn't finish", upd.err, NULL, NULL);
        upd.state = LU_AVAILABLE;
        upd_seen = LU_AVAILABLE;
    } else if (s == LU_FAILED) {
        fprintf(stderr, "launcher: update check: %s\n", upd.err);
    }
}

static void upd_open_page(void)
{
    const char *page = lc_update_page(&upd);

    if (strncmp(page, "https://", 8) != 0 || SDL_OpenURL(page) != 0)
        modal_open("Something went wrong", "The release page couldn't be opened.", NULL, NULL);
}

/* The release's notes under the dialog's text, when it has any. */
static void upd_notes(void)
{
    if (!upd.rel.notes[0])
        return;
    st.modal_notes = upd.rel.notes;
    snprintf(st.modal_notes_head, sizeof st.modal_notes_head, "WHAT'S NEW IN V%s", upd.version);
}

static void upd_ask(void)
{
    char text[400];

    if (lc_update_notify_only() && upd.rel.notes[0]) {
        /* A build whose releases have no files to install (docs/updater.md,
         * "Apply or notify"): the notes, then the page on a click. */
        snprintf(text, sizeof text, "This build can't install it by itself: get it from the release page.");
        modal_open("Update available", text, "Release page", upd_open_page);
        upd_notes();
        return;
    }
    if (lc_update_notify_only()) {
        /* Notify mode: the release page, in the browser (https only). */
        const char *page = lc_update_page(&upd);
        if (strncmp(page, "https://", 8) != 0 || SDL_OpenURL(page) != 0) {
            snprintf(text, sizeof text, "v%s is out. Get it from the project's releases%s%s.", upd.version,
                     page[0] ? ": " : "", page);
            modal_open("Update available", text, NULL, NULL);
        }
        return;
    }
    snprintf(text, sizeof text,
             "The launcher downloads v%s, checks every file against the release's SHA256SUMS, swaps them in and "
             "starts again. Your saves and settings are not touched.",
             upd.version);
    if (upd.rel.notes[0]) {
        char title[64];
        snprintf(title, sizeof title, "Update to v%s?", upd.version);
        modal_open(title, text, "Update now", upd_start);
        upd_notes();
        snprintf(st.modal_alt, sizeof st.modal_alt, "Release page");
        st.modal_alt_cb = upd_open_page;
        return;
    }
    modal_open("Update the launcher?", text, "Update", upd_start);
}

/* The banner beside PLAY: an update to have, or the one under way. */
static void upd_banner(UiCanvas *c, float x, float y, float w, float h)
{
    char line[160];
    int s = upd.state;

    if (s != LU_AVAILABLE && s != LU_APPLYING && s != LU_DONE)
        return;
    ui_round_rect(c, x, y, w, h, 10, CARD);
    ui_round_frame(c, x, y, w, h, 10, 1, s == LU_AVAILABLE ? ACCENT : LINE);
    if (s == LU_AVAILABLE) {
        /* With notes the button opens them, and the choice is there. */
        int notify = lc_update_notify_only(), notes = upd.rel.notes[0] != 0;
        const char *label = notes ? "What's new" : notify ? "Release page" : "Update";
        float bw = button_w(c, label, 14, 36);
        snprintf(line, sizeof line, "Update available: v%s", upd.version);
        ui_text(c, UI_BOLD, 13, x + 16, y + 23, TEXT, line);
        ui_text(c, UI_REGULAR, 12, x + 16, y + 42, MUTED,
                notify ? "On the project's GitHub releases."
                : notes ? "Nothing changes until you say so."
                        : "Saves and settings stay as they are.");
        button(c, ID_UPDATE, x + w - bw - 10, y + 10, bw, h - 20, label, 1, 14);
        return;
    }
    snprintf(line, sizeof line, s == LU_DONE ? "Updated to v%s: starting again" : "Updating to v%s", upd.version);
    ui_text(c, UI_BOLD, 13, x + 16, y + 23, TEXT, line);
    if (s == LU_APPLYING) {
        double f = upd.total > 0 ? (double)upd.got / (double)upd.total : 0.0;
        if (upd.files)
            snprintf(line, sizeof line, "File %d of %d", upd.file, upd.files);
        else
            snprintf(line, sizeof line, "Asking for the files");
        ui_text(c, UI_REGULAR, 12, x + 16, y + 42, MUTED, line);
        ui_round_rect(c, x + w - 150, y + 34, 130, 6, 3, LINE);
        if (f > 0)
            ui_round_rect(c, x + w - 150, y + 34, 130 * (float)(f > 1 ? 1 : f), 6, 3, ACCENT);
    }
}

/* ---- jobs ---- */

static void play(void)
{
    char err[600];

    if (lc_play(err, sizeof err, 0, NULL) != 0) {
        modal_open("The game didn't start", err, NULL, NULL);
        return;
    }
    st.launched = 1;
    st.quit = 1;
}

static void open_folder(void)
{
    char url[1200], dir[1024];
    size_t n;

    snprintf(dir, sizeof dir, "%s", gdl_config_path());
    n = strlen(dir);
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
        dir[--n] = 0;
    /* file:///C:/... on Windows; a POSIX path already starts with its /. */
    snprintf(url, sizeof url, dir[0] == '/' ? "file://%s" : "file:///%s", dir);
    if (!dir[0] || SDL_OpenURL(url) != 0)
        modal_open("Something went wrong", "The settings folder couldn't be opened.", NULL, NULL);
}

/* Portable mode (gdl_portable.h): settings and saves next to the game. */
static void portable_switch(void)
{
    char msg[1200];
    int on = !lc_portable_on();

    if (lc_portable_set(on, msg, (int)sizeof msg) != 0) {
        modal_open("Nothing was changed", msg, NULL, NULL);
        return;
    }
    modal_open(on ? "Portable mode is on" : "Portable mode is off", msg, NULL, NULL);
}

static void portable_ask(void)
{
    char text[600];

    if (lc_portable_locked()) {
        modal_open("Portable mode", "GDL_USER_DIR is set, so the game keeps its files where that says.", NULL,
                   NULL);
        return;
    }
    if (lc_portable_on())
        snprintf(text, sizeof text,
                 "Settings, saves, the HD pack and logs go back to your user folder. If it has no settings yet, "
                 "the files from user-data next to the game are copied there. user-data stays as it is.");
    else
        snprintf(text, sizeof text,
                 "Settings, saves, the HD pack and logs move to a user-data folder next to the game, in %s, so "
                 "the whole game can live on a USB stick or another drive. Your files are copied there; "
                 "your user folder stays as it is. Updates never touch user-data.",
                 lc_portable_game_dir()[0] ? lc_portable_game_dir() : "the game's folder");
    modal_open(lc_portable_on() ? "Use your user folder?" : "Keep files with the game?", text,
               lc_portable_on() ? "Switch back" : "Keep them with the game", portable_switch);
}

static void reset_binds(void)
{
    int i;

    for (i = 0; i < st.nbinds; i++)
        save(st.binds[i]->env, st.binds[i]->def);
    toast(st.pad_tab ? "Controller buttons are back to their defaults." : "Keys are back to their defaults.");
}

/* ---- widgets ---- */

static void button(UiCanvas *c, int id, float x, float y, float w, float h, const char *label, int primary,
                   float size)
{
    int hov = st.hover == id;

    if (primary) {
        ui_round_rect(c, x, y, w, h, 10, hov ? ACCENT_HOVER : ACCENT);
        ui_center_text(c, UI_BOLD, size, x, y, w, h, ON_ACCENT, label);
    } else {
        ui_round_rect(c, x, y, w, h, 10, hov ? CARD_HOVER : CARD);
        ui_round_frame(c, x, y, w, h, 10, 1, hov ? OUTLINE_HOVER : OUTLINE);
        ui_center_text(c, UI_BOLD, size, x, y, w, h, TEXT, label);
    }
    hit(id, x, y, w, h);
}

static float button_w(UiCanvas *c, const char *label, float size, float pad)
{
    return ui_text_width(c, UI_BOLD, size, label) + pad;
}

static void chevron(UiCanvas *c, float x, float y, uint32_t col)
{
    float p[] = {x - 4, y - 2, x, y + 2, x + 4, y - 2};
    ui_polyline(c, p, 3, 1.5f, col);
}

/* A dropdown field showing label. */
static void field(UiCanvas *c, int id, float x, float y, float w, float h, const char *label, int dim,
                  int active)
{
    char buf[128];
    int hov = st.hover == id && !dim;
    uint32_t border = active ? ACCENT : hov ? OUTLINE_HOVER : OUTLINE;

    ui_round_rect(c, x, y, w, h, 8, hov ? CARD_HOVER : CARD);
    ui_round_frame(c, x, y, w, h, 8, 1, border);
    ui_text(c, UI_REGULAR, 13, x + 12, y + h / 2 + ui_font_ascent(c, UI_REGULAR, 13) * 0.36f,
            dim ? DIM : TEXT, ui_fit_end(c, UI_REGULAR, 13, w - 36, label, buf, sizeof buf));
    chevron(c, x + w - 15, y + h / 2, dim ? DIM : MUTED);
    hit(id, x, y, w, h);
}

static void icon(UiCanvas *c, int which, float x, float y, uint32_t col)
{
    switch (which) {
    case 0: { /* play */
        float p[] = {x + 4, y + 2, x + 15, y + 9, x + 4, y + 16, x + 4, y + 2};
        ui_polyline(c, p, 4, 1.6f, col);
        break;
    }
    case 1: { /* a screen on a stand */
        float p[] = {x + 1, y + 2, x + 17, y + 2, x + 17, y + 13, x + 1, y + 13, x + 1, y + 2};
        float s[] = {x + 9, y + 13, x + 9, y + 16, x + 5, y + 17, x + 13, y + 17};
        ui_polyline(c, p, 5, 1.5f, col);
        ui_polyline(c, s, 2, 1.5f, col);
        ui_polyline(c, s + 4, 2, 1.5f, col);
        break;
    }
    case 2: { /* a controller */
        float p[] = {x + 4, y + 5, x + 14, y + 5, x + 17, y + 14, x + 13, y + 14, x + 11, y + 11,
                     x + 7, y + 11, x + 5, y + 14, x + 1, y + 14, x + 4, y + 5};
        float h[] = {x + 4.5f, y + 8, x + 7.5f, y + 8};
        float v[] = {x + 6, y + 6.5f, x + 6, y + 9.5f};
        ui_polyline(c, p, 9, 1.5f, col);
        ui_polyline(c, h, 2, 1.3f, col);
        ui_polyline(c, v, 2, 1.3f, col);
        ui_circle(c, x + 12.5f, y + 8, 1.2f, col);
        break;
    }
    case 3: { /* a hammer: the build */
        float h[] = {x + 3, y + 16, x + 11, y + 8};
        float hd[] = {x + 8, y + 3, x + 15, y + 10};
        ui_polyline(c, h, 2, 1.6f, col);
        ui_polyline(c, hd, 2, 3.4f, col);
        break;
    }
    case 4: /* a disc */
        ui_ring(c, x + 9, y + 9, 8, 1.5f, col);
        ui_ring(c, x + 9, y + 9, 2.5f, 1.3f, col);
        break;
    case 6: { /* a sparkle: HD textures */
        float a[] = {x + 9, y + 1, x + 11, y + 7, x + 17, y + 9, x + 11, y + 11, x + 9, y + 17,
                     x + 7, y + 11, x + 1, y + 9, x + 7, y + 7, x + 9, y + 1};
        ui_polyline(c, a, 9, 1.5f, col);
        ui_circle(c, x + 15.5f, y + 2.5f, 1.3f, col);
        break;
    }
    default: { /* a scroll: mods */
        float p[] = {x + 4, y + 2, x + 15, y + 2, x + 15, y + 16, x + 4, y + 16, x + 4, y + 2};
        float l1[] = {x + 7, y + 7, x + 12, y + 7};
        float l2[] = {x + 7, y + 11, x + 12, y + 11};
        ui_polyline(c, p, 5, 1.5f, col);
        ui_polyline(c, l1, 2, 1.3f, col);
        ui_polyline(c, l2, 2, 1.3f, col);
        break;
    }
    }
}

/* ---- the frame ---- */

static void sidebar(UiCanvas *c)
{
    int i;

    ui_rect(c, 0, 0, SIDE_W, LH, SIDE);
    ui_rect(c, SIDE_W - 1, 0, 1, LH, LINE);
    ui_text(c, UI_DISPLAY, 21, 24, 46, ACCENT, "Legacy Unbound");
    ui_text(c, UI_REGULAR, 12, 24, 66, MUTED, "Fan-made " LC_PORT " port");
    hit(ID_SIDE_TITLE, 14, 20, SIDE_W - 28, 56);
    for (i = 0; i < NPAGES; i++) {
        float y = 90 + 48 * i;
        int sel = st.page == i || (i == PAGE_HD && st.page == PAGE_REVIEW), hov = st.hover == ID_NAV + i;
        if (sel || hov)
            ui_round_rect(c, 14, y, SIDE_W - 28, 44, 8, sel ? SEL : CARD);
        icon(c, page_icons[i], 28, y + 13, sel ? ACCENT : TEXT2);
        ui_text(c, sel ? UI_BOLD : UI_REGULAR, 14, 56, y + 27, sel ? TEXT : TEXT2, page_names[i]);
        hit(ID_NAV + i, 14, y, SIDE_W - 28, 44);
    }
    for (i = 0; i < 3; i++) {
        float y = LH - 22 - 40 * (3 - i);
        icon(c, 3 + i, 28, y + 11, DIM);
        ui_text(c, UI_REGULAR, 13, 56, y + 25, DIM, soon_names[i]);
    }
}

static void hero_title(UiCanvas *c)
{
    /* Home's title is short, so the party on the road stays in view. */
    static const char *const eyebrows[] = {LC_PORT_CAPS " PORT", "SETTINGS", "SETTINGS", "FROM YOUR DISC"};
    static const char *const titles[] = {"Legacy Unbound", "Graphics", "Controls", "HD textures"};
    float k = (st.hero - HERO_PAGE) / (HERO_HOME - HERO_PAGE);

    if (st.page == PAGE_REVIEW || st.hero < HERO_PAGE - 1)
        return;
    float size = 36 + 12 * k, base = st.hero - (22 + 10 * k);
    float x = SIDE_W + 40;
    int s;

    /* A scrim over the ground, so light text reads in daylight. */
    ui_vgrad_rect(c, SIDE_W, st.hero - 120, LW - SIDE_W, 120, UI_RGBA(0, 0, 0, 0), UI_RGBA(6, 7, 12, 110));
    for (s = 1; s <= 3; s++) {
        ui_text_tracked(c, UI_BOLD, 13, 3, x + 0.3f * s, base - size - 6 + s, UI_RGBA(0, 0, 0, 50),
                        eyebrows[st.page]);
        ui_text(c, UI_DISPLAY, size, x + 0.3f * s, base + s, UI_RGBA(0, 0, 0, 50), titles[st.page]);
    }
    ui_text_tracked(c, UI_BOLD, 13, 3, x, base - size - 6, EYEBROW, eyebrows[st.page]);
    ui_text(c, UI_DISPLAY, size, x, base, TITLE, titles[st.page]);
}

static void card(UiCanvas *c, int id, float x, float y, float w, const char *title, const char *line,
                 int status)
{
    char buf[256];
    int hov = st.hover == id;
    float tx = x + 16;

    ui_round_rect(c, x, y, w, 62, 10, hov ? CARD_HOVER : CARD);
    ui_round_frame(c, x, y, w, 62, 10, 1, LINE);
    if (status) {
        ui_circle(c, tx + 4.5f, y + 21, 4.5f, status > 0 ? GOOD : BAD);
        tx += 16;
    }
    ui_text(c, UI_BOLD, 13, tx, y + 26, TEXT, title);
    ui_text(c, UI_REGULAR, 12, x + 16, y + 47, MUTED, ui_fit_mid(c, UI_REGULAR, 12, w - 32, line, buf, sizeof buf));
    hit(id, x, y, w, 62);
}

static void page_home(UiCanvas *c)
{
    float x = SIDE_W + 40, y = st.hero + 28, w;
    float cw = (LW - x - 40 - 24) / 3;
    const char *exe = lc_game_exe();
    char line[1100];

    button(c, ID_PLAY, x, y, 150, 56, "PLAY", 1, 19);
    w = button_w(c, "Graphics", 16, 44);
    button(c, ID_TO_GRAPHICS, x + 162, y, w, 56, "Graphics", 0, 16);
    upd_banner(c, x + 162 + w + 12, y, LW - 40 - (x + 162 + w + 12), 56);
    y += 56 + 18;
    card(c, ID_CARD + 0, x, y, cw, "Game files",
         lc_has_disc()          ? lc_disc_where()
         : lc_disc_video_only() ? "Only VIDEO_TS: click for why"
                                : "Not found yet: click for how",
         lc_has_disc() ? 1 : -1);
    card(c, ID_CARD + 1, x + cw + 12, y, cw, "Game build", exe[0] ? exe : "Not built yet: click for how",
         exe[0] ? 1 : -1);
    snprintf(line, sizeof line, "%s", gdl_config_path()[0] ? gdl_config_path() : "No settings folder");
    card(c, ID_CARD + 2, x + 2 * (cw + 12), y, cw, "Settings", line, 0);
    /* For when the game won't start, or went wrong: the same steps as the
     * game's own (launcher/ui_report.c). */
    y += 62 + 16;
    w = button_w(c, "Report a problem", 13, 24);
    button(c, ID_REPORT, x, y, w, 34, "Report a problem", 0, 13);
    /* Moving saves between devices (docs/cross-save.md): the same pages as
     * the game's start screen, on the same row. */
    {
        static const struct {
            int id;
            const char *label;
        } sb[] = {{ID_SAVES_EXPORT, "Export saves"},
                  {ID_SAVES_IMPORT, "Import saves"},
                  {ID_SAVES_RESTORE, "Restore a backup"},
                  {ID_SAVES_FOLDER, "Open saves folder"}};
        float bx = x + w + 10;
        for (int i = 0; i < 4; i++) {
            w = button_w(c, sb[i].label, 13, 24);
            button(c, sb[i].id, bx, y, w, 34, sb[i].label, 0, 13);
            bx += w + 10;
        }
    }
}

/* ---- saves (docs/cross-save.md) ---- */

static void saves_open(int item)
{
    saves.switch_buttons = 0;
    saves.launcher = 1;
    saves.phone = 0;
    /* Written with the C library: the game isn't running while the
     * launcher shows. */
    ui_saves_open(&saves, lc_user_dir(), NULL, item);
    st.saves_on = 1;
    drop_close();
}

static void saves_end(void)
{
    ui_saves_close(&saves);
    st.saves_on = 0;
}

static void saves_after(int r)
{
    if (r == UI_SAVES_CLOSE)
        saves_end();
}

static void saves_key(SDL_Keycode sym)
{
    unsigned b = 0;

    if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER)
        b = UI_SAVES_B_OK;
    else if (sym == SDLK_ESCAPE)
        b = UI_SAVES_B_BACK;
    else if (sym == SDLK_UP)
        b = UI_SAVES_B_UP;
    else if (sym == SDLK_DOWN)
        b = UI_SAVES_B_DOWN;
    else if (sym == SDLK_LEFT)
        b = UI_SAVES_B_LEFT;
    else if (sym == SDLK_RIGHT)
        b = UI_SAVES_B_RIGHT;
    else if (sym == SDLK_BACKSPACE)
        ui_saves_type(&saves, '\b');
    else if ((sym >= SDLK_a && sym <= SDLK_z) || (sym >= SDLK_0 && sym <= SDLK_9))
        ui_saves_type(&saves, (int)sym);
    else if (sym >= SDLK_KP_1 && sym <= SDLK_KP_9)
        ui_saves_type(&saves, '1' + (int)(sym - SDLK_KP_1));
    else if (sym == SDLK_KP_0)
        ui_saves_type(&saves, '0');
    if (b)
        saves_after(ui_saves_input(&saves, b));
}

static void saves_poll(void)
{
    if (st.saves_on)
        ui_saves_poll(&saves);
}

static void saves_folder(void)
{
    char url[1200];
    const char *dir = lc_user_dir();

    snprintf(url, sizeof url, dir[0] == '/' ? "file://%s" : "file:///%s", dir);
    if (!dir[0] || SDL_OpenURL(url) != 0)
        modal_open("Something went wrong", "The saves folder couldn't be opened.", NULL, NULL);
}

/* ---- reporting a problem (docs/report.md) ---- */

static void report_open(void)
{
    const char *dirs[2];
    LcHardware hw;

    memset(&hw, 0, sizeof hw);
    lc_hardware(&hw, !st.typical, st.typical);
    /* Screenshots read nothing of this PC's. */
    dirs[0] = st.typical ? NULL : lc_user_dir();
    dirs[1] = NULL;
    report.switch_buttons = 0;
    report.keyboard = 1;
    report.deck = strcmp(gdl_report_platform(), "steamdeck") == 0;
    report.launcher = 1;
    ui_report_open(&report, dirs, NULL, hw.renderer[0] ? hw.renderer : NULL, lc_user_dir(),
                   gdl_report_url(gdl_setting("GDL_REPORT_URL")), 0);
    printf("launcher: report: %d files\n", gdl_report_count(&report.rep));
    st.report_on = 1;
    st.report_opened = 0;
    drop_close();
    if (!st.typical)
        SDL_StartTextInput();
}

static void report_end(void)
{
    ui_report_close(&report);
    st.report_on = 0;
    if (SDL_IsTextInputActive())
        SDL_StopTextInput();
}

/* What a press on the report's pages led to. */
static void report_after(int r)
{
    if (r == UI_REP_CLOSE)
        report_end();
    else if (r == UI_REP_OPEN_URL && SDL_OpenURL(report.url_full) != 0)
        toast("No browser opened. The link is on the page.");
}

static void report_poll(void)
{
    if (!st.report_on)
        return;
    report.t = st.t;
    ui_report_poll(&report);
    /* Sent with the issue form: it opens in the browser, filled in, once. */
    if (report.step == UI_REP_SENT && report.github && !st.report_opened) {
        st.report_opened = 1;
        if (!st.typical && SDL_OpenURL(report.url_full) != 0)
            toast("No browser opened. The link is on the page.");
    }
    if (report.step != UI_REP_TYPE && SDL_IsTextInputActive())
        SDL_StopTextInput();
}

/* The report's keys: typing on its first page; arrows, Enter and Escape. */
static void report_key(const SDL_KeyboardEvent *k)
{
    SDL_Keycode sym = k->keysym.sym;
    unsigned b = 0;

    if (report.step == UI_REP_TYPE) {
        if (sym == SDLK_BACKSPACE) {
            ui_report_backspace(&report);
            return;
        }
        if ((sym == SDLK_RETURN || sym == SDLK_KP_ENTER) && (k->keysym.mod & KMOD_SHIFT)) {
            ui_report_type(&report, "\n");
            return;
        }
    }
    if (k->repeat)
        return;
    if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER)
        b = report.step == UI_REP_TYPE ? UI_REP_B_START : UI_REP_B_OK;
    else if (sym == SDLK_ESCAPE)
        b = UI_REP_B_BACK;
    else if (sym == SDLK_UP)
        b = UI_REP_B_UP;
    else if (sym == SDLK_DOWN)
        b = UI_REP_B_DOWN;
    else if (sym == SDLK_LEFT && report.step != UI_REP_TYPE)
        b = UI_REP_B_LEFT;
    else if (sym == SDLK_RIGHT && report.step != UI_REP_TYPE)
        b = UI_REP_B_RIGHT;
    if (b)
        report_after(ui_report_input(&report, b));
}

static void page_header(UiCanvas *c, const char *title, const char *note)
{
    float top = st.hero;
    ui_text(c, UI_DISPLAY, 22, SIDE_W + 32, top + 40, TEXT, title);
    ui_text(c, UI_REGULAR, 12, LW - 32 - ui_text_width(c, UI_REGULAR, 12, note), top + 38, MUTED, note);
}

static void row_label(int r, int i, char *buf, int n)
{
    if (i >= 0)
        snprintf(buf, (size_t)n, "%s", rows[r].choices[i].label);
    else
        row_value(r, buf, n);
}

static void page_graphics(UiCanvas *c)
{
    float top = st.hero + 62, x0 = SIDE_W + 32;
    char note[160], why[NROWS][128], label[64], v[64];
    const char *notes[NROWS] = {0};
    int r, nnotes = 0;
    float ny, w;

    graphics_caps();
    page_header(c, "Picture and sound", "Saved as you change them");
    for (r = 0; r < NROWS; r++) {
        int col = r / ROWS_PER_COLUMN, row = r % ROWS_PER_COLUMN;
        float x = x0 + col * 360, y = top + row * 41;
        const char *dim;
        if (!known(rows[r].env))
            continue;
        dim = row_dimmed(r, why[r], sizeof why[r]);
        if (dim)
            notes[nnotes++] = dim;
        row_value(r, v, sizeof v);
        row_label(r, choice_index(rows[r].choices, rows[r].n, v), label, sizeof label);
        ui_text(c, UI_REGULAR, 13, x, y + 23, dim ? DIM : TEXT2, rows[r].title);
        field(c, ID_DROP + r, x + 120, y, 208, 36, label, dim != NULL, st.drop_row == r);
    }
    ny = top + ROWS_PER_COLUMN * 41 + 12;
    for (r = 0; r < nnotes; r++, ny += 18)
        ui_text(c, UI_REGULAR, 12, x0, ny, MUTED, notes[r]);
    if (st.hw.hz > 0)
        snprintf(note, sizeof note, "For this " LC_HERE ": %s, on a %dx%d %d Hz screen.",
                 st.hw.renderer[0] ? st.hw.renderer : "your graphics card", st.hw.screen_w, st.hw.screen_h,
                 st.hw.hz);
    else
        snprintf(note, sizeof note, "For this " LC_HERE ": %s.", st.hw.renderer[0] ? st.hw.renderer : "unknown");
    ui_text(c, UI_REGULAR, 12, x0, ny, MUTED,
            ui_fit_end(c, UI_REGULAR, 12, LW - x0 - 32, note, why[0], sizeof why[0]));
    w = button_w(c, "Use the settings for this " LC_HERE, 14, 44);
    button(c, ID_RECOMMEND, x0, LH - 22 - 46, w, 46, "Use the settings for this " LC_HERE, 1, 14);
    {
        const char *pl = lc_portable_on() ? "Use the user folder" : "Keep files with the game";
        float w2 = button_w(c, "Open the settings folder", 14, 44);
        button(c, ID_OPEN_FOLDER, x0 + w + 12, LH - 22 - 46, w2, 46, "Open the settings folder", 0, 14);
        button(c, ID_PORTABLE, x0 + w + 12 + w2 + 12, LH - 22 - 46, button_w(c, pl, 14, 44), 46, pl, 0, 14);
    }
}

static void tab(UiCanvas *c, int id, float x, float y, float w, const char *label, int sel)
{
    int hov = st.hover == id;
    ui_round_rect(c, x, y, w, 30, 8, sel ? SEL : hov ? CARD_HOVER : CARD);
    if (sel)
        ui_round_frame(c, x, y, w, 30, 8, 1, ACCENT);
    ui_center_text(c, sel ? UI_BOLD : UI_REGULAR, 13, x, y, w, 30, sel ? TEXT : TEXT2, label);
    hit(id, x, y, w, 30);
}

static void page_controls(UiCanvas *c)
{
    float top = st.hero + 18, x0 = SIDE_W + 32, colw = (LW - x0 - 32) / 4;
    const char *note = st.pad_tab ? "Every controller, in Xbox positions. Saved as you change them"
                                  : "Player 1. Click a key, then press the new one";
    int i;

    collect_binds();
    tab(c, ID_TAB_KEYS, x0, top, 110, "Keyboard", !st.pad_tab);
    tab(c, ID_TAB_PAD, x0 + 118, top, 110, "Controller", st.pad_tab);
    ui_text(c, UI_REGULAR, 12, LW - 32 - ui_text_width(c, UI_REGULAR, 12, note), top + 19, MUTED, note);
    top = st.hero + BIND_TOP;
    for (i = 0; i < st.nbinds; i++) {
        int col = i / 6, row = i % 6;
        float x = x0 + col * colw, y = top + row * 36;
        const char *v = saved(st.binds[i]->env), *label = v;
        char buf[64];
        if (st.pad_tab) {
            int k = choice_index(c_pad, N(c_pad), v);
            label = k >= 0 ? c_pad[k].label : v;
        } else if (st.capture == i) {
            label = "Press a key";
        }
        if (!*label)
            label = "(none)";
        ui_text(c, UI_REGULAR, 12, x, y + 19, TEXT2, control_label(st.binds[i]->key));
        snprintf(buf, sizeof buf, "%s", label);
        field(c, ID_BIND + i, x + BIND_LABEL_W, y, colw - BIND_LABEL_W - 8, 30, buf, 0,
              st.capture == i || st.drop_bind == i);
    }
    button(c, ID_RESET_BINDS, x0, LH - 22 - 46, button_w(c, "Back to the defaults", 14, 44), 46,
           "Back to the defaults", 0, 14);
}

/* ---- HD textures (docs/hd-textures.md) ---- */

static void card_help(int i);

static Choice hd_models[8];
static Choice hd_styles[8];
static TpBuildOpts hd_opts;
static TpProgress hd_pr;
static char hd_err[512];
static volatile int hd_fetch_cancel, hd_fetch_done, hd_fetch_ok;
/* One click makes the textures (LU issue #2): a build that needs the
 * upscaler gets it first, then starts. 1 + the card waiting on it, or 0. */
static int hd_then;
static volatile int hd_copy_done = 1, hd_copy_ok;
static char hd_copy_err[256];

/* The picks: the shipped ones built in, and the file they are edited in
 * (tr_choices_target). Players never see them; with --dev the model and
 * the review show, and in a checkout they edit the shipped file itself. */
static int launcher_dev;

static const char *notice_title, *notice_text;

void launcher_gui_set_notice(const char *title, const char *text)
{
    notice_title = title;
    notice_text = text;
}

/* An invite link opened while the window is up (macOS hands links to the
 * app as SDL_DROPFILE, with the link as the "file"): straight into its
 * room. Anything else dropped is left alone. */
static void invite_dropped(const char *what)
{
    char code[7];
    static char err[600];
    if (!gdl_invite_parse(what, code))
        return;
    printf("launcher: invite link: room %s\n", code);
    if (lc_invite_play(code, err, sizeof err) != 0) {
        modal_open("The invite didn't open the game", err, NULL, NULL);
        return;
    }
    st.launched = 1;
    st.quit = 1;
}

void launcher_gui_set_dev(int on)
{
    launcher_dev = on;
}

static const char *hd_choices_load(int *is_shipped)
{
    const char *path = tr_choices_target(launcher_dev, is_shipped);
    tr_choices_load(path, *is_shipped ? NULL : tr_shipped());
    return path;
}

static void hd_load_model(void)
{
    int sh;
    const char *m;

    snprintf(st.hd_model, sizeof st.hd_model, "%s", tp_models[0].name);
    st.hd_style = tp_style_index(saved("GDL_HD_STYLE"));
    if (st.typical)
        return;
    hd_choices_load(&sh);
    if ((m = tr_choice_get("*")) != NULL)
        snprintf(st.hd_model, sizeof st.hd_model, "%s", m);
}

static void hd_save_model(const char *model)
{
    int sh;
    const char *path = hd_choices_load(&sh);

    tr_choice_set("*", model);
    if (tr_choices_save(path) != 0)
        toast("The choices couldn't be saved.");
    snprintf(st.hd_model, sizeof st.hd_model, "%s", model);
}

static void hd_refresh(void)
{
    int i;

    st.hd_checked = st.t;
    for (i = 0; i < 2; i++) {
        st.hd_count[i] = st.hd_scale[i] = 0;
        st.hd_bytes[i] = 0;
        st.hd_built[i] = 0;
        if (!st.typical && tp_pack_info(lc_hd_pack(i), &st.hd_count[i], &st.hd_scale[i], &st.hd_bytes[i]) == 0)
            st.hd_built[i] = tp_pack_style(lc_hd_pack(i));
    }
    st.sd_drive[0] = 0;
    if (!st.typical)
        tp_find_sd_card(st.sd_drive, sizeof st.sd_drive);
}

static void hd_size(uint64_t b, char *out, size_t n)
{
    if (b >= 1024ull * 1024 * 1024)
        snprintf(out, n, "%.1f GB", b / (1024.0 * 1024 * 1024));
    else
        snprintf(out, n, "%.0f MB", b / (1024.0 * 1024));
}

static int SDLCALL hd_build_thread(void *u)
{
    (void)u;
    tp_build(&hd_opts, &hd_pr);
    return 0;
}

static int SDLCALL hd_fetch_thread(void *u)
{
    (void)u;
    hd_fetch_ok = tp_fetch_upscaler(lc_upscaler_dir(), &hd_fetch_cancel, hd_err, sizeof hd_err) == 0;
    hd_fetch_done = 1;
    return 0;
}

static int SDLCALL hd_copy_thread(void *u)
{
    char dst[64], dir[64];
    (void)u;
    snprintf(dir, sizeof dir, "%s/switch/gdl", st.sd_drive);
    tp_mkdirs(dir);
    snprintf(dst, sizeof dst, "%s/%s", dir, GDL_TEXPACK_FILE);
    hd_copy_ok = tp_copy_file(lc_hd_pack(1), dst) == 0;
    if (!hd_copy_ok)
        snprintf(hd_copy_err, sizeof hd_copy_err, "Copying to %s failed: is the card full or locked?", dst);
    hd_copy_done = 1;
    return 0;
}

static void hd_fetch_start(void)
{
    SDL_Thread *th;

    hd_fetch_done = hd_fetch_cancel = 0;
    hd_then = 0;
    th = SDL_CreateThread(hd_fetch_thread, "fetch", NULL);
    if (th) {
        SDL_DetachThread(th);
        st.hd_fetching = 1;
    }
}

static void hd_start(int nx)
{
    SDL_Thread *th;
    const char *out = lc_hd_pack(nx);
    char dir[1100];
    size_t n;
    static char choices[1100], disc[1100];
    int is_shipped;

    if (!lc_hd_disc()[0]) {
        card_help(0);
        return;
    }
    snprintf(dir, sizeof dir, "%s", out);
    n = strlen(dir);
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
        dir[--n] = 0;
    tp_mkdirs(dir);
    snprintf(choices, sizeof choices, "%s", tr_choices_target(launcher_dev, &is_shipped));
    memset(&hd_opts, 0, sizeof hd_opts);
    memset(&hd_pr, 0, sizeof hd_pr);
    snprintf(disc, sizeof disc, "%s", lc_hd_disc()); /* the thread's own copy */
    hd_opts.disc_dir = disc;
    hd_opts.out_path = out;
    hd_opts.work_dir = lc_hd_work_dir();
    hd_opts.upscaler_dir = lc_upscaler_dir();
    hd_opts.model = st.hd_model;
    hd_opts.choices = choices;
    hd_opts.choices_base = is_shipped ? NULL : tr_shipped();
    hd_opts.style = st.hd_style;
    hd_opts.scale = nx ? 2 : 4;
    /* The Switch's pack is cut from the PC's when there is one: seconds. */
    if (nx && st.hd_count[0] > 0 && st.hd_scale[0] == 4)
        hd_opts.from_pack = lc_hd_pack(0);
    else if (!tp_upscaler_exe(lc_upscaler_dir())[0]) {
        /* Get it first; hd_poll starts this build when it's in. */
        if (!st.hd_fetching)
            hd_fetch_start();
        hd_then = st.hd_fetching ? 1 + nx : 0;
        return;
    }
    th = SDL_CreateThread(hd_build_thread, "texpack", NULL);
    if (!th)
        return;
    SDL_DetachThread(th);
    st.hd_building = 1;
    st.hd_nx = nx;
}

static void hd_pick_model(int i)
{
    hd_save_model(hd_models[i].value);
}

static void hd_pick_style(int i)
{
    save("GDL_HD_STYLE", hd_styles[i].value);
    st.hd_style = tp_style_index(hd_styles[i].value);
}

static void hd_pick_use(int i)
{
    save("GDL_HD_TEXTURES", c_hd_use[i].value);
}

static void hd_open_dropdown(const Choice *ch, int n, int cur, void (*cb)(int), float x, float y, float w, float h)
{
    st.drop_ch = ch;
    st.drop_n = n;
    st.drop_cur = cur;
    st.drop_cb = cb;
    st.drop_x = x;
    st.drop_y = y;
    st.drop_w = w;
    st.drop_h = h;
}

/* Laid out once per frame; clicks look these up. */
static float hd_model_x, hd_model_y, hd_use_x, hd_use_y, hd_style_x, hd_style_y;

static void hd_click(int id)
{
    int i;
    char url[1200], dir[1100];
    size_t n;

    switch (id) {
    case ID_HD_MODEL:
        if (st.hd_building)
            break;
        for (i = 0; i < tp_nmodels && i < 8; i++) {
            hd_models[i].label = tp_models[i].label;
            hd_models[i].value = tp_models[i].name;
        }
        hd_open_dropdown(hd_models, tp_nmodels, choice_index(hd_models, tp_nmodels, st.hd_model), hd_pick_model,
                         hd_model_x, hd_model_y, 300, 36);
        break;
    case ID_HD_STYLE:
        if (st.hd_building)
            break;
        for (i = 0; i < tp_nstyles && i < 8; i++) {
            hd_styles[i].label = tp_styles[i].label;
            hd_styles[i].value = tp_styles[i].name;
        }
        hd_open_dropdown(hd_styles, tp_nstyles < 8 ? tp_nstyles : 8, st.hd_style, hd_pick_style, hd_style_x,
                         hd_style_y, 140, 32);
        break;
    case ID_HD_USE:
        if (st.hd_count[0] == 0)
            break;
        hd_open_dropdown(c_hd_use, N(c_hd_use), SDL_strcasecmp(saved("GDL_HD_TEXTURES"), "off") == 0 ? 1 : 0,
                         hd_pick_use, hd_use_x, hd_use_y, 120, 32);
        break;
    case ID_HD_FETCH:
        if (!st.hd_fetching)
            hd_fetch_start();
        break;
    case ID_HD_BUILD_PC: hd_start(0); break;
    case ID_HD_BUILD_NX: hd_start(1); break;
    case ID_HD_CANCEL:
        if (st.hd_fetching)
            hd_fetch_cancel = 1;
        else
            hd_pr.cancel = 1;
        break;
    case ID_HD_FOLDER:
        snprintf(dir, sizeof dir, "%s", lc_hd_pack(1));
        n = strlen(dir);
        while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
            dir[--n] = 0;
        /* switch-sd/, the folder that goes on the card's root */
        if (n > 0) dir[--n] = 0;
        while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
            dir[--n] = 0;
        if (n > 0) dir[--n] = 0;
        while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
            dir[--n] = 0;
        tp_mkdirs(dir);
        /* file:///C:/... on Windows; a POSIX path already starts with its /. */
    snprintf(url, sizeof url, dir[0] == '/' ? "file://%s" : "file:///%s", dir);
        if (SDL_OpenURL(url) != 0)
            modal_open("Something went wrong", "The folder couldn't be opened.", NULL, NULL);
        break;
    case ID_HD_COPY:
        if (hd_copy_done && st.sd_drive[0]) {
            SDL_Thread *th;
            hd_copy_done = 0;
            th = SDL_CreateThread(hd_copy_thread, "copy", NULL);
            if (th)
                SDL_DetachThread(th);
            else
                hd_copy_done = 1;
        }
        break;
    default: break;
    }
}

/* Finished jobs: say how they went. */
static void hd_poll(void)
{
    static int copying;
    char msg[700], size[32];

    if (st.hd_building && hd_pr.finished) {
        st.hd_building = 0;
        hd_refresh();
        if (hd_pr.result == 0) {
            hd_size(hd_pr.bytes, size, sizeof size);
            if (st.hd_nx)
                snprintf(msg, sizeof msg,
                         "%d textures at 2x, %s. Copy the switch folder inside switch-sd to the root of the "
                         "SD card (Open the folder shows it)%s. The game finds the pack there by itself.",
                         hd_pr.textures, size, st.sd_drive[0] ? ", or click Copy to the SD card" : "");
            else {
                /* The player asked for them: a pack made is a pack used. */
                if (SDL_strcasecmp(saved("GDL_HD_TEXTURES"), "off") == 0)
                    save("GDL_HD_TEXTURES", c_hd_use[0].value);
                snprintf(msg, sizeof msg, "%d textures at 4x, %s. The game uses them from its next start.",
                         hd_pr.textures, size);
            }
            modal_open(st.hd_nx ? "The Switch's pack is ready" : "HD textures are on", msg, NULL, NULL);
        } else if (hd_pr.result < 0) {
            modal_open("The build stopped", hd_pr.err, NULL, NULL);
        } else {
            toast("Stopped. Nothing was changed.");
        }
    }
    if (st.hd_fetching && hd_fetch_done) {
        int then = hd_then;
        st.hd_fetching = 0;
        hd_then = 0;
        if (hd_fetch_ok && then)
            hd_start(then - 1); /* the build the click asked for */
        else if (hd_fetch_ok)
            toast("The upscaler is ready.");
        else if (hd_fetch_cancel)
            toast("Stopped. Nothing was changed.");
        else
            modal_open("The download stopped", hd_err, NULL, NULL);
    }
    if (!hd_copy_done)
        copying = 1;
    else if (copying) {
        copying = 0;
        if (hd_copy_ok)
            toast("Copied to the SD card. Put it back in the Switch and start the game.");
        else
            modal_open("The copy stopped", hd_copy_err, NULL, NULL);
    }
    if (st.t - st.hd_checked > 3.0 && !st.hd_building)
        hd_refresh();
}

static void progress_bar(UiCanvas *c, float x, float y, float w, double f)
{
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    ui_round_rect(c, x, y, w, 8, 4, LINE);
    if (f > 0)
        ui_round_rect(c, x, y, (float)(w * f) < 8 ? 8 : (float)(w * f), 8, 4, ACCENT);
}

static void hd_card(UiCanvas *c, int nx, float x, float y, float w, float h)
{
    char line[200], size[32];
    int fetching = st.hd_fetching && hd_then == 1 + nx;
    int busy = (st.hd_building && st.hd_nx == nx) || fetching;
    int other = (st.hd_building && st.hd_nx != nx) || (st.hd_fetching && !fetching);
    float by = y + h - 16 - 40;

    ui_round_rect(c, x, y, w, h, 12, CARD);
    ui_round_frame(c, x, y, w, h, 12, 1, LINE);
    ui_text_tracked(c, UI_BOLD, 12, 2, x + 18, y + 28, EYEBROW, nx ? "NINTENDO SWITCH" : "THIS " LC_HERE_CAPS);
    if (st.hd_count[nx] > 0) {
        hd_size(st.hd_bytes[nx], size, sizeof size);
        snprintf(line, sizeof line, "%d textures at %dx, %s, %s", st.hd_count[nx], st.hd_scale[nx], size,
                 tp_styles[st.hd_built[nx] >= 0 && st.hd_built[nx] < tp_nstyles ? st.hd_built[nx] : 0].label);
        ui_circle(c, x + 22.5f, y + 47, 4.5f, GOOD);
        ui_text(c, UI_BOLD, 13, x + 34, y + 52, TEXT, line);
    } else {
        ui_circle(c, x + 22.5f, y + 47, 4.5f, DIM);
        ui_text(c, UI_BOLD, 13, x + 34, y + 52, TEXT2, "Not built yet");
    }
    if (nx)
        ui_text_wrap(c, UI_REGULAR, 12, x + 18, y + 76, w - 36, 17, MUTED,
                     "2x, to fit the Switch's memory; cut from this " LC_HERE "'s pack in seconds when there is one. "
                     "Then copy the switch folder inside switch-sd to the root of the SD card: the game "
                     "finds switch/gdl/hd-textures.gtp there by itself.");
    else
        ui_text_wrap(c, UI_REGULAR, 12, x + 18, y + 76, w - 36, 17, MUTED,
                     "4x, every texture on your disc, on your graphics card: about 15 minutes on a fast one. "
                     "The game picks the pack up at its next start.");
    if (!nx) {
        int off = SDL_strcasecmp(saved("GDL_HD_TEXTURES"), "off") == 0;
        int none = st.hd_count[0] == 0; /* nothing to turn on until a pack is built */
        hd_use_x = x + 120;
        hd_use_y = y + 148;
        ui_text(c, UI_REGULAR, 13, x + 18, y + 169, none ? DIM : TEXT2, "In the game");
        field(c, ID_HD_USE, hd_use_x, hd_use_y, 120, 32, none ? "No pack" : off ? "Off" : "On", none,
              st.drop_ch == c_hd_use);
    }
    if (!busy && !fetching) {
        /* A style picked since the pack was made: it applies once built again. The
         * Switch's pack is cut from this one, so that one comes first. */
        const char *want = tp_styles[st.hd_style].label;
        int pc_old = st.hd_count[0] > 0 && st.hd_built[0] != st.hd_style;
        line[0] = 0;
        if (nx && pc_old)
            snprintf(line, sizeof line, "%s: build this " LC_HERE "'s pack again first.", want);
        else if (st.hd_count[nx] > 0 && st.hd_built[nx] != st.hd_style)
            snprintf(line, sizeof line, "%s applies after you build again.", want);
        if (line[0])
            ui_text(c, UI_REGULAR, 12, x + 18, by - 12, ACCENT, line);
    }
    if (fetching) {
        /* The first step of a build: no size to show, so a bar that moves. */
        double f = st.t * 0.25 - (int)(st.t * 0.25);
        ui_text(c, UI_REGULAR, 12, x + 18, by + 10, TEXT2, "Getting the upscaler first (about 80 MB)");
        ui_round_rect(c, x + 18, by + 22, w - 36 - 96, 8, 4, LINE);
        ui_round_rect(c, x + 18 + (float)((w - 36 - 96 - 60) * (f < 0.5 ? f * 2 : 2 - f * 2)), by + 22, 60, 8, 4,
                      ACCENT);
        button(c, ID_HD_CANCEL, x + w - 18 - 84, by, 84, 40, "Stop", 0, 13);
    } else if (busy) {
        static const char *const stages[] = {"Reading the textures", "Upscaling", "Packing", "Done"};
        int total = hd_pr.total > 0 ? hd_pr.total : 1;
        snprintf(line, sizeof line, "%s: %d of %d", stages[hd_pr.stage & 3], hd_pr.done, hd_pr.total);
        if (hd_pr.stage == TP_READING)
            snprintf(line, sizeof line, "Reading the textures: %d", hd_pr.done);
        ui_text(c, UI_REGULAR, 12, x + 18, by + 10, TEXT2, line);
        progress_bar(c, x + 18, by + 22, w - 36 - 96, hd_pr.stage == TP_READING ? 0 : (double)hd_pr.done / total);
        button(c, ID_HD_CANCEL, x + w - 18 - 84, by, 84, 40, "Stop", 0, 13);
    } else if (nx) {
        float bw = button_w(c, "Build for the Switch", 13, 32);
        button(c, other ? ID_BLOCK : ID_HD_BUILD_NX, x + 18, by, bw, 40, "Build for the Switch", !other, 13);
        if (st.sd_drive[0] && st.hd_count[1] > 0) {
            snprintf(line, sizeof line, hd_copy_done ? "Copy to %s" : "Copying...", st.sd_drive);
            button(c, ID_HD_COPY, x + 18 + bw + 10, by, button_w(c, line, 13, 28), 40, line, 0, 13);
        } else {
            button(c, ID_HD_FOLDER, x + 18 + bw + 10, by, button_w(c, "Open the folder", 13, 28), 40,
                   "Open the folder", 0, 13);
        }
    } else {
        /* One button gets the upscaler when it's missing, then builds. */
        const char *label = st.hd_count[0] > 0 ? "Build again" : "Make HD textures";
        button(c, other ? ID_BLOCK : ID_HD_BUILD_PC, x + 18, by, button_w(c, label, 13, 32), 40, label, !other, 13);
    }
}

static void page_hd(UiCanvas *c)
{
    float top = st.hero + 14, x0 = SIDE_W + 32, cw = (LW - x0 - 32 - 14) / 2;
    const char *label = st.hd_model;
    int i, have = st.typical ? 0 : tp_upscaler_exe(lc_upscaler_dir())[0] != 0;

    if (!st.hd_model[0]) {
        hd_load_model();
        hd_refresh();
    }
    hd_poll();
    for (i = 0; i < tp_nmodels; i++)
        if (!strcmp(tp_models[i].name, st.hd_model))
            label = tp_models[i].label;
    if (launcher_dev) {
        ui_text(c, UI_REGULAR, 13, x0, top + 23, TEXT2, "Upscaler");
        hd_model_x = x0 + 74;
        hd_model_y = top;
        field(c, ID_HD_MODEL, hd_model_x, hd_model_y, 300, 36, label, st.hd_building, st.drop_cb == hd_pick_model);
    } else {
        /* Players get the port's picks, in the style they choose (tp_styles). */
        ui_text(c, UI_REGULAR, 13, x0, top + 21, TEXT2, "Style");
        hd_style_x = x0 + 44;
        hd_style_y = top;
        field(c, ID_HD_STYLE, hd_style_x, hd_style_y, 140, 32, tp_styles[st.hd_style].label, st.hd_building,
              st.drop_cb == hd_pick_style);
        ui_text(c, UI_REGULAR, 12, x0 + 198, top + 14, MUTED, "Detailed: more surface detail");
        ui_text(c, UI_REGULAR, 12, x0 + 198, top + 30, MUTED, "on heroes, monsters and items.");
    }
    if (st.hd_fetching && hd_then) {
        /* The card that asked for it shows the download. */
    } else if (st.hd_fetching) {
        ui_text(c, UI_REGULAR, 13, x0 + 392, top + 23, TEXT2, "Downloading the upscaler (about 80 MB)...");
    } else if (have) {
        ui_circle(c, x0 + 396.5f, top + 18, 4.5f, GOOD);
        ui_text(c, UI_REGULAR, 13, x0 + 408, top + 23, TEXT2, "Upscaler ready");
        if (launcher_dev)
            button(c, st.hd_building ? ID_BLOCK : ID_HD_REVIEW, LW - 32 - button_w(c, "Review textures", 13, 32), top,
                   button_w(c, "Review textures", 13, 32), 36, "Review textures", 0, 13);
    } else if (launcher_dev) {
        /* The review needs it before any build. */
        button(c, ID_HD_FETCH, x0 + 388, top, button_w(c, "Get the upscaler (80 MB)", 13, 32), 36,
               "Get the upscaler (80 MB)", 0, 13);
    } else {
        /* Players never fetch it by hand: the build does (LU issue #2). */
        ui_text(c, UI_REGULAR, 13, x0 + 392, top + 16, MUTED, "The first build also downloads");
        ui_text(c, UI_REGULAR, 13, x0 + 392, top + 33, MUTED, "the upscaler (about 80 MB).");
    }
    hd_card(c, 0, x0, top + 52, cw, LH - (top + 52) - 22);
    hd_card(c, 1, x0 + cw + 14, top + 52, cw, LH - (top + 52) - 22);
}

static void go(int page);

/* ---- Reviewing the HD textures (texpack_review.c, docs/hd-textures.md) ----
 * One disc folder at a time: each texture's result from every model side
 * by side at the pack's own 4x pixels, the folder's model, and a pick per
 * texture. Every pick is saved to hd-textures-choices.txt at once, which
 * the next build reads. */

#define RV_TILES 5 /* the models, then the game's own */
#define RV_THUMBS 10

static const char *rv_models[TR_MAX_CANDIDATES];
static const char *rv_briefs[TR_MAX_CANDIDATES];
static int rv_nmodels;
static volatile int rv_done, rv_cancel, rv_step, rv_steps, rv_thread_done, rv_thread_ok;
static char rv_err[512];
static char rv_disc[1100]; /* lc_hd_disc, read before a job's thread starts */
static int rv_job; /* 0 none, 1 reading the disc, 2 loading a folder */
static Choice rv_folder_choices[TR_MAX_CANDIDATES + 2];

static void rv_save(void)
{
    int sh;
    if (tr_choices_save(tr_choices_target(launcher_dev, &sh)) != 0)
        toast("The choices couldn't be saved: is the settings folder read-only?");
}

static void rv_find_models(void)
{
    int i;
    rv_nmodels = 0;
    for (i = 0; i < tp_nmodels && rv_nmodels < RV_TILES - 1; i++)
        if (st.typical || tp_has_model(lc_upscaler_dir(), tp_models[i].name)) {
            rv_models[rv_nmodels] = tp_models[i].name;
            rv_briefs[rv_nmodels] = tp_models[i].brief;
            rv_nmodels++;
        }
}

static int SDLCALL rv_index_thread(void *u)
{
    (void)u;
    rv_thread_ok = tr_index_build(rv_disc, lc_hd_work_dir(), &rv_done, &rv_cancel) == 0;
    rv_thread_done = 1;
    return 0;
}

static int SDLCALL rv_load_thread(void *u)
{
    int fi = (int)(intptr_t)u;
    rv_thread_ok = tr_folder_load(fi, rv_disc, lc_hd_work_dir(), lc_upscaler_dir(), rv_models, rv_nmodels,
                                  &rv_step, &rv_steps, &rv_cancel, rv_err, sizeof rv_err) == 0;
    rv_thread_done = 1;
    return 0;
}

static void rv_start(int job, int folder)
{
    SDL_Thread *th;

    if (rv_job || st.typical)
        return;
    rv_cancel = rv_thread_done = rv_thread_ok = 0;
    rv_done = rv_step = 0;
    rv_steps = 1;
    rv_err[0] = 0;
    snprintf(rv_disc, sizeof rv_disc, "%s", lc_hd_disc());
    rv_job = job;
    th = SDL_CreateThread(job == 1 ? rv_index_thread : rv_load_thread, "review", (void *)(intptr_t)folder);
    if (th)
        SDL_DetachThread(th);
    else
        rv_job = 0;
}

static void rv_open_folder(int fi)
{
    if (fi < 0 || fi >= tr_folder_count() || rv_job)
        return;
    st.rv_folder = fi;
    st.rv_tex = 0;
    st.rv_thumb0 = 0;
    st.rv_cx = st.rv_cy = -1;
    rv_start(2, fi);
}

/* The folder to start on: the first level, else the first folder. */
static int rv_first_folder(void)
{
    int i;
    for (i = 0; i < tr_folder_count(); i++)
        if (!strncmp(tr_folder_at(i)->dir, "LEVELS/", 7))
            return i;
    return 0;
}

static void rv_enter(void)
{
    int sh;

    rv_find_models();
    if (!st.typical)
        hd_choices_load(&sh);
    if (!tr_index_ready())
        rv_start(1, 0);
    else if (tr_loaded_folder() < 0)
        rv_open_folder(st.rv_folder >= 0 ? st.rv_folder : rv_first_folder());
}

static void rv_poll(void)
{
    if (!rv_job || !rv_thread_done)
        return;
    if (rv_job == 1) {
        rv_job = 0;
        if (rv_thread_ok)
            rv_open_folder(rv_first_folder());
        else if (!rv_cancel)
            modal_open("The disc couldn't be read", "No game textures were found. Check Game files on Play.", NULL,
                       NULL);
    } else {
        rv_job = 0;
        if (!rv_thread_ok && !rv_cancel)
            modal_open("The previews stopped", rv_err[0] ? rv_err : "Something went wrong.", NULL, NULL);
    }
}

/* What the folder's line would give a texture with no line of its own. */
static const char *rv_folder_model(const char *dir, int *from)
{
    return tr_choice_for(0, dir, from);
}

static const char *rv_folder_line(char *out, size_t n)
{
    const TrFolder *f = tr_folder_at(st.rv_folder);
    snprintf(out, n, "%s/", f ? f->dir : "");
    return out;
}

static void rv_pick(int tile)
{
    const TrTex *t = tr_tex_at(st.rv_tex);
    const TrFolder *f = tr_folder_at(st.rv_folder);
    const char *model, *folder_model;
    char key[24];
    int from;

    if (!t || !f || rv_job || tile < 0 || tile > rv_nmodels)
        return;
    model = tile < rv_nmodels ? rv_models[tile] : TR_ORIGINAL;
    snprintf(key, sizeof key, "%016llx", (unsigned long long)t->key);
    tr_choice_set(key, NULL);
    folder_model = rv_folder_model(f->dir, &from);
    tr_choice_set(key, strcmp(model, folder_model) ? model : NULL);
    rv_save();
}

static void rv_pick_folder(int i)
{
    char line[128];
    rv_folder_line(line, sizeof line);
    tr_choice_set(line, rv_folder_choices[i].value[0] ? rv_folder_choices[i].value : NULL);
    rv_save();
}

static void rv_next_tex(int d)
{
    int n = tr_tex_count();
    if (!n || rv_job)
        return;
    st.rv_tex = (st.rv_tex + d + n) % n;
    st.rv_cx = st.rv_cy = -1;
    if (st.rv_tex < st.rv_thumb0 || st.rv_tex >= st.rv_thumb0 + RV_THUMBS)
        st.rv_thumb0 = st.rv_tex / RV_THUMBS * RV_THUMBS;
}

static float rv_folder_x, rv_folder_y, rv_whole_x, rv_whole_y;
static float rv_over_x, rv_over_y, rv_over_s;

static void rv_click(int id)
{
    switch (id) {
    case ID_RV_BACK: go(PAGE_HD); break;
    case ID_RV_FOLDER:
        if (!rv_job && tr_folder_count()) {
            st.rv_picking = 1;
            st.rv_pick_page = 0;
        }
        break;
    case ID_RV_PREV: rv_open_folder(st.rv_folder - 1); break;
    case ID_RV_NEXT: rv_open_folder(st.rv_folder + 1); break;
    case ID_RV_CANCEL: rv_cancel = 1; break;
    case ID_RV_WHOLE: {
        int i, n = 0, from;
        const TrFolder *f = tr_folder_at(st.rv_folder);
        char line[128];
        const char *cur;
        if (!f || rv_job)
            break;
        rv_folder_line(line, sizeof line);
        cur = tr_choice_get(line);
        rv_folder_choices[n].label = "Same as the default";
        rv_folder_choices[n++].value = "";
        for (i = 0; i < rv_nmodels; i++) {
            rv_folder_choices[n].label = rv_briefs[i];
            rv_folder_choices[n++].value = rv_models[i];
        }
        rv_folder_choices[n].label = "The game's own (no HD)";
        rv_folder_choices[n++].value = TR_ORIGINAL;
        (void)from;
        hd_open_dropdown(rv_folder_choices, n, cur ? choice_index(rv_folder_choices, n, cur) : 0, rv_pick_folder,
                         rv_whole_x, rv_whole_y, 190, 34);
        break;
    }
    case ID_RV_THUMB_PREV:
        if (st.rv_thumb0 >= RV_THUMBS)
            st.rv_thumb0 -= RV_THUMBS;
        break;
    case ID_RV_THUMB_NEXT:
        if (st.rv_thumb0 + RV_THUMBS < tr_tex_count())
            st.rv_thumb0 += RV_THUMBS;
        break;
    case ID_RV_OVERVIEW: {
        const TrTex *t = tr_tex_at(st.rv_tex);
        if (t && rv_over_s > 0) {
            st.rv_cx = (st.mx - rv_over_x) / rv_over_s;
            st.rv_cy = (st.my - rv_over_y) / rv_over_s;
        }
        break;
    }
    case ID_RV_CLEAR: {
        const TrTex *t = tr_tex_at(st.rv_tex);
        char key[24];
        if (t) {
            snprintf(key, sizeof key, "%016llx", (unsigned long long)t->key);
            tr_choice_set(key, NULL);
            rv_save();
        }
        break;
    }
    default:
        if (id >= ID_RV_TILE && id < ID_RV_TILE + RV_TILES)
            rv_pick(id - ID_RV_TILE);
        else if (id >= ID_RV_THUMB && id < ID_RV_THUMB + RV_THUMBS) {
            int i = st.rv_thumb0 + id - ID_RV_THUMB;
            if (i < tr_tex_count()) {
                st.rv_tex = i;
                st.rv_cx = st.rv_cy = -1;
            }
        } else if (id >= ID_RV_GROUP && id < ID_RV_GROUP + 32) {
            st.rv_group = id - ID_RV_GROUP;
            st.rv_pick_page = 0;
        } else if (id >= ID_RV_PICK && id < ID_RV_PICK + 64) {
            int fi = st.rv_pick_first + id - ID_RV_PICK;
            st.rv_picking = 0;
            rv_open_folder(fi);
        } else if (id == ID_RV_PICK_PREV) {
            if (st.rv_pick_page > 0)
                st.rv_pick_page--;
        } else if (id == ID_RV_PICK_NEXT) {
            st.rv_pick_page++;
        } else if (id == ID_RV_PICK_CLOSE) {
            st.rv_picking = 0;
        }
        break;
    }
}

static int rv_key(SDL_Keycode k)
{
    if (st.rv_picking) {
        if (k == SDLK_ESCAPE) {
            st.rv_picking = 0;
            return 1;
        }
        return 0;
    }
    if (k == SDLK_LEFT) rv_next_tex(-1);
    else if (k == SDLK_RIGHT) rv_next_tex(1);
    else if (k == SDLK_PAGEUP) rv_open_folder(st.rv_folder - 1);
    else if (k == SDLK_PAGEDOWN) rv_open_folder(st.rv_folder + 1);
    else if (k >= SDLK_1 && k <= SDLK_1 + RV_TILES - 1) {
        int tile = (int)(k - SDLK_1);
        if (tile <= rv_nmodels)
            rv_pick(tile);
    } else if (k == SDLK_ESCAPE) go(PAGE_HD);
    else return 0;
    return 1;
}

/* The group a folder is in: its first path part. */
static void rv_group_of(const char *dir, char *out, size_t n)
{
    snprintf(out, n, "%.*s", (int)strcspn(dir, "/"), dir);
}

static void rv_picker(UiCanvas *c)
{
    char groups[32][32], g[32], label[128];
    int ng = 0, i, k, first = -1, shown = 0, per = 6 * 8, skip;
    float x0 = SIDE_W + 24, y0 = 56, w = LW - x0 - 24, h = LH - y0 - 16, gx, gy;

    for (i = 0; i < tr_folder_count(); i++) {
        rv_group_of(tr_folder_at(i)->dir, g, sizeof g);
        for (k = 0; k < ng && strcmp(groups[k], g); k++) {
        }
        if (k == ng && ng < 32)
            snprintf(groups[ng++], sizeof groups[0], "%s", g);
    }
    if (st.rv_group >= ng)
        st.rv_group = 0;
    hit(ID_BLOCK, 0, 0, LW, LH);
    ui_round_rect(c, x0, y0, w, h, 12, CARD);
    ui_round_frame(c, x0, y0, w, h, 12, 1, OUTLINE);
    ui_text(c, UI_DISPLAY, 18, x0 + 18, y0 + 30, TEXT, "Pick a folder");
    button(c, ID_RV_PICK_CLOSE, x0 + w - 18 - 80, y0 + 12, 80, 30, "Close", 0, 12);
    gx = x0 + 18;
    gy = y0 + 50;
    for (k = 0; k < ng; k++) {
        float tw = ui_text_width(c, UI_REGULAR, 12, groups[k]) + 18;
        if (gx + tw > x0 + w - 18) {
            /* A second row of groups, and a row less of folders. */
            gx = x0 + 18;
            gy += 36;
            per = 6 * 7;
        }
        tab(c, ID_RV_GROUP + k, gx, gy, tw, groups[k], k == st.rv_group);
        gx += tw + 6;
    }
    skip = st.rv_pick_page * per;
    st.rv_pick_first = -1;
    for (i = 0; i < tr_folder_count(); i++) {
        const TrFolder *f = tr_folder_at(i);
        int col, row, idx;
        float bx, by, bw = (w - 36 - 5 * 6) / 6;
        rv_group_of(f->dir, g, sizeof g);
        if (ng == 0 || strcmp(g, groups[st.rv_group]))
            continue;
        if (first < 0)
            first = i;
        idx = i - first;
        if (idx < skip || idx >= skip + per)
            continue;
        if (st.rv_pick_first < 0)
            st.rv_pick_first = i;
        col = shown % 6;
        row = shown / 6;
        bx = x0 + 18 + col * (bw + 6);
        by = gy + 42 + row * 40;
        snprintf(label, sizeof label, "%s (%d)", f->dir[strlen(g)] ? f->dir + strlen(g) + 1 : f->dir, f->count);
        {
            int id = ID_RV_PICK + (i - st.rv_pick_first);
            int sel = i == st.rv_folder, hov = st.hover == id;
            char buf[128];
            ui_round_rect(c, bx, by, bw, 34, 7, sel ? SEL : hov ? CARD_HOVER : BG);
            ui_round_frame(c, bx, by, bw, 34, 7, 1, sel ? ACCENT : OUTLINE);
            ui_center_text(c, UI_REGULAR, 12, bx, by, bw, 34, TEXT,
                           ui_fit_end(c, UI_REGULAR, 12, bw - 12, label, buf, sizeof buf));
            hit(id, bx, by, bw, 34);
        }
        shown++;
    }
    {
        int total = 0;
        for (i = 0; i < tr_folder_count(); i++) {
            rv_group_of(tr_folder_at(i)->dir, g, sizeof g);
            total += ng && !strcmp(g, groups[st.rv_group]);
        }
        if (total > per) {
            snprintf(label, sizeof label, "Page %d of %d", st.rv_pick_page + 1, (total + per - 1) / per);
            ui_text(c, UI_REGULAR, 12, x0 + 18, y0 + h - 22, MUTED, label);
            if (st.rv_pick_page > 0)
                button(c, ID_RV_PICK_PREV, x0 + w - 18 - 170, y0 + h - 44, 80, 32, "Previous", 0, 12);
            if (skip + per < total)
                button(c, ID_RV_PICK_NEXT, x0 + w - 18 - 80, y0 + h - 44, 80, 32, "Next", 0, 12);
        }
    }
}

static void page_review(UiCanvas *c)
{
    float x0 = SIDE_W + 24, top = 52, w = LW - x0 - 24;
    const TrFolder *f = tr_folder_at(st.rv_folder);
    const TrTex *t;
    char line[256], buf[256];
    int i, from, tiles;

    rv_poll();
    /* The bar: back, the folder and its neighbours, the folder's model. */
    button(c, ID_RV_BACK, x0, top, 64, 34, "Back", 0, 12);
    rv_folder_x = x0 + 74;
    rv_folder_y = top;
    snprintf(line, sizeof line, "%s (%d)", f ? f->dir : "No folder yet", f ? f->count : 0);
    field(c, ID_RV_FOLDER, rv_folder_x, top, 220, 34, f ? line : "No folder yet", rv_job != 0, st.rv_picking);
    button(c, ID_RV_PREV, rv_folder_x + 226, top, 34, 34, "<", 0, 13);
    button(c, ID_RV_NEXT, rv_folder_x + 264, top, 34, 34, ">", 0, 13);
    if (f) {
        const char *fm;
        char fl[128];
        rv_folder_line(fl, sizeof fl);
        fm = tr_choice_get(fl);
        rv_whole_x = x0 + w - 190;
        rv_whole_y = top;
        ui_text(c, UI_REGULAR, 12, rv_whole_x - 88, top + 22, TEXT2, "Whole folder");
        snprintf(line, sizeof line, "%s", "Same as the default");
        if (fm) {
            snprintf(line, sizeof line, "%s", !strcmp(fm, TR_ORIGINAL) ? "The game's own (no HD)" : fm);
            for (i = 0; i < rv_nmodels; i++)
                if (!strcmp(fm, rv_models[i]))
                    snprintf(line, sizeof line, "%s", rv_briefs[i]);
        }
        field(c, ID_RV_WHOLE, rv_whole_x, top, 190, 34, line, rv_job != 0, st.drop_cb == rv_pick_folder);
    }
    top += 48;
    if (rv_job) {
        float by = top + 120;
        if (rv_job == 1)
            snprintf(line, sizeof line, "Reading the disc's textures: %d (once; about a minute)", rv_done);
        else
            snprintf(line, sizeof line, "Upscaling %s with each model: step %d of %d", f ? f->dir : "",
                     rv_step, rv_steps);
        ui_center_text(c, UI_REGULAR, 14, x0, by - 40, w, 30, TEXT2, line);
        progress_bar(c, x0 + w / 2 - 160, by, 320,
                     rv_job == 1 ? (rv_done / 22068.0) : (double)(rv_step - 1) / (rv_steps > 0 ? rv_steps : 1));
        button(c, ID_RV_CANCEL, x0 + w / 2 - 40, by + 26, 80, 34, "Stop", 0, 12);
        return;
    }
    if (!rv_nmodels) {
        ui_text_wrap(c, UI_REGULAR, 14, x0, top + 40, w, 21, TEXT2,
                     "The review needs the upscaler. Go back and click Get the upscaler first.");
        return;
    }
    t = tr_tex_at(st.rv_tex);
    if (!t) {
        ui_text_wrap(c, UI_REGULAR, 14, x0, top + 40, w, 21, TEXT2,
                     st.typical ? "Pick a folder of the disc to compare its textures from each model."
                                : "This folder has no textures of its own.");
        if (st.rv_picking)
            rv_picker(c);
        return;
    }
    /* The candidates, at the pack's own pixels: one image pixel per screen
     * pixel. rv_cx, rv_cy pick the middle, in the game texture's pixels. */
    {
        const char *chosen = tr_choice_for(t->key, f->dir, &from);
        float tw = (w - (RV_TILES - 1) * 10) / RV_TILES, side = tw;
        float cs = side * c->scale / 4.0f; /* source pixels across a tile */
        float cx = st.rv_cx < 0 ? t->w / 2.0f : st.rv_cx, cy = st.rv_cy < 0 ? t->h / 2.0f : st.rv_cy;
        float sx, sy;
        if (cs > t->w)
            cs = (float)t->w;
        if (cs > t->h)
            cs = (float)t->h;
        sx = cx - cs / 2;
        sy = cy - cs / 2;
        if (sx < 0) sx = 0;
        if (sy < 0) sy = 0;
        if (sx + cs > t->w) sx = t->w - cs;
        if (sy + cs > t->h) sy = t->h - cs;
        tiles = rv_nmodels + 1;
        for (i = 0; i < tiles; i++) {
            float x = x0 + i * (tw + 10), y = top + 20;
            const char *model = i < rv_nmodels ? rv_models[i] : TR_ORIGINAL;
            int sel = !strcmp(chosen, model), hov = st.hover == ID_RV_TILE + i;
            snprintf(line, sizeof line, "%d  %s", i + 1, i < rv_nmodels ? rv_briefs[i] : "Game's own");
            ui_text(c, sel ? UI_BOLD : UI_REGULAR, 12, x, top + 12, sel ? ACCENT : TEXT2, line);
            if (i < rv_nmodels) {
                const unsigned char *px = tr_preview(st.rv_tex, model, lc_hd_work_dir());
                if (px)
                    ui_image(c, px, t->w * 4, t->h * 4, sx * 4, sy * 4, cs * 4, cs * 4, x, y, side, side);
                else
                    ui_center_text(c, UI_REGULAR, 12, x, y, side, side, MUTED, "No preview");
            } else {
                ui_image(c, t->orig, t->w, t->h, sx, sy, cs, cs, x, y, side, side);
            }
            ui_round_frame(c, x - 2, y - 2, side + 4, side + 4, 6, sel ? 2.5f : 1, sel ? ACCENT : hov ? OUTLINE_HOVER : LINE);
            if (sel) {
                const char *tag = from == 1 ? "PICKED" : from == 2 ? "FOLDER" : "DEFAULT";
                float gw = ui_text_width_tracked(c, UI_BOLD, 10, 0.5f, tag) + 14;
                ui_round_rect(c, x + side - gw - 4, y + 4, gw, 18, 9, ACCENT);
                ui_text_tracked(c, UI_BOLD, 10, 0.5f, x + side - gw + 3, y + 17, ON_ACCENT, tag);
            }
            hit(ID_RV_TILE + i, x - 2, y - 2, side + 4, side + 4);
        }
        /* The whole texture, with the part shown above; click to move it. */
        {
            float oy = top + 20 + side + 18, osz = 124;
            float s = osz / (float)(t->w > t->h ? t->w : t->h);
            float ow = t->w * s, oh = t->h * s;
            rv_over_x = x0;
            rv_over_y = oy;
            rv_over_s = s;
            ui_image(c, t->orig, t->w, t->h, 0, 0, (float)t->w, (float)t->h, x0, oy, ow, oh);
            ui_round_frame(c, x0 + sx * s - 1, oy + sy * s - 1, cs * s + 2, cs * s + 2, 2, 1.5f, ACCENT);
            hit(ID_RV_OVERVIEW, x0, oy, ow, oh);
            snprintf(line, sizeof line, "Texture %d of %d, %dx%d%s", st.rv_tex + 1, tr_tex_count(), t->w, t->h,
                     t->opaque ? "" : ", see-through");
            ui_text(c, UI_BOLD, 13, x0 + 140, oy + 14, TEXT, line);
            snprintf(line, sizeof line, "Key %016llx. Goes through: %s (%s).", (unsigned long long)t->key,
                     !strcmp(chosen, TR_ORIGINAL) ? "the game's own" : chosen,
                     from == 1 ? "picked for this texture" : from == 2 ? "the folder's choice" : "the default");
            ui_text(c, UI_REGULAR, 12, x0 + 140, oy + 34, MUTED,
                    ui_fit_end(c, UI_REGULAR, 12, w - 140 - (from == 1 ? 152 : 0), line, buf, sizeof buf));
            ui_text_wrap(c, UI_REGULAR, 12, x0 + 140, oy + 56, w - 140 - 150, 17, MUTED,
                         "Click a picture or press 1 to 5 to use it for this texture. Left and right for the next "
                         "texture, Page Up and Down for the next folder. Click the small picture to look at "
                         "another part. Every pick is saved at once; the next build uses them.");
            if (from == 1)
                button(c, ID_RV_CLEAR, x0 + w - 140, oy, 140, 32, "Use the folder's", 0, 12);
        }
    }
    /* The folder's textures, a page at a time. */
    {
        float ty = LH - 16 - 66, th = 56, tx = x0 + 34, step = (w - 68) / RV_THUMBS;
        if (st.rv_thumb0 > 0)
            button(c, ID_RV_THUMB_PREV, x0, ty + 12, 28, 34, "<", 0, 12);
        if (st.rv_thumb0 + RV_THUMBS < tr_tex_count())
            button(c, ID_RV_THUMB_NEXT, x0 + w - 28, ty + 12, 28, 34, ">", 0, 12);
        for (i = 0; i < RV_THUMBS && st.rv_thumb0 + i < tr_tex_count(); i++) {
            const TrTex *u = tr_tex_at(st.rv_thumb0 + i);
            float x = tx + i * step + (step - th) / 2;
            int sel = st.rv_thumb0 + i == st.rv_tex, ufrom;
            float s = th / (float)(u->w > u->h ? u->w : u->h);
            tr_choice_for(u->key, f->dir, &ufrom);
            ui_image(c, u->orig, u->w, u->h, 0, 0, (float)u->w, (float)u->h, x + (th - u->w * s) / 2,
                     ty + (th - u->h * s) / 2, u->w * s, u->h * s);
            ui_round_frame(c, x - 3, ty - 3, th + 6, th + 6, 5, sel ? 2 : 1, sel ? ACCENT : LINE);
            if (ufrom == 1)
                ui_circle(c, x + th - 2, ty + 2, 4, ACCENT);
            hit(ID_RV_THUMB + i, x - 3, ty - 3, th + 6, th + 6);
        }
    }
    if (st.rv_picking)
        rv_picker(c);
}

static void dropdown(UiCanvas *c)
{
    const Choice *ch;
    int n, cur, rec = -1, i, cols, per, maxrows;
    float rowh = 32, w = 0, h, x, y, colw;
    char v[64];

    if (st.drop_row >= 0) {
        ch = rows[st.drop_row].choices;
        n = rows[st.drop_row].n;
        row_value(st.drop_row, v, sizeof v);
        rec = row_recommended(st.drop_row);
    } else if (st.drop_bind >= 0) {
        ch = c_pad;
        n = N(c_pad);
        snprintf(v, sizeof v, "%s", saved(st.binds[st.drop_bind]->env));
    } else if (st.drop_ch) {
        ch = st.drop_ch;
        n = st.drop_n;
        snprintf(v, sizeof v, "%s", st.drop_cur >= 0 && st.drop_cur < n ? ch[st.drop_cur].value : "");
    } else {
        return;
    }
    cur = choice_index(ch, n, v);
    hit(ID_BLOCK, 0, 0, LW, LH);
    for (i = 0; i < n; i++) {
        float tw = ui_text_width(c, UI_BOLD, 13, ch[i].label) + 56;
        if (i == rec)
            tw += ui_text_width_tracked(c, UI_BOLD, 11, 0.4f, "FOR THIS " LC_HERE_CAPS) + 26;
        if (tw > w)
            w = tw;
    }
    if (w < st.drop_w)
        w = st.drop_w;
    maxrows = 9;
    cols = (n + maxrows - 1) / maxrows;
    per = (n + cols - 1) / cols;
    colw = w;
    w = colw * cols;
    h = per * rowh + 8;
    x = st.drop_x;
    y = st.drop_y + st.drop_h + 4;
    if (y + h > LH - 8)
        y = st.drop_y - h - 4;
    if (y < CAPTION_H)
        y = CAPTION_H;
    if (x + w > LW - 8)
        x = LW - 8 - w;
    ui_round_rect(c, x - 1, y - 1, w + 2, h + 4, 10, UI_RGBA(0, 0, 0, 90));
    ui_round_rect(c, x, y, w, h, 9, CARD);
    ui_round_frame(c, x, y, w, h, 9, 1, OUTLINE);
    for (i = 0; i < n; i++) {
        float ix = x + 4 + (i / per) * colw, iy = y + 4 + (i % per) * rowh, iw = colw - 8;
        int hov = st.hover == ID_OPTION + i;
        if (hov)
            ui_round_rect(c, ix, iy, iw, rowh, 6, SEL);
        if (i == cur) {
            float p[] = {ix + 12, iy + 16, ix + 16, iy + 20, ix + 23, iy + 12};
            ui_polyline(c, p, 3, 1.8f, ACCENT);
        }
        ui_text(c, i == cur ? UI_BOLD : UI_REGULAR, 13, ix + 34, iy + 21, TEXT, ch[i].label);
        if (i == rec) {
            float tw = ui_text_width_tracked(c, UI_BOLD, 11, 0.4f, "FOR THIS " LC_HERE_CAPS);
            float px = ix + iw - tw - 22;
            ui_round_rect(c, px, iy + 7, tw + 16, 18, 9, ui_alpha(ACCENT, 40.0f / 255));
            ui_text_tracked(c, UI_BOLD, 11, 0.4f, px + 8, iy + 20, ACCENT, "FOR THIS " LC_HERE_CAPS);
        }
        hit(ID_OPTION + i, ix, iy, iw, rowh);
    }
}

/* The update's dialog: its text, then the release's notes in a panel
 * that scrolls when they are long. */
static void modal_with_notes(UiCanvas *c)
{
    static const UiNotesStyle ns = {14, 21, TEXT2, TEXT, ACCENT, LINE, BG};
    float w = 600, pad = 28, inner = w - 2 * pad, h, x, y, bw, th, nh, ny;
    float lines = 1 + floorf(ui_text_width(c, UI_REGULAR, 14, st.modal_text) / (inner - 24));

    th = lines * 21;
    nh = ui_notes_height(c, &ns, st.modal_notes, inner - 32) + 24;
    if (nh > 280)
        nh = 280;
    h = pad + 46 + th + 34 + nh + 24 + 44 + pad;
    x = SIDE_W + (LW - SIDE_W - w) / 2;
    y = (LH - h) / 2;
    ui_rect(c, 0, 0, LW, LH, UI_RGBA(6, 7, 12, 170));
    hit(ID_BLOCK, 0, 0, LW, LH);
    ui_round_rect(c, x, y, w, h, 14, CARD);
    ui_round_frame(c, x, y, w, h, 14, 1, OUTLINE);
    ui_text(c, UI_DISPLAY, 22, x + pad, y + pad + 22, TEXT, st.modal_title);
    ui_text_wrap(c, UI_REGULAR, 14, x + pad, y + pad + 46 + 14, inner, 21, TEXT2, st.modal_text);
    ny = y + pad + 46 + th + 34;
    ui_text_tracked(c, UI_BOLD, 11, 1.6f, x + pad, ny - 10, ACCENT, st.modal_notes_head);
    ui_round_rect(c, x + pad, ny, inner, nh, 10, BG);
    ui_round_frame(c, x + pad, ny, inner, nh, 10, 1, LINE);
    st.modal_scroll_max = ui_notes_draw(c, &ns, st.modal_notes, x + pad + 16, ny + 10, inner - 26, nh - 20,
                                        st.modal_scroll);
    if (st.modal_scroll > st.modal_scroll_max)
        st.modal_scroll = st.modal_scroll_max;
    bw = button_w(c, st.modal_yes, 14, 56);
    button(c, ID_MODAL_YES, x + w - pad - bw, y + h - pad - 44, bw, 44, st.modal_yes, 1, 14);
    button(c, ID_MODAL_NO, x + w - pad - bw - 12 - 100, y + h - pad - 44, 100, 44, "Not now", 0, 14);
    if (st.modal_alt[0])
        button(c, ID_MODAL_ALT, x + pad, y + h - pad - 44, button_w(c, st.modal_alt, 14, 40), 44, st.modal_alt, 0,
               14);
}

/* The wheel or a key moves the notes by dy. */
static void modal_scroll(float dy)
{
    st.modal_scroll += dy;
    if (st.modal_scroll > st.modal_scroll_max)
        st.modal_scroll = st.modal_scroll_max;
    if (st.modal_scroll < 0)
        st.modal_scroll = 0;
}

static void modal(UiCanvas *c)
{
    float w = 440, pad = 28, inner = w - 2 * pad, h, x, y, bw;
    float lines;
    const char *p;

    if (!st.modal)
        return;
    if (st.modal_notes) {
        modal_with_notes(c);
        return;
    }
    lines = 1 + floorf(ui_text_width(c, UI_REGULAR, 14, st.modal_text) / (inner - 24));
    for (p = st.modal_text; *p; p++)
        lines += *p == '\n';
    h = pad + 30 + 14 + lines * 21 + 24 + 44 + pad;
    x = SIDE_W + (LW - SIDE_W - w) / 2;
    y = (LH - h) / 2;
    ui_rect(c, 0, 0, LW, LH, UI_RGBA(6, 7, 12, 170));
    hit(ID_BLOCK, 0, 0, LW, LH);
    ui_round_rect(c, x, y, w, h, 14, CARD);
    ui_round_frame(c, x, y, w, h, 14, 1, OUTLINE);
    ui_text(c, UI_DISPLAY, 20, x + pad, y + pad + 22, TEXT, st.modal_title);
    ui_text_wrap(c, UI_REGULAR, 14, x + pad, y + pad + 30 + 14 + 14, inner, 21, TEXT2, st.modal_text);
    if (st.modal_yes[0]) {
        bw = button_w(c, st.modal_yes, 14, 56);
        button(c, ID_MODAL_YES, x + w - pad - bw, y + h - pad - 44, bw, 44, st.modal_yes, 1, 14);
        button(c, ID_MODAL_NO, x + w - pad - bw - 12 - 100, y + h - pad - 44, 100, 44, "Cancel", 0, 14);
    } else {
        bw = button_w(c, "OK", 14, 56);
        button(c, ID_MODAL_NO, x + w - pad - bw, y + h - pad - 44, bw, 44, "OK", 1, 14);
    }
}

#ifdef __APPLE__
/* A Mac's window controls (docs/macos.md): close, minimise and zoom as the
 * three lights at the top left, their glyphs shown while the pointer is
 * over any of them, as the system's own title bar does. */
#define MAC_LIGHTS_W 72.0f
static void caption_buttons(UiCanvas *c)
{
    static const int ids[3] = {ID_CLOSE, ID_MIN, ID_MAX};
    static const uint32_t fill[3] = {UI_RGB(255, 95, 87), UI_RGB(254, 188, 46), UI_RGB(40, 200, 64)};
    static const uint32_t edge[3] = {UI_RGB(224, 68, 62), UI_RGB(222, 161, 35), UI_RGB(29, 173, 43)};
    int over = st.hover == ID_CLOSE || st.hover == ID_MIN || st.hover == ID_MAX, i;

    for (i = 0; i < 3; i++) {
        float cx = 20 + 20 * i, cy = 14;
        ui_circle(c, cx, cy, 6.5f, edge[i]);
        ui_circle(c, cx, cy, 5.8f, fill[i]);
        if (over) {
            uint32_t g = UI_RGBA(0, 0, 0, 150);
            if (i == 0) {
                float p[] = {cx - 2.6f, cy - 2.6f, cx + 2.6f, cy + 2.6f};
                float q[] = {cx + 2.6f, cy - 2.6f, cx - 2.6f, cy + 2.6f};
                ui_polyline(c, p, 2, 1.2f, g);
                ui_polyline(c, q, 2, 1.2f, g);
            } else {
                float p[] = {cx - 3.2f, cy, cx + 3.2f, cy};
                ui_polyline(c, p, 2, 1.2f, g);
                if (i == 2) {
                    float q[] = {cx, cy - 3.2f, cx, cy + 3.2f};
                    ui_polyline(c, q, 2, 1.2f, g);
                }
            }
        }
        hit(ids[i], cx - 10, 4, 20, 20);
    }
}
#else
static void caption_buttons(UiCanvas *c)
{
    float x = LW - 3 * 46;
    int i;

    ui_round_rect(c, x - 6, -12, 3 * 46 + 18, CAPTION_H + 12, 12, UI_RGBA(10, 11, 18, 120));
    for (i = 0; i < 3; i++) {
        int id = ID_MIN + i;
        float bx = x + 46 * i, cx = bx + 18, cy = 12;
        if (st.hover == id)
            ui_rect(c, bx, 0, 46, CAPTION_H, id == ID_CLOSE ? UI_RGB(196, 64, 56) : UI_RGBA(255, 255, 255, 28));
        if (i == 0) {
            float p[] = {cx, cy + 5, cx + 10, cy + 5};
            ui_polyline(c, p, 2, 1.3f, TEXT);
        } else if (i == 1) {
            float p[] = {cx, cy, cx + 10, cy, cx + 10, cy + 10, cx, cy + 10, cx, cy};
            if (st.maximised) {
                float q[] = {cx + 2, cy - 2, cx + 12, cy - 2, cx + 12, cy + 8};
                ui_polyline(c, q, 3, 1.3f, TEXT);
            }
            ui_polyline(c, p, 5, 1.3f, TEXT);
        } else {
            float p[] = {cx, cy, cx + 10, cy + 10};
            float q[] = {cx + 10, cy, cx, cy + 10};
            ui_polyline(c, p, 2, 1.3f, TEXT);
            ui_polyline(c, q, 2, 1.3f, TEXT);
        }
        hit(id, bx, 0, 46, CAPTION_H);
    }
}
#endif

static void draw(UiCanvas *c)
{
    nhits = 0;
    ui_clear(c, BG);
    sidebar(c);
    ui_scene_draw(c, SIDE_W, 0, LW - SIDE_W, st.hero, st.t);
    hero_title(c);
    /* A build, or the download before one, goes on from any page. */
    if (st.page != PAGE_HD && (st.hd_building || st.hd_fetching))
        hd_poll();
    if (st.page == PAGE_HOME)
        page_home(c);
    else if (st.page == PAGE_GRAPHICS)
        page_graphics(c);
    else if (st.page == PAGE_HD)
        page_hd(c);
    else if (st.page == PAGE_REVIEW)
        page_review(c);
    else
        page_controls(c);
    if (st.toast[0] && st.t < st.toast_until) {
        float tw = ui_text_width(c, UI_REGULAR, 13, st.toast) + 40, cx = SIDE_W + (LW - SIDE_W) / 2;
        ui_round_rect(c, cx - tw / 2, LH - 64 - 36, tw, 36, 10, SEL);
        ui_round_frame(c, cx - tw / 2, LH - 64 - 36, tw, 36, 10, 1, OUTLINE);
        ui_center_text(c, UI_REGULAR, 13, cx - tw / 2, LH - 64 - 36, tw, 36, TEXT, st.toast);
    }
    dropdown(c);
    modal(c);
    if (st.report_on)
        ui_report_draw(c, &report, LW, LH);
    else if (st.saves_on) {
        saves.t = st.t;
        ui_saves_draw(c, &saves, LW, LH);
    }
    caption_buttons(c);
    memcpy(last_hits, hits, sizeof(Hit) * (size_t)nhits);
    nlast_hits = nhits;
}

/* ---- input ---- */

static void go(int page)
{
    st.page = page;
    st.rv_picking = 0;
    if (page == PAGE_REVIEW)
        rv_enter();
    drop_close();
    st.capture = -1;
}

static void card_help(int i)
{
    static char text[1600];

    if (i == 0) {
        if (lc_disc_video_only()) {
            modal_open("That's the disc's video part", lc_disc_help(), NULL, NULL);
            return;
        }
        snprintf(text, sizeof text, "The game runs from your own disc. %s", lc_disc_help());
        modal_open("Game files", text, NULL, NULL);
    } else if (i == 1)
        modal_open("Game build",
#ifdef __APPLE__
                   "The game isn't in the app. Download Legacy Unbound again from the same release, or "
                   "build the game yourself (docs/macos.md).",
#else
                   "Download gdl.exe from the same release into the launcher's folder, or build the "
                   "game yourself (docs/build.md).",
#endif
                   NULL, NULL);
    else
        go(PAGE_GRAPHICS);
}

static void click(int id)
{
    if (id == ID_REPORT && !st.modal) {
        report_open();
        return;
    }
    if (id >= ID_SAVES_EXPORT && id <= ID_SAVES_RESTORE && !st.modal) {
        saves_open(id - ID_SAVES_EXPORT);
        return;
    }
    if (id == ID_SAVES_FOLDER && !st.modal) {
        saves_folder();
        return;
    }
    if (st.drop_row >= 0 || st.drop_bind >= 0 || st.drop_ch) {
        if (id >= ID_OPTION && id < ID_BIND) {
            int i = id - ID_OPTION;
            if (st.drop_row >= 0)
                row_set(st.drop_row, i);
            else if (st.drop_bind >= 0)
                save(st.binds[st.drop_bind]->env, c_pad[i].value);
            else if (st.drop_cb)
                st.drop_cb(i);
        }
        drop_close();
        return;
    }
    if (st.modal) {
        if (id == ID_MODAL_YES) {
            st.modal = 0;
            if (st.modal_cb)
                st.modal_cb();
        } else if (id == ID_MODAL_ALT) {
            void (*cb)(void) = st.modal_alt_cb;
            st.modal = 0;
            if (cb)
                cb();
        } else if (id == ID_MODAL_NO) {
            st.modal = 0;
        }
        return;
    }
    st.capture = -1;
    if (id >= ID_NAV && id < ID_NAV + NPAGES) {
        go(id - ID_NAV);
    } else if (id >= ID_DROP && id < ID_DROP + NROWS) {
        int r = id - ID_DROP;
        char why[128];
        if (row_dimmed(r, why, sizeof why))
            return;
        st.drop_row = r;
        st.drop_x = SIDE_W + 32 + (r / ROWS_PER_COLUMN) * 360 + 120;
        st.drop_y = st.hero + 62 + (r % ROWS_PER_COLUMN) * 41;
        st.drop_w = 208;
        st.drop_h = 36;
    } else if (id >= ID_BIND && id < ID_BIND + MAX_BINDS) {
        int i = id - ID_BIND;
        if (st.pad_tab) {
            float colw = (LW - SIDE_W - 64) / 4;
            st.drop_bind = i;
            st.drop_x = SIDE_W + 32 + (i / 6) * colw + BIND_LABEL_W;
            st.drop_y = st.hero + BIND_TOP + (i % 6) * 36;
            st.drop_w = colw - BIND_LABEL_W - 8;
            st.drop_h = 30;
        } else {
            st.capture = i;
        }
    } else if (id >= ID_CARD && id < ID_CARD + 3) {
        card_help(id - ID_CARD);
    } else {
        switch (id) {
        case ID_PLAY: play(); break;
        case ID_UPDATE: upd_ask(); break;
        case ID_TO_GRAPHICS: go(PAGE_GRAPHICS); break;
        case ID_RECOMMEND:
            apply_recommended();
            toast("Graphics are set for this " LC_HERE ".");
            break;
        case ID_OPEN_FOLDER: open_folder(); break;
        case ID_PORTABLE: portable_ask(); break;
        case ID_TAB_KEYS: st.pad_tab = 0; break;
        case ID_TAB_PAD: st.pad_tab = 1; break;
        case ID_RESET_BINDS:
            modal_open(st.pad_tab ? "Reset the controller?" : "Reset the keys?",
                       "Every binding on this tab goes back to the port's default.", "Reset", reset_binds);
            break;
        case ID_SIDE_TITLE: go(PAGE_HOME); break;
        case ID_HD_MODEL:
        case ID_HD_USE:
        case ID_HD_STYLE:
        case ID_HD_FETCH:
        case ID_HD_BUILD_PC:
        case ID_HD_BUILD_NX:
        case ID_HD_CANCEL:
        case ID_HD_FOLDER:
        case ID_HD_COPY: hd_click(id); break;
        case ID_HD_REVIEW: go(PAGE_REVIEW); break;
        default:
            if (st.page == PAGE_REVIEW)
                rv_click(id);
            break;
        }
    }
}

static int key(SDL_Keycode k)
{
    if (st.capture >= 0) {
        if (k != SDLK_ESCAPE) {
            const char *name = SDL_GetKeyName(k);
            if (name && *name)
                save(st.binds[st.capture]->env, name);
        }
        st.capture = -1;
        return 1;
    }
    if (st.page == PAGE_REVIEW && !st.modal && st.drop_row < 0 && st.drop_bind < 0 && !st.drop_ch && rv_key(k))
        return 1;
    if (st.modal && st.modal_notes && (k == SDLK_UP || k == SDLK_DOWN || k == SDLK_PAGEUP || k == SDLK_PAGEDOWN)) {
        modal_scroll((k == SDLK_UP || k == SDLK_PAGEUP ? -1.0f : 1.0f) * (k == SDLK_UP || k == SDLK_DOWN ? 42 : 200));
        return 1;
    }
    if (k == SDLK_ESCAPE) {
        if (st.drop_row >= 0 || st.drop_bind >= 0 || st.drop_ch)
            drop_close();
        else if (st.modal)
            st.modal = 0;
        else
            go(PAGE_HOME);
        return 1;
    }
    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
        if (st.modal)
            click(st.modal_yes[0] ? ID_MODAL_YES : ID_MODAL_NO);
        else if (st.page == PAGE_HOME && st.drop_row < 0 && !st.drop_ch)
            play();
        return 1;
    }
    return 0;
}

/* ---- the window ---- */

static SDL_Window *win;
static float fit = 1, off_x, off_y; /* layout to window coordinates */

static void to_layout(int wx, int wy, float *x, float *y)
{
    *x = (wx - off_x) / fit;
    *y = (wy - off_y) / fit;
}

static SDL_HitTestResult SDLCALL hit_test(SDL_Window *w, const SDL_Point *pt, void *u)
{
    int ww, wh, e = 6, id;
    float x, y;

    (void)u;
    SDL_GetWindowSize(w, &ww, &wh);
    if (!st.maximised) {
        int l = pt->x < e, r = pt->x >= ww - e, t = pt->y < e, b = pt->y >= wh - e;
        if (t && l) return SDL_HITTEST_RESIZE_TOPLEFT;
        if (t && r) return SDL_HITTEST_RESIZE_TOPRIGHT;
        if (b && l) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if (b && r) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (l) return SDL_HITTEST_RESIZE_LEFT;
        if (r) return SDL_HITTEST_RESIZE_RIGHT;
        if (b) return SDL_HITTEST_RESIZE_BOTTOM;
#ifdef __APPLE__
        if (t && pt->x > MAC_LIGHTS_W * fit) return SDL_HITTEST_RESIZE_TOP;
#else
        if (t && pt->x < ww - 3 * 46 * fit) return SDL_HITTEST_RESIZE_TOP;
#endif
    }
    to_layout(pt->x, pt->y, &x, &y);
    id = hit_at(x, y);
    if (y < CAPTION_H && (id == ID_NONE || id == ID_BLOCK))
        return SDL_HITTEST_DRAGGABLE;
    return SDL_HITTEST_NORMAL;
}

/* The window icon, the same as the .exe's (ui_icon.c). The pixels live as
 * long as the program. */
static SDL_Surface *make_icon(void)
{
    static unsigned char *rgba;

    if (!rgba && !(rgba = ui_icon_rgba(64)))
        return NULL;
    return SDL_CreateRGBSurfaceWithFormatFrom(rgba, 64, 64, 32, 64 * 4, SDL_PIXELFORMAT_ABGR8888);
}

static void state_init(int typical)
{
    memset(&st, 0, sizeof st);
    st.drop_row = st.drop_bind = st.capture = -1;
    st.hero = HERO_HOME;
    st.hover = st.pressed = ID_NONE;
    st.typical = typical;
    lc_hardware(&st.hw, !typical, typical);
    if (typical)
        graphics_caps();
    else
        graphics_caps_apply();
}

int launcher_gui_run(void)
{
    SDL_Renderer *ren;
    SDL_Texture *tex = NULL;
    uint32_t *px = NULL;
    int tw = 0, th = 0, first_run;
    uint64_t start = SDL_GetPerformanceCounter(), last = start;
    UiCanvas c;

    SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "launcher: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (ui_font_init() != 0) {
        fprintf(stderr, "launcher: built-in fonts didn't load\n");
        return 1;
    }
    /* No settings file yet: loading writes one with the game's defaults,
     * then the launcher picks for this PC, once. */
    gdl_config_load();
    first_run = gdl_config_is_new();
    state_init(0);
    /* A release launcher is the handler for invite links (lc_links.c). */
    lc_links_auto();
    if (notice_title)
        modal_open(notice_title, notice_text, NULL, NULL);
    if (first_run) {
        apply_recommended();
        toast("Graphics are set for this " LC_HERE ". Change them in Graphics.");
    }
#ifdef __APPLE__
    /* A quarantined app the Finder hasn't moved runs from a read-only copy
     * in a random folder (App Translocation): no disc beside it, and no
     * updates. GDL_FAKE_TRANSLOCATED shows the message for checking it. */
    if (strstr(lc_app_bundle(), "/AppTranslocation/") || getenv("GDL_FAKE_TRANSLOCATED"))
        modal_open("Move the app first",
                   "macOS is running Legacy Unbound from a temporary copy, where it can't see your disc or "
                   "update itself. Quit, drag Legacy Unbound.app into the folder that holds your disc folder "
                   "in the Finder, and open it from there.",
                   NULL, NULL);
#endif
    {
        /* A newer release, looked for once at start (release builds). */
        const char *off = lc_update_off();
        SDL_Thread *t = off ? NULL : SDL_CreateThread(upd_check_thread, "update-check", NULL);
        if (t)
            SDL_DetachThread(t);
        else if (off)
            printf("launcher: no update check: %s\n", off);
    }
    win = SDL_CreateWindow("Legacy Unbound", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, (int)LW,
                           (int)LH, SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE);
    if (!win) {
        fprintf(stderr, "launcher: no window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(win, (int)(LW * 0.6f), (int)(LH * 0.6f));
    SDL_SetWindowHitTest(win, hit_test, NULL);
    {
        SDL_Surface *ic = make_icon();
        if (ic) {
            SDL_SetWindowIcon(win, ic);
            SDL_FreeSurface(ic);
        }
    }
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren)
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) {
        fprintf(stderr, "launcher: no renderer: %s\n", SDL_GetError());
        return 1;
    }
    while (!st.quit) {
        SDL_Event ev;
        Uint32 flags = SDL_GetWindowFlags(win);
        int shown = !(flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
        int animating = fabsf(st.hero - hero_target()) > 0.0f;
        int got = shown ? SDL_WaitEventTimeout(&ev, animating ? 16 : 66) : SDL_WaitEvent(&ev);
        int ow, oh, ww, wh, dw, dh;
        uint64_t now;
        float target;

        st.maximised = (flags & SDL_WINDOW_MAXIMIZED) != 0;
        while (got) {
            float x, y;
            switch (ev.type) {
            case SDL_QUIT: st.quit = 1; break;
            case SDL_DROPFILE:
                if (ev.drop.file)
                    invite_dropped(ev.drop.file);
                SDL_free(ev.drop.file);
                break;
            case SDL_MOUSEMOTION:
                to_layout(ev.motion.x, ev.motion.y, &st.mx, &st.my);
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    to_layout(ev.button.x, ev.button.y, &x, &y);
                    st.pressed = hit_at(x, y);
                }
                break;
            case SDL_MOUSEWHEEL:
                if (st.modal && st.modal_notes)
                    modal_scroll(-ev.wheel.preciseY * 42);
                break;
            case SDL_TEXTINPUT:
                if (st.report_on && report.step == UI_REP_TYPE)
                    ui_report_type(&report, ev.text.text);
                break;
            case SDL_MOUSEBUTTONUP:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    int id;
                    to_layout(ev.button.x, ev.button.y, &x, &y);
                    id = hit_at(x, y);
                    if (st.report_on && id != ID_MIN && id != ID_MAX && id != ID_CLOSE) {
                        report_after(ui_report_click(&report, x, y));
                        st.pressed = ID_NONE;
                        break;
                    }
                    if (st.saves_on && id != ID_MIN && id != ID_MAX && id != ID_CLOSE) {
                        saves_after(ui_saves_click(&saves, x, y));
                        st.pressed = ID_NONE;
                        break;
                    }
                    if (id == ID_MIN)
                        SDL_MinimizeWindow(win);
                    else if (id == ID_MAX && st.pressed == ID_MAX)
                        st.maximised ? SDL_RestoreWindow(win) : SDL_MaximizeWindow(win);
                    else if (id == ID_CLOSE && st.pressed == ID_CLOSE)
                        st.quit = 1;
                    else if (id == st.pressed || st.drop_row >= 0 || st.drop_bind >= 0 || st.drop_ch)
                        click(id);
                    st.pressed = ID_NONE;
                }
                break;
            case SDL_KEYDOWN:
#ifdef __APPLE__
                /* The Mac's own keys for the window: Cmd+Q and Cmd+W quit,
                 * Cmd+M minimises. */
                if (ev.key.keysym.mod & KMOD_GUI) {
                    if (ev.key.keysym.sym == SDLK_q || ev.key.keysym.sym == SDLK_w)
                        st.quit = 1;
                    else if (ev.key.keysym.sym == SDLK_m)
                        SDL_MinimizeWindow(win);
                    break;
                }
#endif
                if (st.report_on)
                    report_key(&ev.key);
                else if (st.saves_on) {
                    if (!ev.key.repeat)
                        saves_key(ev.key.keysym.sym);
                } else if (!ev.key.repeat)
                    key(ev.key.keysym.sym);
                break;
            default: break;
            }
            got = SDL_PollEvent(&ev);
        }
        now = SDL_GetPerformanceCounter();
        st.t = (double)(now - start) / SDL_GetPerformanceFrequency();
        st.dt = (double)(now - last) / SDL_GetPerformanceFrequency();
        last = now;
        upd_poll();
        report_poll();
        saves_poll();
        target = hero_target();
        st.hero += (target - st.hero) * fminf(1.0f, (float)st.dt * 12.0f);
        if (fabsf(st.hero - target) < 0.5f)
            st.hero = target;
        if (!shown)
            continue;
        SDL_GetRendererOutputSize(ren, &ow, &oh);
        SDL_GetWindowSize(win, &ww, &wh);
        fit = fminf(ww / LW, wh / LH);
        off_x = (ww - LW * fit) / 2;
        off_y = (wh - LH * fit) / 2;
        {
            float pf = fminf(ow / LW, oh / LH);
            dw = (int)(LW * pf);
            dh = (int)(LH * pf);
            if (dw != tw || dh != th) {
                if (tex)
                    SDL_DestroyTexture(tex);
                free(px);
                tw = dw;
                th = dh;
                tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, tw, th);
                px = malloc((size_t)tw * th * 4);
                ui_font_flush();
            }
            ui_canvas_init(&c, px, tw, th, tw / LW);
            st.hover = hit_at(st.mx, st.my);
            draw(&c);
            SDL_UpdateTexture(tex, NULL, px, tw * 4);
            SDL_SetRenderDrawColor(ren, 18, 19, 28, 255);
            SDL_RenderClear(ren);
            {
                SDL_Rect dst = {(ow - tw) / 2, (oh - th) / 2, tw, th};
                SDL_RenderCopy(ren, tex, NULL, &dst);
            }
            SDL_RenderPresent(ren);
        }
    }
    if (st.report_on)
        report_end();
    if (st.saves_on)
        saves_end();
    if (tex)
        SDL_DestroyTexture(tex);
    free(px);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

/* ---- headless screenshots ---- */

const char *const launcher_gui_states[] = {"home",         "home-modal",       "home-update", "home-updating",
                                           "home-update-notify", "home-update-notes",
                                           "home-update-notes-notify", "home-caption",
                                           "graphics",
                                           "graphics-open", "controls",         "controls-capture",
                                           "controls-pad", "controls-pad-open", "hd", "hd-fetching", "hd-building", "hd-style-open",
                                           "hd-restyle", "review",
                                           "report-type", "report-confirm", "report-sent", "report-saved",
                                           "saves-menu", "saves-pick", "saves-confirm", "saves-done",
                                           "saves-code", "saves-entry", "saves-sync", "saves-pair", "saves-ask",
                                           NULL};

/* The update dialog's notes for screenshots: GDL_SHOT_NOTES (a Markdown
 * file, as a release's body) and GDL_SHOT_VERSION, else a short sample. */
static void shot_notes(void)
{
    static const char sample[] = "**Legacy Unbound 1.2.0**\n\n"
                                 "- **Online:** rooms keep their code when the host plays again.\n"
                                 "- Your saves carry over as they are.\n";
    const char *path = getenv("GDL_SHOT_NOTES"), *v = getenv("GDL_SHOT_VERSION");
    char *md = NULL;
    FILE *f = path && *path ? fopen(path, "rb") : NULL;

    if (f) {
        md = calloc(1, 65536);
        if (md && fread(md, 1, 65535, f) == 0)
            md[0] = 0;
        fclose(f);
    }
    gdl_release_notes(md ? md : sample, upd.rel.notes, sizeof upd.rel.notes);
    free(md);
    if (v && *v)
        snprintf(upd.version, sizeof upd.version, "%s", v);
}

int launcher_gui_screenshot(const char *state, const char *png, float scale, double seconds)
{
    int w = (int)(LW * scale), h = (int)(LH * scale), ok, i;
    uint32_t *px;
    unsigned char *rgb;
    UiCanvas c;

    if (ui_font_init() != 0)
        return -1;
    state_init(1);
    st.t = seconds;
    if (!strncmp(state, "graphics", 8))
        go(PAGE_GRAPHICS);
    else if (!strncmp(state, "controls", 8))
        go(PAGE_CONTROLS);
    else if (!strncmp(state, "hd", 2))
        go(PAGE_HD);
    else if (!strcmp(state, "review"))
        go(PAGE_REVIEW);
    else if (!strncmp(state, "report-", 7) || !strncmp(state, "saves-", 6))
        go(PAGE_HOME);
    else if (strcmp(state, "home") != 0 && strcmp(state, "home-modal") != 0 && strncmp(state, "home-updat", 10) != 0 &&
             strcmp(state, "home-caption") != 0)
        return -1;
    /* The update banner, as a release build shows it. */
    memset(&upd, 0, sizeof upd);
    if (!strncmp(state, "home-updat", 10)) {
        snprintf(upd.version, sizeof upd.version, "1.2.0");
        upd.state = strcmp(state, "home-updating") != 0 ? LU_AVAILABLE : LU_APPLYING;
        /* Screenshots show the mode they name, whatever the build's is. */
#ifdef _WIN32
        _putenv_s("GDL_UPDATE_MODE", strstr(state, "notify") ? "notify" : "apply");
#else
        setenv("GDL_UPDATE_MODE", strstr(state, "notify") ? "notify" : "apply", 1);
#endif
        upd.file = 2;
        upd.files = 3;
        upd.got = 3 << 20;
        upd.total = 8 << 20;
        if (strstr(state, "-notes") || getenv("GDL_SHOT_NOTES"))
            shot_notes();
    }
    st.hero = hero_target();
    px = malloc((size_t)w * h * 4);
    rgb = malloc((size_t)w * h * 3);
    if (!px || !rgb)
        return -1;
    ui_canvas_init(&c, px, w, h, scale);
    if (strstr(state, "-pad"))
        st.pad_tab = 1;
    /* One frame to lay out the hit list, then the state's clicks. */
    draw(&c);
    if (!strcmp(state, "home-modal"))
        card_help(0);
    else if (strstr(state, "-notes")) {
        const char *sc = getenv("GDL_SHOT_SCROLL");
        upd_ask();
        draw(&c); /* the notes' height, for the scroll's limit */
        if (sc && *sc)
            st.modal_scroll = (float)atof(sc);
    }
    else if (!strcmp(state, "graphics-open"))
        click(ID_DROP + ROW_SCALE);
    else if (!strcmp(state, "controls-capture"))
        click(ID_BIND + 2);
    else if (!strcmp(state, "controls-pad-open"))
        click(ID_BIND + 0);
    if (!strcmp(state, "graphics-open"))
        st.hover = ID_OPTION + 0;
    if (!strncmp(state, "report-", 7)) {
        /* The report's pages with a made-up report: nothing read or sent. */
        report_open();
        gdl_report_free(&report.rep);
        gdl_report_add(&report.rep, "report.txt", "Legacy Unbound problem report\n", 30);
        gdl_report_add(&report.rep, "last-run.log", "gdl: start\n", 11);
        gdl_report_add(&report.rep, "crash-20261128-210000.txt", "gdl: crash\n", 11);
        ui_report_set_text(&report, "The game closed when I opened the map in the second level.");
        report.t = seconds;
        if (!strcmp(state, "report-confirm")) {
            report.step = UI_REP_CONFIRM;
        } else if (!strcmp(state, "report-sent")) {
            report.step = UI_REP_SENT;
            report.github = 1;
            snprintf(report.code, sizeof report.code, "LU-7K3FQ-9M2XA");
            gdl_report_issue_url(report.url_qr, sizeof report.url_qr, report.code, report.rep.platform, "1.0.0",
                                 NULL, 0);
            report.qr_size = gdl_report_qr(report.url_qr, report.qr);
        } else if (!strcmp(state, "report-saved")) {
            report.step = UI_REP_SAVED;
            snprintf(report.err, sizeof report.err, "The report service isn't taking reports right now.");
            snprintf(report.saved, sizeof report.saved, "<settings>/legacy-unbound-report-20261128-210000.lur");
        }
    }
    if (!strncmp(state, "saves-", 6)) {
        /* The saves pages with made-up saves: nothing read or written. */
        saves.launcher = 1;
        ui_saves_open(&saves, "%APPDATA%/gdl-port/gdl", NULL, -1);
        st.saves_on = 1;
        if (!strcmp(state, "saves-pick"))
            ui_saves_sample(&saves, UI_SAVES_PICK);
        else if (!strcmp(state, "saves-confirm"))
            ui_saves_sample(&saves, UI_SAVES_CONFIRM);
        else if (!strcmp(state, "saves-done"))
            ui_saves_sample(&saves, UI_SAVES_DONE);
        else if (!strcmp(state, "saves-code"))
            ui_saves_sample(&saves, UI_SAVES_CODE);
        else if (!strcmp(state, "saves-entry"))
            ui_saves_sample(&saves, UI_SAVES_ENTRY);
        else if (!strcmp(state, "saves-sync"))
            ui_saves_sample(&saves, UI_SAVES_SYNCPAGE);
        else if (!strcmp(state, "saves-pair"))
            ui_saves_sample(&saves, UI_SAVES_PAIR);
        else if (!strcmp(state, "saves-ask"))
            ui_saves_sample(&saves, UI_SAVES_ASK);
    }
    /* The window controls with the pointer on close (the Mac's lights show
     * their glyphs, the PC's close button turns red). */
    if (!strcmp(state, "home-caption"))
        st.hover = ID_CLOSE;
    if (!strcmp(state, "hd-fetching")) {
        /* Make HD textures clicked with no upscaler yet: its download first. */
        st.hd_fetching = 1;
        hd_then = 1;
    }
    if (!strcmp(state, "hd-style-open"))
        click(ID_HD_STYLE);
    if (!strcmp(state, "hd-restyle")) {
        /* Both packs built as Classic, then Detailed picked. */
        for (i = 0; i < 2; i++) {
            st.hd_count[i] = 22068;
            st.hd_scale[i] = i ? 2 : 4;
            st.hd_bytes[i] = i ? 700ull << 20 : 2700ull << 20;
            st.hd_built[i] = 0;
        }
        st.hd_style = 1;
    }
    if (!strcmp(state, "hd-building")) {
        /* A build part way through, as the page shows it. */
        st.hd_building = 1;
        st.hd_nx = 0;
        hd_pr.stage = TP_UPSCALING;
        hd_pr.done = 8130;
        hd_pr.total = 22068;
    }
    draw(&c);
    for (i = 0; i < w * h; i++) {
        rgb[3 * i] = (unsigned char)(px[i] >> 16);
        rgb[3 * i + 1] = (unsigned char)(px[i] >> 8);
        rgb[3 * i + 2] = (unsigned char)px[i];
    }
    ok = stbi_write_png(png, w, h, 3, rgb, w * 3);
    free(px);
    free(rgb);
    if (st.report_on)
        report_end();
    if (st.saves_on)
        saves_end();
    return ok ? 0 : -1;
}

/* The review of one disc folder with this PC's real files (the index, the
 * previews, the choices), into a PNG: for checking the review headless. */
int launcher_gui_review_shot(const char *folder, const char *png, float scale, int tex)
{
    int w = (int)(LW * scale), h = (int)(LH * scale), ok, i, fi = -1;
    uint32_t *px;
    unsigned char *rgb;
    UiCanvas c;
    volatile int done = 0, cancel = 0, step = 0, steps = 0;
    char err[512];
    int sh;

    if (ui_font_init() != 0)
        return -1;
    state_init(1);
    st.typical = 0;
    launcher_dev = 1;
    rv_find_models();
    hd_choices_load(&sh);
    if (tr_index_build(lc_hd_disc(), lc_hd_work_dir(), &done, &cancel) != 0) {
        fprintf(stderr, "launcher: no textures in %s\n", lc_hd_disc());
        return -1;
    }
    for (i = 0; i < tr_folder_count(); i++)
        if (!SDL_strcasecmp(tr_folder_at(i)->dir, folder))
            fi = i;
    if (fi < 0 || tr_folder_load(fi, lc_hd_disc(), lc_hd_work_dir(), lc_upscaler_dir(), rv_models, rv_nmodels,
                                 &step, &steps, &cancel, err, sizeof err) != 0) {
        fprintf(stderr, "launcher: %s\n", fi < 0 ? "no such folder" : err);
        return -1;
    }
    st.page = PAGE_REVIEW;
    st.rv_folder = fi;
    st.rv_tex = tex >= 0 && tex < tr_tex_count() ? tex : 0;
    {
        /* GDL_REVIEW_KEY picks the texture by its key instead. */
        const char *k = getenv("GDL_REVIEW_KEY");
        if (k && *k)
            for (i = 0; i < tr_tex_count(); i++)
                if (tr_tex_at(i)->key == strtoull(k, NULL, 16))
                    st.rv_tex = i;
    }
    if (tex < 0) {
        /* The folder picker, on the folder's own group. */
        char g[32], h[32];
        int k, ng = 0;
        rv_group_of(folder, g, sizeof g);
        for (i = 0; i < tr_folder_count(); i++) {
            rv_group_of(tr_folder_at(i)->dir, h, sizeof h);
            for (k = 0; k < i; k++) {
                char e[32];
                rv_group_of(tr_folder_at(k)->dir, e, sizeof e);
                if (!strcmp(e, h))
                    break;
            }
            if (k < i)
                continue;
            if (!strcmp(h, g))
                st.rv_group = ng;
            ng++;
        }
        st.rv_picking = 1;
    }
    st.rv_thumb0 = st.rv_tex / RV_THUMBS * RV_THUMBS;
    st.rv_cx = st.rv_cy = -1;
    st.hero = hero_target();
    st.t = 30;
    px = malloc((size_t)w * h * 4);
    rgb = malloc((size_t)w * h * 3);
    if (!px || !rgb)
        return -1;
    ui_canvas_init(&c, px, w, h, scale);
    draw(&c);
    draw(&c);
    for (i = 0; i < w * h; i++) {
        rgb[3 * i] = (unsigned char)(px[i] >> 16);
        rgb[3 * i + 1] = (unsigned char)(px[i] >> 8);
        rgb[3 * i + 2] = (unsigned char)px[i];
    }
    ok = stbi_write_png(png, w, h, 3, rgb, w * 3);
    free(px);
    free(rgb);
    printf("%s: %d textures, %d models\n", folder, tr_tex_count(), rv_nmodels);
    return ok ? 0 : -1;
}
