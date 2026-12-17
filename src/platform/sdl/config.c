/* Player settings: defaults, then the settings file, then the environment.
 *
 * The settings file is gdl.ini in the user folder (GDL_USER_DIR, else
 * user-data next to the game in portable mode, else SDL's pref path: the
 * same folder the saves are in), or GDL_CONFIG. A windowed
 * run writes it with every setting at its default when there is none, and
 * adds settings a newer build knows. Headless runs never read or write it
 * unless GDL_CONFIG names one, so tests and reference runs don't depend on
 * the player's choices. docs/pc-settings.md lists the settings. */
#include "gdl_platform.h"
#include "gdl_portable.h"
#include "gdl_server.h"

#include <SDL.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

GdlConfig gdl_config;

/* The PC's GPUs take both at little cost (a Steam Deck at 1280x800 with
 * the 4x HD pack: 10% GPU busy with both off, 15% at 16x and 4x MSAA). On
 * the Switch (the test Switch handheld, four bots in A1, 60 fps, 2x HD pack) 16x
 * anisotropy costs about 0.3 ms of render time a frame (26.0 to 26.3 of
 * 33.3) and misses no vblank, but MSAA 2x takes it to 32 ms, with no room
 * left, and 4x drops it to 44 fps, so MSAA stays off there. A gdl.ini that
 * already has a value keeps it. */
#if defined(__SWITCH__)
#define GDL_DEFAULT_ANISOTROPY "16"
#define GDL_DEFAULT_MSAA "0"
#elif defined(__ANDROID__)
/* Android: an RG552 (Mali-T860) ran the game at a quarter speed with 4x
 * MSAA at 3x (docs/android.md). */
#define GDL_DEFAULT_ANISOTROPY "1"
#define GDL_DEFAULT_MSAA "0"
#else
#define GDL_DEFAULT_ANISOTROPY "16"
#define GDL_DEFAULT_MSAA "4"
#endif
/* Vsync: on where the display's rate is known to suit the game. The
 * Switch's screen and TV output are 60 Hz: two vblanks a frame is a
 * steady 30.00 fps (measured on A1: 33.33 ms a frame, worst 35 ms). A
 * Mac's 120 Hz screen: four, with the frame in between at two, 60.0
 * pictures a second in A1 against about 54 without vsync. One macro for
 * the file's default and the running game's, so a first start (no
 * gdl.ini yet) runs with what it writes. */
#if defined(__SWITCH__) || defined(__APPLE__) || defined(__ANDROID__)
#define GDL_DEFAULT_VSYNC "1"
#else
#define GDL_DEFAULT_VSYNC "0"
#endif
/* The internal resolution: the window's own on the PC. A Mac's GL takes
 * about 7 ms of GPU a frame at 4x in a 1200x900 Retina window, too much
 * for 60 pictures a second in A1's big fights; 3x took 4.5 ms
 * (docs/macos.md). */
#ifdef __APPLE__
#define GDL_DEFAULT_SCALE "3"
#define GDL_DEFAULT_SCALE_N 3
#elif defined(__ANDROID__)
/* Android: 1x. An RG552 (Mali-T860) with the render thread shows about 53
 * pictures a second at 1x, 40 at 2x (its GPU's fill rate), and ran at a
 * quarter speed at 3x with MSAA (docs/android.md). */
#define GDL_DEFAULT_SCALE "1"
#define GDL_DEFAULT_SCALE_N 1
#else
#define GDL_DEFAULT_SCALE "0"
#define GDL_DEFAULT_SCALE_N 0
#endif

typedef GdlSetting Setting;

