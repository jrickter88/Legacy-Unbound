/* The settings file (src/platform/sdl/config.c): a new one is written with
 * every setting, its values are read back, the environment wins over it,
 * and a headless run neither reads nor writes one it wasn't given.
 *
 *     platform_config <scratch folder> */
#include "gdl_platform.h"
#include "gdl_server.h"
#include "gdl_video_options.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                           \
        }                                                                         \
    } while (0)

static void set_env(const char *name, const char *value)
{
    char buf[1100];
#ifdef _WIN32
    snprintf(buf, sizeof buf, "%s=%s", name, value);
    _putenv(buf);
#else
    (void)buf;
    if (*value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

static int file_has(const char *path, const char *text)
{
    static char buf[65536];
    size_t n;
    FILE *f = fopen(path, "r");

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    return strstr(buf, text) != NULL;
}

static int option_index(const char *label)
{
    int i;

    for (i = 0; i < gdl_video_option_count(); i++)
        if (strcmp(gdl_video_option_label(i), label) == 0)
            return i;
    return -1;
}

/* Options > Graphics (video_options.c): the page starts from the running
 * values, live ones apply at once, restart-only ones wait, and closing
 * writes the changed ones to the file. */
static int no_pack(void)
{
    return 0;
}
static int a_pack(void)
{
    return 1;
}

static void test_video_options(const char *path)
{
    int res = option_index("Resolution"), aa = option_index("Anti Aliasing");
    int wide = option_index("Widescreen"), fr = option_index("Frame Rate");
    int af = option_index("Anisotropy"), hd = option_index("HD Textures");
    char was[16];

    CHECK(res >= 0 && aa >= 0 && wide >= 0 && fr >= 0 && af >= 0 && hd >= 0);
    if (res < 0 || aa < 0 || wide < 0 || fr < 0 || af < 0 || hd < 0)
        return;
    gdl_video_options_open();
    CHECK(strcmp(gdl_video_option_value(res), "1920x1440") == 0); /* no renderer: 4:3 */
    CHECK(strcmp(gdl_video_option_value(aa), "4x") == 0);
    CHECK(strcmp(gdl_video_option_value(wide), "16/9") == 0); /* not in the list */
    /* Anti-aliasing and anisotropy apply at once; frame rate and the HD
     * pack at the next start. */
    CHECK(!gdl_video_option_restart(res) && !gdl_video_option_restart(aa) && !gdl_video_option_restart(af));
    CHECK(gdl_video_option_restart(fr) && gdl_video_option_restart(hd));
    gdl_video_option_step(res, 1);
    CHECK(gdl_config.scale == 4); /* live */
    gdl_video_option_step(aa, 1);
    CHECK(strcmp(gdl_video_option_value(aa), "8x") == 0);
    CHECK(gdl_config.msaa == 8 && !gdl_video_option_pending(aa)); /* live */
    gdl_video_option_step(aa, -1);
    gdl_video_option_step(aa, -1);
    CHECK(strcmp(gdl_video_option_value(aa), "2x") == 0 && gdl_config.msaa == 2);
    gdl_video_option_step(af, -1);
    CHECK(gdl_config.anisotropy == 8 && strcmp(gdl_video_option_value(af), "8x") == 0);
    {
        int interp = gdl_config.interpolate;
        gdl_video_option_step(fr, 1);
        CHECK(gdl_config.interpolate == interp && gdl_video_option_pending(fr)); /* after a restart */
    }
    gdl_video_option_step(wide, -1); /* from a W:H not in the list: the first */
    CHECK(strcmp(gdl_video_option_value(wide), "On") == 0 && gdl_config.aspect_auto);
    gdl_video_option_step(wide, -1); /* wraps */
    CHECK(strcmp(gdl_video_option_value(wide), "Off") == 0 && !gdl_config.aspect_auto &&
          !gdl_config.stretch && gdl_config.aspect == 0.0f);
    /* No HD pack: nothing to turn on, nothing saved. */
    gdl_video_hd_pack = no_pack;
    CHECK(strcmp(gdl_video_option_value(hd), "No pack") == 0);
    snprintf(was, sizeof was, "%s", gdl_setting_saved("GDL_HD_TEXTURES"));
    gdl_video_option_step(hd, 1);
    CHECK(strcmp(gdl_video_option_value(hd), "No pack") == 0 && !gdl_video_option_pending(hd));
    gdl_video_hd_pack = a_pack;
    CHECK(strcmp(gdl_video_option_value(hd), "On") == 0 || strcmp(gdl_video_option_value(hd), "Off") == 0);
    CHECK(gdl_video_options_close() == 5);
    CHECK(strcmp(gdl_setting_saved("GDL_HD_TEXTURES"), was) == 0);
    gdl_video_hd_pack = NULL;
    CHECK(file_has(path, "scale = 4"));
    CHECK(file_has(path, "msaa = 2"));
    CHECK(file_has(path, "anisotropy = 8"));
    CHECK(file_has(path, "aspect = 4:3"));
    /* Opened again, the pending choice still shows. */
    gdl_video_options_open();
    CHECK(gdl_video_option_pending(fr) && !gdl_video_option_pending(aa));
    /* Each step is in gdl.ini before the page closes: a game closed on
     * the page (Android's Recents) keeps it. */
    gdl_video_option_step(aa, 1);
    CHECK(file_has(path, "msaa = 4"));
    gdl_video_option_step(aa, -1);
    CHECK(file_has(path, "msaa = 2"));
    CHECK(gdl_video_options_close() >= 1 && file_has(path, "msaa = 2"));
}

/* The per-device caps (config.c): the highest scale for a screen's
 * height, a platform and a GPU, and the MSAA cap. */
static void test_caps(void)
{
    static const struct {
        int screen_h, most, floor, cap;
    } t[] = {
        {1080, 8, 1, 4},  /* 1920 lines at most 2160 */
        {1440, 8, 1, 6},  {2160, 8, 1, 8}, {800, 8, 1, 3}, /* Steam Deck */
        {720, 3, 1, 3},   /* Switch handheld */
        {1080, 3, 1, 3},  /* Switch docked */
        {1600, 8, 1, 6},  {2880, 8, 1, 8}, {480, 8, 1, 2}, {240, 8, 1, 1},
        {0, 8, 1, 8},     /* unknown screen: the platform's */
        {2160, 4, 1, 4},  /* the GPU's limit */
        {1300, 8, 1, 4},  /* 2600: 4x (1920), not 6x (2880) */
        {2500, 8, 1, 8},  /* Auto takes 6x there; 8x (3840) is under 5000 */
        /* Android: at least 3x, and a TV's own rule. */
        {720, 8, 3, 3},   /* a 720p handheld */
        {480, 8, 3, 3},   {1080, 8, 3, 4}, /* a 1080p handheld */
        {2160, 8, 3, 8},  /* a 4K TV over USB-C */
        {1440, 8, 3, 6},  {720, 2, 3, 2}, /* a GPU below the floor wins */
    };
    int i;

    for (i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        int c = gdl_scale_cap(t[i].screen_h, t[i].most, t[i].floor);
        if (c != t[i].cap)
            fprintf(stderr, "cap %d %d %d: %d, not %d\n", t[i].screen_h, t[i].most, t[i].floor, c, t[i].cap);
        CHECK(c == t[i].cap);
        /* Never below what Auto draws there. */
        CHECK(t[i].screen_h <= 0 || c >= gdl_scale_auto(t[i].screen_h) || c == t[i].most);
    }
    CHECK(gdl_scale_auto(1080) == 3 && gdl_scale_auto(1440) == 3 && gdl_scale_auto(480) == 1 &&
          gdl_scale_auto(0) == 1 && gdl_scale_auto(2160) == 5);
    CHECK(gdl_scale_gpu_max(0) == 8 && gdl_scale_gpu_max(16384) == 8 && gdl_scale_gpu_max(4096) == 6 &&
          gdl_scale_gpu_max(2048) == 3);
    CHECK(gdl_view_width(0.0f) == 640 && gdl_view_width(4.0f / 3.0f) == 640 && gdl_view_width(16.0f / 9.0f) == 852 &&
          gdl_view_width(16.0f / 10.0f) == 768 && gdl_view_width(10.0f) == 1704);
#if defined(__SWITCH__)
    CHECK(gdl_msaa_cap() == 2 && gdl_scale_platform_max() == 3);
#elif defined(__ANDROID__)
    CHECK(gdl_msaa_cap() == 4 && gdl_scale_platform_max() == 8 && gdl_scale_platform_floor() == 3);
    CHECK(gdl_scale_device_cap(720, 0) == 3 && gdl_scale_device_cap(2160, 0) == 8);
#else
    CHECK(gdl_msaa_cap() == 8 && gdl_scale_platform_max() == 8 && gdl_scale_platform_floor() == 1);
    CHECK(gdl_scale_device_cap(1080, 0) == 4 && gdl_scale_device_cap(1080, 4096) == 4 &&
          gdl_scale_device_cap(2160, 4096) == 6);
#endif
}

/* gdl_config_screen_changed as a windowed run has it (headless runs,
 * as these tests are, keep their scale). */
static void screen_changed(int h)
{
    int was = gdl_config.headless;

    gdl_config.headless = 0;
    gdl_config_screen_changed(h);
    gdl_config.headless = was;
}

/* A gdl.ini value above a cap is lowered at start and written back; one
 * from the environment is lowered for the run only. */
static void test_caps_file(const char *path)
{
    gdl_setting_save("GDL_SCALE", "8");
    gdl_setting_save("GDL_MSAA", "16");
    gdl_config_load();
    CHECK(gdl_config.scale == 8 && gdl_config.msaa == 16);
    gdl_config_apply_caps(1080, 16384);
    CHECK(gdl_config.scale == 4 && gdl_config.scale_cap == 4);
    CHECK(gdl_config.msaa == gdl_msaa_cap());
    CHECK(file_has(path, "scale = 4\n"));
    CHECK(file_has(path, "msaa = 8\n"));
    /* A small GPU lowers it further. */
    gdl_setting_save("GDL_SCALE", "8");
    gdl_config_load();
    gdl_config_apply_caps(2160, 2048);
    CHECK(gdl_config.scale == 3 && file_has(path, "scale = 3\n"));
    /* At or under the cap: untouched. Auto is never above it. */
    gdl_setting_save("GDL_SCALE", "0");
    gdl_config_load();
    gdl_config_apply_caps(720, 0);
    CHECK(gdl_config.scale == 0 && file_has(path, "scale = 0\n") && gdl_config.scale_cap == 3);
    /* The environment's: lowered, the file left as it was. */
    set_env("GDL_SCALE", "8");
    gdl_config_load();
    gdl_config_apply_caps(1440, 0);
    CHECK(gdl_config.scale == 6 && file_has(path, "scale = 0\n"));
    set_env("GDL_SCALE", "");

    /* Android (scale_run_only): a scale saved on a TV is lowered on the
     * handheld's own screen for the run only, and comes back when the TV
     * does; only more than the GPU can draw is written back. */
    {
        int was = gdl_config_scale_run_only;
        gdl_config_scale_run_only = 1;
        gdl_setting_save("GDL_SCALE", "8");
        gdl_config_load();
        gdl_config_apply_caps(1080, 16384);
        CHECK(gdl_config.scale == 4 && gdl_config.scale_asked == 8 && file_has(path, "scale = 8\n"));
        screen_changed(2160); /* plugged into a 4K TV */
        CHECK(gdl_config.scale_cap == 8 && gdl_config.scale == 8);
        screen_changed(1080); /* unplugged */
        CHECK(gdl_config.scale_cap == 4 && gdl_config.scale == 4 && file_has(path, "scale = 8\n"));
        gdl_config_load();
        gdl_config_apply_caps(2160, 2048); /* the GPU can't: written back */
        CHECK(gdl_config.scale == 3 && gdl_config.scale_asked == 3 && file_has(path, "scale = 3\n"));
        /* Auto stays Auto on any screen. */
        gdl_setting_save("GDL_SCALE", "0");
        gdl_config_load();
        gdl_config_apply_caps(720, 0);
        screen_changed(2160);
        CHECK(gdl_config.scale == 0);
        gdl_config_scale_run_only = was;
    }
    /* Elsewhere a new screen also takes the scale back up to what was
     * asked, without writing. */
    gdl_setting_save("GDL_SCALE", "6");
    gdl_config_load();
    gdl_config_apply_caps(1080, 0);
    CHECK(gdl_config.scale == 4 && file_has(path, "scale = 4\n"));
    screen_changed(2160);
    CHECK(gdl_config.scale == 4); /* asked is the lowered, saved 4 */
    screen_changed(0); /* unknown: nothing */
    CHECK(gdl_config.scale_cap == 8);
    gdl_config_screen_changed(1080); /* headless: nothing */
    CHECK(gdl_config.scale_cap == 8 && gdl_config.scale == 4);
}

/* Resolution in real pixels, and stepping past the choices above the
 * caps. */
static void test_video_caps(void)
{
    int res = option_index("Resolution"), aa = option_index("Anti Aliasing");

    if (res < 0 || aa < 0)
        return;
    gdl_config.scale = 0;
    gdl_config.scale_cap = 4;
    gdl_video_view_w = 852; /* 16:9 */
    gdl_video_view_scale = 3;
    gdl_video_options_open();
    CHECK(strcmp(gdl_video_option_value(res), "Auto (1440p)") == 0);
    gdl_video_option_step(res, -1); /* wraps past 8x and 6x */
    CHECK(gdl_config.scale == 4 && strcmp(gdl_video_option_value(res), "3408x1920") == 0);
    gdl_video_option_step(res, 1);
    CHECK(gdl_config.scale == 0);
    gdl_video_option_step(res, 1);
    CHECK(gdl_config.scale == 1 && strcmp(gdl_video_option_value(res), "852x480") == 0);
    gdl_video_view_w = 0; /* before the renderer: 4:3, and Auto as it is */
    gdl_video_view_scale = 0;
    CHECK(strcmp(gdl_video_option_value(res), "640x480") == 0);
    gdl_video_option_step(res, -1);
    CHECK(strcmp(gdl_video_option_value(res), "Auto") == 0);
    gdl_config.scale_cap = 0;
}

int main(int argc, char **argv)
{
    char path[1024];
    FILE *f;

    if (argc < 2) {
        fprintf(stderr, "usage: platform_config <scratch folder>\n");
        return 2;
    }
    snprintf(path, sizeof path, "%s/gdl.ini", argv[1]);
    remove(path);

    /* Headless with no GDL_CONFIG: no file at all, headless defaults. */
    set_env("GDL_HEADLESS", "1");
    set_env("GDL_CONFIG", "");
    set_env("GDL_USER_DIR", argv[1]);
    gdl_config_load();
    CHECK(gdl_config_path()[0] == 0);
    CHECK(gdl_config.width == 640 && gdl_config.height == 480);
    CHECK(gdl_config.scale == 1);
    CHECK(gdl_config.volume == 100);
    CHECK(!gdl_config.aspect_auto && gdl_config.aspect == 0.0f); /* the game's own 4:3 */
    /* The online server: the build's own when nothing names one, off
     * turning it off. */
    set_env("GDL_NET_SERVER", "");
    CHECK(gdl_net_server() && strcmp(gdl_net_server(), GDL_DEFAULT_SERVER) == 0);
    set_env("GDL_NET_SERVER", "localhost:47475");
    CHECK(gdl_net_server() && strcmp(gdl_net_server(), "localhost:47475") == 0);
    set_env("GDL_NET_SERVER", "off");
    CHECK(gdl_net_server() == NULL);
    set_env("GDL_NET_SERVER", "");
    CHECK((f = fopen(path, "r")) == NULL);
    if (f)
        fclose(f);

    /* A windowed run writes every setting at its default. */
    set_env("GDL_HEADLESS", "0");
    gdl_config_load();
    CHECK(strcmp(gdl_config_path(), path) == 0);
    CHECK(file_has(path, "[video]"));
#ifdef __APPLE__
#define SCALE_DEFAULT "3"
#else
#define SCALE_DEFAULT "0"
#endif
    CHECK(file_has(path, "scale = " SCALE_DEFAULT));
    CHECK(file_has(path, "aspect = auto"));
    CHECK(file_has(path, "[settings]"));
    CHECK(file_has(path, "version = 8"));
    CHECK(file_has(path, "delay = auto"));
    CHECK(file_has(path, "[audio]"));
    CHECK(file_has(path, "volume = 100"));
    CHECK(gdl_config.scale == atoi(SCALE_DEFAULT) && gdl_config.width == 0 && gdl_config.aspect_auto);
    CHECK(gdl_config_is_new());
#ifdef __APPLE__
    /* A Mac draws on a render thread by default. */
    CHECK(file_has(path, "render_thread = 1"));
    CHECK(strcmp(gdl_setting_or_default("GDL_RENDER_THREAD"), "1") == 0);
#endif

    /* The launcher's edits: one setting saved, the rest kept. Vsync is
     * on by default on a Mac, off on the PC. */
#ifdef __APPLE__
#define VSYNC_DEFAULT "1"
#define VSYNC_OTHER "0"
#else
#define VSYNC_DEFAULT "0"
#define VSYNC_OTHER "1"
#endif
    CHECK(strcmp(gdl_setting_saved("GDL_VSYNC"), VSYNC_DEFAULT) == 0);
    /* The first start runs with the vsync it wrote (Android's ran with it
     * off and wrote 1, so its Graphics page said Off). */
    CHECK(file_has(path, "vsync = " VSYNC_DEFAULT));
    CHECK(gdl_config.vsync == (VSYNC_DEFAULT[0] == '1'));
    CHECK(gdl_setting_save("GDL_VSYNC", VSYNC_OTHER) == 0);
    CHECK(gdl_setting_save("GDL_NO_SUCH", "1") != 0);
    CHECK(file_has(path, "vsync = " VSYNC_OTHER));
    CHECK(file_has(path, "aspect = auto"));
    gdl_config_load();
    CHECK(!gdl_config_is_new());
    CHECK(gdl_config.vsync == (VSYNC_OTHER[0] == '1'));
    CHECK(gdl_setting_count() > 0 && strcmp(gdl_setting_at(1)->env, "GDL_FULLSCREEN") == 0);
    CHECK(gdl_config.scale == atoi(SCALE_DEFAULT) && gdl_config.width == 0 && gdl_config.aspect_auto);

    /* A version 1 file wrote the old default, 4:3, out: that becomes auto,
     * and the file says version 7. In a version 2 file 4:3 is a choice. */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[video]\naspect = 4:3\nscale = 2\n[net]\ndelay = 2\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(gdl_config.aspect_auto && gdl_config.scale == 2);
    CHECK(file_has(path, "aspect = auto"));
    CHECK(file_has(path, "delay = auto"));
    CHECK(file_has(path, "version = 8"));
    /* A version 2 file: its 4:3 is a choice, its delay of 2 the old
     * default (version 3 made auto the default). */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[settings]\nversion = 2\n[video]\naspect = 4:3\n[net]\ndelay = 2\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(!gdl_config.aspect_auto && gdl_config.aspect == 0.0f);
    CHECK(file_has(path, "aspect = 4:3"));
    CHECK(file_has(path, "delay = auto"));
    CHECK(file_has(path, "version = 8"));
    /* In a version 3 file a delay of 2 is a choice. */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[settings]\nversion = 3\n[net]\ndelay = 2\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(strcmp(gdl_setting("GDL_NET_DELAY"), "2") == 0);
    CHECK(file_has(path, "delay = 2"));
    /* Version 3 and older: a Switch build's interpolate = 0 was its old
     * default written out and becomes 1, once; on other hosts it was a
     * choice (their default was 1) and stays. */
    for (int sw = 0; sw < 2; sw++) {
        gdl_config_old_interp_off = sw;
        f = fopen(path, "w");
        CHECK(f != NULL);
        if (f) {
            fprintf(f, "[settings]\nversion = 3\n[video]\ninterpolate = 0\n");
            fclose(f);
        }
        gdl_config_load();
        CHECK(gdl_config.interpolate == sw);
        CHECK(file_has(path, sw ? "interpolate = 1" : "interpolate = 0"));
        CHECK(file_has(path, "version = 8"));
        /* At version 4 a 0 is the player's choice: kept. */
        CHECK(gdl_setting_save("GDL_INTERPOLATE", "0") == 0);
        gdl_config_load();
        CHECK(gdl_config.interpolate == 0);
        CHECK(file_has(path, "interpolate = 0"));
    }
    /* Before version 6 a Mac build wrote its old default vsync = 0 out:
     * it becomes 1 there, once; elsewhere 0 is still the default. At
     * version 6 a 0 is the player's choice. */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[settings]\nversion = 5\n[video]\nvsync = 0\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(file_has(path, "vsync = " VSYNC_DEFAULT));
    CHECK(file_has(path, "version = 8"));
    CHECK(gdl_setting_save("GDL_VSYNC", "0") == 0);
    gdl_config_load();
    CHECK(file_has(path, "vsync = 0"));
    /* Before version 7 a Mac build wrote its old default scale = 0 out:
     * it becomes 3 there, once; elsewhere 0 is still the default. At
     * version 7 a 0 is the player's choice. */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[settings]\nversion = 6\n[video]\nscale = 0\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(file_has(path, "scale = " SCALE_DEFAULT));
    CHECK(gdl_config.scale == atoi(SCALE_DEFAULT));
    CHECK(gdl_setting_save("GDL_SCALE", "0") == 0);
    gdl_config_load();
    CHECK(file_has(path, "scale = 0"));
    CHECK(gdl_config.scale == 0);
    /* Before version 8 an Android build wrote its old default glyphs =
     * xbox out: it becomes auto there, once; elsewhere xbox stays. At
     * version 8 xbox is the player's choice. */
    for (int an = 0; an < 2; an++) {
        gdl_config_old_glyphs_xbox = an;
        f = fopen(path, "w");
        CHECK(f != NULL);
        if (f) {
            fprintf(f, "[settings]\nversion = 7\n[controller]\nglyphs = xbox\n");
            fclose(f);
        }
        gdl_config_load();
        CHECK(file_has(path, an ? "glyphs = auto" : "glyphs = xbox"));
        CHECK(file_has(path, "version = 8"));
        CHECK(gdl_setting_save("GDL_GLYPHS", "xbox") == 0);
        gdl_config_load();
        CHECK(file_has(path, "glyphs = xbox"));
    }
    gdl_config_old_glyphs_xbox = 0;
    /* Before version 5 the server was written out empty, the old default
     * (none): it becomes the project's server, once. From 5 on, empty or
     * off is the player's choice (online play off); a name is used as it
     * is (looked up when online play starts). */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[settings]\nversion = 4\n[net]\nserver =\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(gdl_net_server() && strcmp(gdl_net_server(), GDL_DEFAULT_SERVER) == 0);
    CHECK(file_has(path, "server = " GDL_DEFAULT_SERVER "\n"));
    CHECK(file_has(path, "version = 8"));
    CHECK(gdl_setting_save("GDL_NET_SERVER", "") == 0);
    gdl_config_load();
    CHECK(gdl_net_server() == NULL);
    CHECK(file_has(path, "server = \n"));
    CHECK(gdl_setting_save("GDL_NET_SERVER", "OFF") == 0);
    gdl_config_load();
    CHECK(gdl_net_server() == NULL);
    CHECK(gdl_setting_save("GDL_NET_SERVER", "relay.example.test") == 0);
    gdl_config_load();
    CHECK(gdl_net_server() && strcmp(gdl_net_server(), "relay.example.test") == 0);
    set_env("GDL_NET_SERVER", "localhost:47475"); /* the environment wins */
    CHECK(gdl_net_server() && strcmp(gdl_net_server(), "localhost:47475") == 0);
    set_env("GDL_NET_SERVER", "");
    CHECK(gdl_setting_save("GDL_NET_SERVER", "") == 0);
#ifdef __SWITCH__
    gdl_config_old_interp_off = 1;
#else
    gdl_config_old_interp_off = 0;
#endif
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "[video]\naspect = 4:3\n");
        fclose(f);
    }
    set_env("GDL_HEADLESS", "1");
    set_env("GDL_CONFIG", path);
    gdl_config_load(); /* headless: migrated in memory, the file left alone */
    CHECK(gdl_config.aspect_auto);
    CHECK(!file_has(path, "version"));
    set_env("GDL_HEADLESS", "0");
    set_env("GDL_CONFIG", "");

    /* The player's values; a missing key is added back, theirs kept. */
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "; edited\n[Video]\n  scale = 3 \nASPECT=16:9\nfilter = nearest\n[audio]\nvolume = 40\n"
                   "[other]\nscale = 7\n");
        fclose(f);
    }
    gdl_config_load();
    CHECK(gdl_config.scale == 3);
    CHECK(gdl_config.aspect > 1.77f && gdl_config.aspect < 1.78f);
    CHECK(gdl_config.filter_nearest == 1);
    CHECK(gdl_config.volume == 40);
    CHECK(file_has(path, "scale = 3"));
    CHECK(file_has(path, "fullscreen = 0"));

    /* The environment wins. */
    set_env("GDL_SCALE", "2");
    set_env("GDL_VOLUME", "250");
    gdl_config_load();
    CHECK(gdl_config.scale == 2);
    CHECK(gdl_config.volume == 100);
    CHECK(strcmp(gdl_setting("GDL_ASPECT"), "16:9") == 0);
    set_env("GDL_SCALE", "");
    set_env("GDL_VOLUME", "");

    /* Filtering extras: the file's defaults in a window, clamped. */
    CHECK(gdl_config.anisotropy == 16);
    CHECK(gdl_config.msaa == 4);
    CHECK(file_has(path, "anisotropy = 16"));
    CHECK(file_has(path, "msaa = 4"));
    set_env("GDL_ANISOTROPY", "64");
    set_env("GDL_MSAA", "-2");
    gdl_config_load();
    CHECK(gdl_config.anisotropy == 16);
    CHECK(gdl_config.msaa == 0);
    set_env("GDL_ANISOTROPY", "");
    set_env("GDL_MSAA", "");

    /* Headless reads a file it is given, and leaves it alone. */
    set_env("GDL_HEADLESS", "1");
    set_env("GDL_CONFIG", path);
    gdl_config_load();
    CHECK(gdl_config.scale == 3);
    CHECK(gdl_config.volume == 40);
    /* The file written above has anisotropy = 16 and msaa = 4. */
    CHECK(gdl_config.anisotropy == 16);
    CHECK(gdl_config.msaa == 4);
    test_video_options(path);
    test_video_caps();
    test_caps();
    test_caps_file(path);
    set_env("GDL_CONFIG", "");
    gdl_config_load();
    CHECK(gdl_config.anisotropy == 1);
    CHECK(gdl_config.msaa == 0);

    remove(path);
    printf("platform_config: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}