static const Setting settings[] = {
    {"GDL_SETTINGS_VERSION", "settings", "version", "8", "this file's format; leave it as it is"},
    {"GDL_FULLSCREEN", "video", "fullscreen", "0", "0 = window, 1 = desktop fullscreen (Alt+Enter or F11 switches)"},
    {"GDL_WIDTH", "video", "width", "0", "window size at start; 0 = the largest multiple of 640x480 that fits"},
    {"GDL_HEIGHT", "video", "height", "0", NULL},
    {"GDL_SCALE", "video", "scale", GDL_DEFAULT_SCALE, "internal resolution, N x 640x480 (1-8); 0 = fit the window"},
    {"GDL_FILTER", "video", "filter", "linear", "linear (smooth) or nearest (sharp pixels)"},
    {"GDL_ANISOTROPY", "video", "anisotropy", GDL_DEFAULT_ANISOTROPY,
     "anisotropic texture filtering: 1 (off), 2, 4, 8 or 16; sharper floors and walls at a slant"},
    {"GDL_MSAA", "video", "msaa", GDL_DEFAULT_MSAA,
     "anti-aliasing (MSAA): 0 (off), 2, 4 or 8 samples; smoother edges, costs GPU time"},
    {"GDL_ASPECT", "video", "aspect", "auto",
     "auto (as wide as the window or screen), 4:3 (the original), 16:9 or any W:H, or stretch"},
    {"GDL_VSYNC", "video", "vsync", GDL_DEFAULT_VSYNC,
     "1 = wait for the display (no tearing) if its refresh suits the game's 29.4 fps\n"
     "# (60, 90, 120, 144 or 240 Hz; else it stays off); 0 = off, the game's own timing"},
    /* On the Switch too since its frames are timed from the display's
     * vblanks (#196): A1 and D3 hold 30 game frames, each shown on time.
     * A gdl.ini from an older Switch build had interpolate = 0 written out:
     * load_file turns it into 1 (version 4). */
    {"GDL_INTERPOLATE", "video", "interpolate", "1",
     "1 = about 60 fps: a picture blended between each two of the game's (shown half a\n"
     "# frame later); the game itself still runs at its own 29.4 fps. 0 = the game's frames only"},
    {"GDL_HD_TEXTURES", "video", "hd_textures", "auto",
     "auto = the HD texture pack the launcher built (hd-textures.gtp next to this file), off, or a pack's path"},
    /* Read by the launcher only, when it builds the pack (launcher/texpack_build.c tp_styles). */
    {"GDL_HD_STYLE", "video", "hd_style", "classic",
     "the look the launcher builds HD textures in: classic, or detailed (more surface detail on heroes,\n"
     "# monsters and items). A pack keeps the style it was built with until it is built again"},
    {"GDL_MOVIES", "video", "movies", "1",
     "1 = play the game's movies (intro, attract, level and ending), 0 = skip them (LAN games too: any player's button skips one for all)"},
    {"GDL_VOLUME", "audio", "volume", "100", "master volume, 0-100"},
#ifdef __SWITCH__
    /* Read by gdl.nro (src/platform/switch/nx_cpu.c); GDL_NX_CPU_MHZ
     * overrides. */
    {"GDL_NX_CPU_BOOST", "switch", "cpu_boost", "1",
     "1 = run the CPU at 1785 MHz while the game runs (the stock clock is back at exit);\n"
     "# 0 = the stock clock, which is too slow for full speed today"},
    /* src/platform/gl/rt.c, docs/render-thread.md: on the Switch the
     * drawing gets a core of its own (4 players in A1 at 30 steps and 60
     * pictures a second only with it). Elsewhere GDL_RENDER_THREAD=1. */
    {"GDL_RENDER_THREAD", "switch", "render_thread", "1",
     "1 = draw on a core of its own, so the game's core keeps its time for the game\n"
     "# (and rollback); 0 = draw on the game's core"},
#elif defined(__APPLE__)
    /* A Mac swap waits for its vblank, and without a thread of its own the
     * held frame's swap held the game's thread half a frame: busy frames
     * in A1 came 50 ms (docs/macos.md). */
    {"GDL_RENDER_THREAD", "video", "render_thread", "1",
     "1 = draw and swap on a thread of their own, so a swap waiting for the display\n"
     "# never holds the game; 0 = on the game's thread"},
#elif defined(__ANDROID__)
    /* Android (docs/android.md): handhelds' big cores are few (an RG552's
     * RK3399 has two), and the swap waits for the display, as on the Mac. */
    {"GDL_RENDER_THREAD", "video", "render_thread", "1",
     "1 = draw and swap on a thread of their own, so a swap waiting for the display\n"
     "# never holds the game; 0 = on the game's thread"},
#endif
    /* The keyboard drives player 1 (src/platform/xdk/xapi/pad.c). */
    {"GDL_KEY_A", "keyboard", "a", "Z",
     "player 1's keys: SDL key names, comma-separated (Return, Space, Left Shift, Keypad 8, ...)"},
    {"GDL_KEY_B", "keyboard", "b", "X", NULL},
    {"GDL_KEY_X", "keyboard", "x", "C", NULL},
    {"GDL_KEY_Y", "keyboard", "y", "V", NULL},
    {"GDL_KEY_BLACK", "keyboard", "black", "S", NULL},
    {"GDL_KEY_WHITE", "keyboard", "white", "A", NULL},
    {"GDL_KEY_LT", "keyboard", "lt", "Q", NULL},
    {"GDL_KEY_RT", "keyboard", "rt", "E", NULL},
    {"GDL_KEY_START", "keyboard", "start", "Return", NULL},
    {"GDL_KEY_BACK", "keyboard", "back", "Backspace, Escape", NULL},
    {"GDL_KEY_LS", "keyboard", "ls", "1", NULL},
    {"GDL_KEY_RS", "keyboard", "rs", "2", NULL},
    {"GDL_KEY_DPAD_UP", "keyboard", "dpad_up", "T", NULL},
    {"GDL_KEY_DPAD_DOWN", "keyboard", "dpad_down", "G", NULL},
    {"GDL_KEY_DPAD_LEFT", "keyboard", "dpad_left", "F", NULL},
    {"GDL_KEY_DPAD_RIGHT", "keyboard", "dpad_right", "H", NULL},
    {"GDL_KEY_LEFT_UP", "keyboard", "left_up", "Up", "the sticks, at full tilt"},
    {"GDL_KEY_LEFT_DOWN", "keyboard", "left_down", "Down", NULL},
    {"GDL_KEY_LEFT_LEFT", "keyboard", "left_left", "Left", NULL},
    {"GDL_KEY_LEFT_RIGHT", "keyboard", "left_right", "Right", NULL},
    {"GDL_KEY_RIGHT_UP", "keyboard", "right_up", "I", NULL},
    {"GDL_KEY_RIGHT_DOWN", "keyboard", "right_down", "K", NULL},
    {"GDL_KEY_RIGHT_LEFT", "keyboard", "right_left", "J", NULL},
    {"GDL_KEY_RIGHT_RIGHT", "keyboard", "right_right", "L", NULL},
    /* Every pad, by SDL's game controller names (Xbox layout); the sticks
     * stay the sticks. */
    {"GDL_BUTTON_A", "controller", "a", "a",
     "each pad: SDL controller buttons (a b x y back start guide leftstick rightstick\n"
     "# leftshoulder rightshoulder dpup dpdown dpleft dpright) or axes (lefttrigger\n"
     "# righttrigger), comma-separated, in Xbox positions; empty = unbound"},
    {"GDL_BUTTON_B", "controller", "b", "b", NULL},
    {"GDL_BUTTON_X", "controller", "x", "x", NULL},
    {"GDL_BUTTON_Y", "controller", "y", "y", NULL},
    {"GDL_BUTTON_BLACK", "controller", "black", "rightshoulder", NULL},
    {"GDL_BUTTON_WHITE", "controller", "white", "leftshoulder", NULL},
    {"GDL_BUTTON_LT", "controller", "lt", "lefttrigger", NULL},
    {"GDL_BUTTON_RT", "controller", "rt", "righttrigger", NULL},
    {"GDL_BUTTON_START", "controller", "start", "start", NULL},
    {"GDL_BUTTON_BACK", "controller", "back", "back", NULL},
    {"GDL_BUTTON_LS", "controller", "ls", "leftstick", NULL},
    {"GDL_BUTTON_RS", "controller", "rs", "rightstick", NULL},
    {"GDL_BUTTON_DPAD_UP", "controller", "dpad_up", "dpup", NULL},
    {"GDL_BUTTON_DPAD_DOWN", "controller", "dpad_down", "dpdown", NULL},
    {"GDL_BUTTON_DPAD_LEFT", "controller", "dpad_left", "dpleft", NULL},
    {"GDL_BUTTON_DPAD_RIGHT", "controller", "dpad_right", "dpright", NULL},
    /* Each player's own buttons, from the game's Options > Controls >
     * Buttons page (src/game/buttons_menu.c, src/platform/xdk/xapi/bindings.c). */
    {"GDL_PAD1_BUTTONS", "controller", "player1", "",
     "a player's own buttons, set in the game (Options, Controls, Buttons): the\n"
     "# controls above as control=buttons pairs (a=b; b=a; ...); empty = the ones above"},
    {"GDL_PAD2_BUTTONS", "controller", "player2", "", NULL},
    {"GDL_PAD3_BUTTONS", "controller", "player3", "", NULL},
    {"GDL_PAD4_BUTTONS", "controller", "player4", "", NULL},
    /* The game's A/B/X/Y button pictures (src/platform/xdk/gfx/button_glyphs.c),
     * its controller picture (controller_picture.c) and START in its text
     * (src/platform/button_words.c). */
#ifdef __SWITCH__
    {"GDL_GLYPHS", "controller", "glyphs", "switch",
#elif defined(__ANDROID__)
    {"GDL_GLYPHS", "controller", "glyphs", "auto",
#else
    {"GDL_GLYPHS", "controller", "glyphs", "xbox",
#endif
     "the controller the game shows: xbox (the original buttons and picture),\n"
     "# switch (the Switch button in each place: B, A, Y, X; a Pro Controller\n"
     "# on the Control Style screen; PLUS for START in the text) or auto (the\n"
     "# letters printed on the controller in hand: switch for Nintendo-style ones)"},
    /* LAN play (src/platform/xdk/xapi/net.c, docs/netplay.md). */
    {"GDL_START_SCREEN", "net", "start_screen", "1",
     "1 = the start screen (Play, Host a LAN game, Join a LAN game) before the game; 0 = straight in"},
    {"GDL_NET", "net", "mode", "off",
     "LAN play: off, host (wait for players, then START) or join (find a host);\n"
     "# host-online or join-online (with GDL_NET_ROOM) through the server below"},
    {"GDL_NET_ADDRESS", "net", "address", "auto",
     "the host to join: auto (look for one on the LAN) or its address (a.b.c.d)"},
    {"GDL_NET_DELAY", "net", "delay", "auto",
     "frames between a press and its move: auto (the host picks 2-8 from the\n"
     "# players' pings) or 1-10, the same for every ping"},
    {"GDL_NET_PORT", "net", "port", "47474", "the UDP port the host listens on"},
    {"GDL_NET_SERVER", "net", "server", GDL_DEFAULT_SERVER,
     "the online server: host:port, a name or an address (port 47475 if left out);\n"
     "# the project's public server at first; off (or empty) = online play off"},
    {"GDL_NET_TIMEOUT", "net", "timeout", "20",
     "seconds without a word from a console before it is dropped (the link shows as lost after 2)"},
    /* Updates (docs/updater.md): the launcher on the PC, the start screen
     * on the Switch. Release builds only; saves and settings are never
     * touched. */
    {"GDL_UPDATE_CHECK", "update", "check", "1",
     "1 = look for a new release at start and offer it, with its notes (nothing is\n"
     "# installed until you choose Update); 0 = never look"},
    {"GDL_UPDATE_URL", "update", "url", "",
     "the release feed; empty = the project's GitHub releases"},
    {"GDL_UPDATE_RESTART", "update", "restart", "0",
     "Switch: after an update, 0 = quit to the Homebrew Menu to be started again,\n"
     "# 1 = start the new version straight away (not yet proven on hardware)"},
    /* Problem reports (docs/report.md): only ever sent when the player
     * says so, from Report a problem. */
    {"GDL_REPORT_URL", "report", "url", "",
     "where Report a problem sends: empty = the project's report service; off = never\n"
     "# send (the report is saved in this folder instead); or the service's https URL"},
    /* Cross-save (docs/cross-save.md): Saves > Sync. */
    {"GDL_SYNC_KEY", "sync", "key", "",
     "your sync key, made by Saves > Sync > Turn on sync; empty = sync off. Anyone with\n"
     "# it can read and replace your saves: never share it"},
    {"GDL_SYNC_URL", "sync", "url", "",
     "where Upload, Download and Sync go: empty = the project's service (or the report\n"
     "# service's url above); off = never"},
};
#define NSETTINGS (sizeof(settings) / sizeof(settings[0]))

/* The file's format: 2 added [settings] version and made auto the
 * default aspect; 3 made auto the default [net] delay; 4 made 1 the
 * Switch's default interpolate; 5 made the project's server the default
 * [net] server; 6 made 1 the Mac's default vsync; 7 made 3 the Mac's
 * default scale; 8 made auto Android's default [controller] glyphs. */
#define SETTINGS_VERSION 8
#define SETTINGS_VERSION_STR "8"

#ifdef __SWITCH__
int gdl_config_old_interp_off = 1;
#else
int gdl_config_old_interp_off = 0;
#endif
#ifdef __ANDROID__
int gdl_config_old_glyphs_xbox = 1;
#else
int gdl_config_old_glyphs_xbox = 0;
#endif

static char *values[NSETTINGS]; /* from the file; NULL when it has none */
static char config_path[1024];

static int config_new; /* this load wrote the file for the first time */

const char *gdl_config_path(void)
{
    return config_path;
}

int gdl_config_is_new(void)
{
    return config_new;
}

const char *gdl_setting(const char *env)
{
    const char *v = getenv(env);
    size_t i;

    if (v && *v)
        return v;
    for (i = 0; i < NSETTINGS; i++)
        if (strcmp(settings[i].env, env) == 0)
            return values[i];
    return NULL;
}

const char *gdl_setting_default(const char *env)
{
    size_t i;

    for (i = 0; i < NSETTINGS; i++)
        if (strcmp(settings[i].env, env) == 0)
            return settings[i].def;
    return NULL;
}

const char *gdl_setting_or_default(const char *env)
{
    const char *v = gdl_setting(env);

    return v ? v : gdl_setting_default(env);
}

const char *gdl_net_server(void)
{
    const char *v = gdl_setting_or_default("GDL_NET_SERVER");

    return v && *v && SDL_strcasecmp(v, "off") != 0 ? v : NULL;
}

int gdl_setting_count(void)
{
    return (int)NSETTINGS;
}

const GdlSetting *gdl_setting_at(int i)
{
    return i >= 0 && i < (int)NSETTINGS ? &settings[i] : NULL;
}

const char *gdl_setting_saved(const char *env)
{
    size_t i;

    for (i = 0; i < NSETTINGS; i++)
        if (strcmp(settings[i].env, env) == 0)
            return values[i] ? values[i] : settings[i].def;
    return NULL;
}

static int write_file(const char *path);

int gdl_setting_save(const char *env, const char *value)
{
    size_t i;

    if (!config_path[0])
        return -1;
    for (i = 0; i < NSETTINGS; i++)
        if (strcmp(settings[i].env, env) == 0) {
            SDL_free(values[i]);
            values[i] = SDL_strdup(value ? value : "");
            return write_file(config_path);
        }
    return -1;
}

int gdl_setting_save_many(const char *const *envs, const char *const *vals, int n)
{
    int k, found = 0;
    size_t i;

    if (!config_path[0])
        return -1;
    for (k = 0; k < n; k++)
        for (i = 0; i < NSETTINGS; i++)
            if (strcmp(settings[i].env, envs[k]) == 0) {
                SDL_free(values[i]);
                values[i] = SDL_strdup(vals[k] ? vals[k] : "");
                found++;
            }
    return found ? write_file(config_path) : -1;
}

static int setting_int(const char *env, int fallback)
{
    const char *v = gdl_setting(env);
    return (v && *v) ? atoi(v) : fallback;
}

static int env_int(const char *name, int fallback)
{
    const char *v = getenv(name);
    return (v && *v) ? atoi(v) : fallback;
}

static char *trim(char *s)
{
    char *e;

    while (isspace((unsigned char)*s))
        s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

/* Reads `key = value` lines under `[section]` headers; `#` and `;` start
 * comments. Unknown sections and keys are ignored. Returns how many known
 * settings the file has, or -1 if it can't be read. */
static int read_file(const char *path)
{
    char line[512], section[64] = "";
    int found = 0;
    FILE *f = fopen(path, "r");

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line), *eq;
        size_t i;

        if (!*s || *s == '#' || *s == ';')
            continue;
        if (*s == '[') {
            char *end = strchr(s, ']');
            if (end) {
                *end = 0;
                snprintf(section, sizeof section, "%s", trim(s + 1));
            }
            continue;
        }
        if (!(eq = strchr(s, '=')))
            continue;
        *eq = 0;
        s = trim(s);
        for (i = 0; i < NSETTINGS; i++) {
            if (SDL_strcasecmp(settings[i].section, section) || SDL_strcasecmp(settings[i].key, s))
                continue;
            if (!values[i])
                found++;
            SDL_free(values[i]);
            values[i] = SDL_strdup(trim(eq + 1));
        }
    }
    fclose(f);
    return found;
}

/* Every setting, with the file's value where it has one, written to
 * path.tmp and renamed over path. 0 on success. */
static int write_file(const char *path)
{
    const char *section = "";
    char tmp[1040];
    size_t i;
    FILE *f;
    int ok;

    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "w"))) {
        fprintf(stderr, "gdl: can't write settings to %s (%s)\n", tmp, strerror(errno));
        return -1;
    }
    fprintf(f, "# Legacy Unbound settings. Environment variables\n"
               "# (GDL_SCALE, ...) override these; docs/pc-settings.md lists them.\n");
    for (i = 0; i < NSETTINGS; i++) {
        const Setting *s = &settings[i];
        if (strcmp(s->section, section) != 0) {
            section = s->section;
            fprintf(f, "\n[%s]\n", section);
        }
        if (s->help)
            fprintf(f, "# %s\n", s->help);
        fprintf(f, "%s = %s\n", s->key, values[i] ? values[i] : s->def);
    }
    ok = fclose(f) == 0;
#ifdef _WIN32
    ok = ok && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
#else
    /* POSIX rename replaces the old file; the Switch's SD card (newlib
     * over FAT) refuses with EEXIST, so there the old one goes first. */
    if (ok && rename(tmp, path) != 0)
        ok = errno == EEXIST && remove(path) == 0 && rename(tmp, path) == 0;
#endif
    if (!ok) {
        fprintf(stderr, "gdl: can't write settings to %s (%s)\n", path, strerror(errno));
        remove(tmp);
        return -1;
    }
    return 0;
}

/* GDL_CONFIG, else gdl.ini in the user folder (GDL_USER_DIR, else
 * user-data next to the game in portable mode (gdl_portable.h), else SDL's
 * pref path, as the xapi lane picks it for saves). */
static int find_file(void)
{
    const char *env = getenv("GDL_CONFIG");
    const char *dir = getenv("GDL_USER_DIR");
    char *pref = NULL, portable[1024];

    config_path[0] = 0;
    if (env && *env) {
        snprintf(config_path, sizeof config_path, "%s", env);
        return 1;
    }
    if (gdl_config.headless)
        return 0;
    if (!(dir && *dir) && gdl_portable_dir(portable, sizeof portable))
        dir = portable;
    if (!(dir && *dir) && (pref = SDL_GetPrefPath("gdl-port", "gdl")) != NULL)
        dir = pref;
    if (dir && *dir) {
        size_t n = strlen(dir);
        int slash = dir[n - 1] == '/' || dir[n - 1] == '\\';
        snprintf(config_path, sizeof config_path, "%s%sgdl.ini", dir, slash ? "" : "/");
    }
    SDL_free(pref);
    return config_path[0] != 0;
}

static int index_of(const char *env)
{
    int i;

    for (i = 0; i < (int)NSETTINGS; i++)
        if (strcmp(settings[i].env, env) == 0)
            return i;
    return 0;
}

static void load_file(void)
{
    size_t i;
    int found, migrated = 0;
    int v_version = index_of("GDL_SETTINGS_VERSION"), v_aspect = index_of("GDL_ASPECT");
    int v_delay = index_of("GDL_NET_DELAY"), v_interp = index_of("GDL_INTERPOLATE");
    int v_server = index_of("GDL_NET_SERVER"), v_vsync = index_of("GDL_VSYNC");
    int v_scale = index_of("GDL_SCALE"), v_glyphs = index_of("GDL_GLYPHS");

    for (i = 0; i < NSETTINGS; i++) {
        SDL_free(values[i]);
        values[i] = NULL;
    }
    config_new = 0;
    if (!find_file())
        return;
    found = read_file(config_path);
    /* Version 1 files (no [settings] version) wrote every default out, so
     * an aspect of 4:3 there is the old default, not a choice: it becomes
     * auto, the new default. Later files keep whatever they say. */
    if (found > 0 && (!values[v_version] || atoi(values[v_version]) < SETTINGS_VERSION)) {
        int was = values[v_version] ? atoi(values[v_version]) : 1;
        if (was < 2 && values[v_aspect] && strcmp(values[v_aspect], "4:3") == 0) {
            SDL_free(values[v_aspect]);
            values[v_aspect] = SDL_strdup("auto");
        }
        /* Before 3 every file had the old default delay of 2 written out,
         * not chosen: it becomes auto (the host picks it from the pings). */
        if (was < 3 && values[v_delay] && strcmp(values[v_delay], "2") == 0) {
            SDL_free(values[v_delay]);
            values[v_delay] = SDL_strdup("auto");
        }
        /* Before 4 a Switch build wrote its default interpolate = 0 out:
         * it becomes 1, the new default (60 fps), once. Elsewhere the
         * default was always 1, so a 0 there is a choice. */
        if (was < 4 && gdl_config_old_interp_off && values[v_interp] && strcmp(values[v_interp], "0") == 0) {
            SDL_free(values[v_interp]);
            values[v_interp] = SDL_strdup("1");
        }
        /* Before 8 an Android build wrote its default glyphs = xbox out
         * (there was no choice to make in the game): it becomes auto, the
         * new default, once. */
        if (was < 8 && gdl_config_old_glyphs_xbox && values[v_glyphs] && strcmp(values[v_glyphs], "xbox") == 0) {
            SDL_free(values[v_glyphs]);
            values[v_glyphs] = SDL_strdup("auto");
        }
        /* Before 5 the default server was none, written out empty: it
         * becomes the project's server, once. From 5 on an empty one is
         * the player's choice (online play off), as off is. */
        if (was < 5 && values[v_server] && !*values[v_server]) {
            SDL_free(values[v_server]);
            values[v_server] = SDL_strdup(GDL_DEFAULT_SERVER);
        }
#ifdef __APPLE__
        /* Before 6 a Mac build wrote its default vsync = 0 out: it becomes
         * 1, the new default, once. */
        if (was < 6 && values[v_vsync] && strcmp(values[v_vsync], "0") == 0) {
            SDL_free(values[v_vsync]);
            values[v_vsync] = SDL_strdup("1");
        }
        /* Before 7 a Mac build wrote its default scale = 0 (fit the
         * window) out: it becomes 3, the new default, once. */
        if (was < 7 && values[v_scale] && strcmp(values[v_scale], "0") == 0) {
            SDL_free(values[v_scale]);
            values[v_scale] = SDL_strdup("3");
        }
#else
        (void)v_vsync;
        (void)v_scale;
#endif
        SDL_free(values[v_version]);
        values[v_version] = SDL_strdup(SETTINGS_VERSION_STR);
        migrated = 1;
    }
    config_new = found < 0 && !gdl_config.headless;
    /* A new file, one from a build that knew fewer settings, or an older
     * format. */
    if ((found < (int)NSETTINGS || migrated) && !gdl_config.headless) {
        if (write_file(config_path) == 0)
            fprintf(stderr, "gdl: settings %s %s\n", found < 0 ? "written to" : "updated in", config_path);
    } else if (found >= 0) {
        fprintf(stderr, "gdl: settings from %s\n", config_path);
    }
}

void gdl_config_set_aspect(const char *a)
{
    float w = 0.0f, h = 0.0f;

    gdl_config.aspect = 0.0f;
    gdl_config.aspect_auto = 0;
    gdl_config.stretch = 0;
    if (!a || !*a)
        a = gdl_config.headless ? "4:3" : "auto";
    if (SDL_strcasecmp(a, "auto") == 0)
        gdl_config.aspect_auto = 1;
    else if (SDL_strcasecmp(a, "stretch") == 0)
        gdl_config.stretch = 1;
    else if (sscanf(a, "%f:%f", &w, &h) == 2 && w > 0.0f && h > 0.0f)
        gdl_config.aspect = w / h > 4.0f / 3.0f + 0.001f ? w / h : 0.0f; /* 0: the game's own */
    else
        fprintf(stderr, "gdl: aspect %s is not auto, 4:3, W:H or stretch; using 4:3\n", a);
}

/* The scale choices (Options > Graphics, the launcher). */
static const int scale_choices[] = {1, 2, 3, 4, 6, 8};

int gdl_scale_platform_max(void)
{
#if defined(__SWITCH__)
    /* The Switch's GPU has no time for more. */
    return 3;
#else
    return 8;
#endif
}

int gdl_scale_platform_floor(void)
{
#ifdef __ANDROID__
    /* A handheld's own 720 or 1080 lines would stop at 2x or 4x; up to 3x
     * is always offered there. */
    return 3;
#else
    return 1;
#endif
}

#ifdef __ANDROID__
int gdl_config_scale_run_only = 1;
#else
int gdl_config_scale_run_only = 0;
#endif

int gdl_scale_auto(int shown_h)
{
    int n = (shown_h + 479) / 480;
    return n > 1 ? n : 1;
}

int gdl_scale_cap(int screen_h, int most, int floor)
{
    int i, cap = 1, a;

    if (screen_h <= 0)
        return most > 0 ? most : 1;
    /* More than twice the screen's lines is only drawn to be thrown away. */
    for (i = 0; i < (int)(sizeof scale_choices / sizeof scale_choices[0]); i++)
        if (480 * scale_choices[i] <= 2 * screen_h)
            cap = scale_choices[i];
    a = gdl_scale_auto(screen_h);
    if (cap < a)
        cap = a;
    if (cap < floor)
        cap = floor;
    if (most > 0 && cap > most)
        cap = most;
    return cap;
}

int gdl_scale_gpu_max(int size)
{
    int n = 8;

    while (n > 1 && size > 0 && 640 * n > size)
        n--;
    return n;
}

int gdl_msaa_cap(void)
{
#if defined(__SWITCH__)
    /* 2x already takes a handheld frame to 32 of its 33 ms (above). */
    return 2;
#elif defined(__ANDROID__)
    return 4;
#else
    return 8;
#endif
}

int gdl_view_width(float aspect)
{
    if (aspect > 32.0f / 9.0f)
        aspect = 32.0f / 9.0f;
    if (aspect * 480.0f <= 640.0f)
        return 640;
    return (int)(aspect * 480.0f + 0.5f) & ~3;
}

/* The platform's and the GPU's highest scale. */
static int scale_most(int gpu_size)
{
    int most = gdl_scale_platform_max(), gpu = gdl_scale_gpu_max(gpu_size);

    return gpu < most ? gpu : most;
}

int gdl_scale_device_cap(int screen_h, int gpu_size)
{
    return gdl_scale_cap(screen_h, scale_most(gpu_size), gdl_scale_platform_floor());
}

/* One setting lowered to its cap: logged, and written back when gdl.ini
 * gave it, unless run_only (the environment's stays as it is too, for
 * this run only). */
static void lower(const char *env, const char *name, int *v, int cap, const char *why, int run_only)
{
    char buf[16];
    const char *e = getenv(env);

    if (*v <= cap)
        return;
    fprintf(stderr, "gdl: graphics: %s %d is more than this %s; using %d\n", name, *v, why, cap);
    *v = cap;
    if ((e && *e) || run_only)
        return;
    snprintf(buf, sizeof buf, "%d", cap);
    if (config_path[0] && gdl_setting_save(env, buf) == 0)
        fprintf(stderr, "gdl: graphics: %s = %d saved to %s\n", name, cap, config_path);
}

void gdl_config_apply_caps(int screen_h, int gpu_size)
{
    int most = scale_most(gpu_size), by_screen;

    gdl_config.gpu_size = gpu_size;
    gdl_config.scale_asked = gdl_config.scale;
    gdl_config.scale_cap = gdl_scale_device_cap(screen_h, gpu_size);
    /* Lowered for this screen only, the device's own: on Android the same
     * file serves a TV the handheld plugs into (scale_run_only), so only
     * more than the device can draw at all is written back. */
    by_screen = gdl_config.scale <= most;
    lower("GDL_SCALE", "scale", &gdl_config.scale, gdl_config.scale_cap,
          by_screen ? "screen needs" : "graphics card can draw", by_screen && gdl_config_scale_run_only);
    if (!by_screen || !gdl_config_scale_run_only)
        gdl_config.scale_asked = gdl_config.scale;
    lower("GDL_MSAA", "msaa", &gdl_config.msaa, gdl_msaa_cap(), "device takes", 0);
}

void gdl_config_screen_changed(int screen_h)
{
    int cap, s;

    /* Headless runs keep what they ask for (gdl_config_apply_caps). */
    if (screen_h <= 0 || gdl_config.headless)
        return;
    cap = gdl_scale_device_cap(screen_h, gdl_config.gpu_size);
    if (cap == gdl_config.scale_cap)
        return;
    gdl_config.scale_cap = cap;
    s = gdl_config.scale_asked < cap ? gdl_config.scale_asked : cap;
    fprintf(stderr, "gdl: graphics: a screen %d tall: scale up to %d", screen_h, cap);
    if (s != gdl_config.scale) {
        fprintf(stderr, "; using %d", s);
        gdl_config.scale = s;
    }
    fprintf(stderr, "\n");
}

void gdl_config_load(void)
{
    memset(&gdl_config, 0, sizeof(gdl_config));
    gdl_config.headless = env_int("GDL_HEADLESS", 0) != 0;
    gdl_config.fixed_clock = env_int("GDL_FIXED_CLOCK", gdl_config.headless) != 0;
    gdl_config.max_frames = env_int("GDL_FRAMES", 0);
    load_file();
    /* The window's size. The Xbox renders 640x480; a windowed run with no
     * size set opens at the largest whole multiple of that which fits the
     * desktop (open_window), a headless run at 640x480. */
    gdl_config.width = setting_int("GDL_WIDTH", 0);
    gdl_config.height = setting_int("GDL_HEIGHT", 0);
    if (gdl_config.headless && (gdl_config.width <= 0 || gdl_config.height <= 0)) {
        gdl_config.width = 640;
        gdl_config.height = 480;
    }
    gdl_config.fullscreen = setting_int("GDL_FULLSCREEN", 0) != 0;
    /* Headless runs keep the Xbox's own 640x480, so reference frames never
     * change; a window fits its internal resolution to its size. */
    gdl_config.scale = setting_int("GDL_SCALE", gdl_config.headless ? 1 : GDL_DEFAULT_SCALE_N);
    if (gdl_config.scale < 0)
        gdl_config.scale = 0;
    gdl_config.scale_asked = gdl_config.scale;
    {
        const char *f = gdl_setting("GDL_FILTER");
        gdl_config.filter_nearest = f && (SDL_strcasecmp(f, "nearest") == 0 || SDL_strcasecmp(f, "sharp") == 0);
    }
    /* GDL_ASPECT: auto (the window's own shape, the default for a window),
     * 4:3 (the game's own, the default headless, so reference frames never
     * change), W:H such as 16:9 (Hor+), or stretch (fill the window,
     * distorted). */
    gdl_config_set_aspect(gdl_setting("GDL_ASPECT"));
    /* Headless runs keep the original's look (no filtering extras), so
     * reference frames never change unless the environment asks. */
    gdl_config.anisotropy = setting_int("GDL_ANISOTROPY", gdl_config.headless ? 1 : atoi(GDL_DEFAULT_ANISOTROPY));
    gdl_config.msaa = setting_int("GDL_MSAA", gdl_config.headless ? 0 : atoi(GDL_DEFAULT_MSAA));
    if (gdl_config.anisotropy < 1)
        gdl_config.anisotropy = 1;
    if (gdl_config.anisotropy > 16)
        gdl_config.anisotropy = 16;
    if (gdl_config.msaa < 0)
        gdl_config.msaa = 0;
    if (gdl_config.msaa > 16)
        gdl_config.msaa = 16;
    /* Headless runs are paced by the fixed clock, never the display. */
    gdl_config.vsync = !gdl_config.headless && setting_int("GDL_VSYNC", atoi(GDL_DEFAULT_VSYNC)) != 0;
    /* Headless runs keep the game's own frames unless asked, so reference
     * frames never change. */
    gdl_config.interpolate = setting_int("GDL_INTERPOLATE", gdl_config.headless ? 0 : 1) != 0;
    /* LAN play: every console steps the same frames, so the game runs on
     * the fixed clock (at 34 ms a frame, set when the session starts) and
     * the window only shows them. In-between frames (interpolate) are
     * drawn only, never stepped, so they stay as set; the frame's hold
     * shows the game's own frame half way (net.c). */
    {
        const char *n = gdl_setting("GDL_NET");
        gdl_config.net = !n                                                                   ? 0
                         : SDL_strcasecmp(n, "host") == 0 || SDL_strcasecmp(n, "host-online") == 0 ? 1
                         : SDL_strcasecmp(n, "join") == 0 || SDL_strcasecmp(n, "join-online") == 0 ? 2
                                                                                                   : 0;
        if (gdl_config.net) {
            gdl_config.fixed_clock = 1;
            gdl_config.vsync = 0;
        }
    }
    gdl_config.volume = setting_int("GDL_VOLUME", 100);
    if (gdl_config.volume < 0)
        gdl_config.volume = 0;
    if (gdl_config.volume > 100)
        gdl_config.volume = 100;
}
