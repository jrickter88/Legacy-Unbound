/* Entry point: opens the platform layer, then runs the game where gdl
 * links it (GDL_GAME: the Switch, src/game/entry.c), or empty frames
 * elsewhere (the PC runs the game through the boot path). */
#include "gdl_loadstats.h"
#include "gdl_net.h"
#include "gdl_platform.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <unistd.h>
#endif

#ifdef GDL_GAME
#include "gdl_update.h"
int gdl_game_main(int argc, char **argv);
void gdl_start_screen(void); /* src/game/net_screen.c */
#ifdef __SWITCH__
void gdl_nx_cpu_boost(void); /* src/platform/switch/nx_cpu.c */
/* argv[0]: this NRO on the SD card, which an update replaces
 * (src/game/net_screen.c, docs/updater.md). */
const char *gdl_nx_self;
#endif
#endif

#ifdef GDL_GAME
/* This run's arguments, for starting the game again at its start screen
 * after a netplay session (src/game/net_title.c). */
int gdl_main_argc;
char **gdl_main_argv;
#endif

#if defined(GDL_GAME) && !defined(__SWITCH__)
#include "gdl_disc_find.h"

static void put_env(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

/* An install keeps the game next to gdl.exe, as the Switch keeps it in
 * sdmc:/switch/gdl (src/platform/switch/nx_init.c): the files extracted
 * from the player's disc in disc/, or their disc image as gdl.iso.
 * GDL_DISC_DIR or GDL_DISC_IMAGE (the launcher sets one) win. */
static void find_disc(void)
{
    const char *dir = getenv("GDL_DISC_DIR"), *img = getenv("GDL_DISC_IMAGE");
    char *base, path[1200], image[1200];
    int found;

#ifdef __ANDROID__
    /* Android (docs/android.md): the app's own folders. Run files (the
     * log, exit-state.txt, crash reports) go in its internal files folder,
     * the working folder from here, with gdl.ini and the saves (SDL's pref
     * path there). Until the disc picker, the disc is disc/ or gdl.iso in
     * its external files folder (Android/data/<package>/files), which adb
     * can write. */
    {
        const char *in = SDL_AndroidGetInternalStoragePath(), *ext = SDL_AndroidGetExternalStoragePath();
        const char *log = getenv("GDL_LOG"), *again = getenv("GDL_RESTARTED");
        if (in && chdir(in) != 0)
            fprintf(stderr, "gdl: can't work in %s\n", in);
        /* Nothing reads an app's stdout: the log goes to GDL_LOG, else
         * gdl.log there (adb shell run-as <package> cat files/gdl.log).
         * Started again after a netplay session (net_title.c), it goes on. */
        if (freopen(log && *log ? log : "gdl.log", again && *again ? "a" : "w", stdout)) {
            setvbuf(stdout, NULL, _IONBF, 0);
            dup2(fileno(stdout), fileno(stderr));
            setvbuf(stderr, NULL, _IONBF, 0);
        }
        if ((dir && *dir) || (img && *img) || !ext)
            return;
        snprintf(image, sizeof image, "%s/", ext);
        base = SDL_strdup(image);
        found = base ? gdl_disc_probe(base, path, sizeof path, image, sizeof image) : 0;
        printf("gdl: disc: %s in %s\n", found == 1 ? path : found == 2 ? image : "none", ext);
        SDL_free(base);
        if (found == 1)
            put_env("GDL_DISC_DIR", path);
        else if (found == 2)
            put_env("GDL_DISC_IMAGE", image);
        return;
    }
#endif
    if ((dir && *dir) || (img && *img) || !(base = SDL_GetBasePath()))
        return;
    /* Default.xbe as well as default.xbe off Windows (gdl_disc_find.h); in
     * a Mac app, beside the app. */
    if (gdl_app_folder(path, sizeof path, base)) {
        SDL_free(base);
        base = SDL_strdup(path);
    }
    found = gdl_disc_probe(base, path, sizeof path, image, sizeof image);
    if (found == 1)
        put_env("GDL_DISC_DIR", path);
    else if (found == 2)
        put_env("GDL_DISC_IMAGE", image);
    else if (gdl_disc_video_only(path))
        put_env("GDL_DISC_VIDEO_ONLY", "1"); /* the no-data box says why (entry.c) */
    SDL_free(base);
}
#endif

#ifdef __ANDROID__
/* Registered before anything else, so it runs after every exit handler of
 * the game's and before the static destructors of the libraries loaded
 * before it: those include Android's UI renderer, whose thread still runs
 * and aborted on a mutex they had destroyed ("FORTIFY:
 * pthread_mutex_lock called on a destroyed mutex", SIGABRT in hwuiTask0)
 * on every exit, logged as a crash. The game's files are written by then;
 * the exit status isn't kept (exit-state.txt says why it stopped). */
static void android_quick_exit(void)
{
    fflush(NULL);
    _exit(0);
}

/* That alone still lost about one exit in three to the same abort, most
 * often when starting again after netplay (the activity pauses, so hwui's
 * task threads are busy): exit runs every exit handler newest first, and
 * the static destructors of libraries loaded after main registered
 * android_quick_exit ran before
 * it, destroying a mutex hwuiTask0 then took. Every exit in libmain.so
 * (the game's Quit below, net_title.c's start again) comes here instead
 * (-Wl,--wrap=exit, CMakeLists.txt), which runs only the handlers
 * libmain.so registered (the game's own: its files, the goodbye to the
 * session, SDL's shutdown), newest first; the last of them is
 * android_quick_exit. */
extern void *__dso_handle;
void __cxa_finalize(void *dso);
void __wrap_exit(int code);

void __wrap_exit(int code)
{
    (void)code;
    __cxa_finalize(&__dso_handle);
    android_quick_exit();
}
#endif

int main(int argc, char **argv)
{
    uint64_t ls_t0;

    (void)argc;
    (void)argv;
#ifdef GDL_GAME
    gdl_main_argc = argc;
    gdl_main_argv = argv;
#endif
#if defined(GDL_GAME) && defined(__SWITCH__)
    gdl_nx_self = argc > 0 ? argv[0] : NULL;
#endif
#ifdef __SWITCH__
    /* GDL_NAME=value arguments (nxlink passes them after the NRO) win over
     * env.txt, so a test run needn't touch the player's env.txt. */
    for (int i = 1; i < argc; i++) {
        char *eq = argv[i] ? strchr(argv[i], '=') : NULL;
        if (eq && strncmp(argv[i], "GDL_", 4) == 0) {
            *eq = 0;
            setenv(argv[i], eq + 1, 1);
            *eq = '=';
        }
    }
#endif
#ifdef __ANDROID__
    atexit(android_quick_exit);
#endif
    SDL_SetMainReady();
#if defined(GDL_GAME) && !defined(__SWITCH__)
    find_disc();
#endif
#ifdef GDL_GAME
    /* The build's version (GDL_VERSION, docs/updater.md). */
    printf("gdl: version %s\n", gdl_version());
#endif
    gdl_config_load();
    /* GDL_LOAD_STATS counts from here (gdl_loadstats.h). */
    gdl_ls_on();
    ls_t0 = gdl_ls_t0();
    if (gdl_platform_init() != 0)
        return 1;
    gdl_ls_step("platform up", ls_t0);
#if defined(GDL_GAME) && defined(__SWITCH__)
    gdl_nx_cpu_boost();
#endif
    /* GDL_FRAME_US=34000: the fixed clock at netplay's step without a
     * session, for a reference run to compare one with. */
    if (getenv("GDL_FRAME_US"))
        gdl_clock_set_frame_us(strtoull(getenv("GDL_FRAME_US"), NULL, 10));
    /* The start screen (Play, or a LAN game to host or join) and GDL_NET's
     * lobby, before the game's first frame (docs/netplay.md). */
#ifdef GDL_GAME
    gdl_start_screen();
#else
    gdl_net_start();
#endif
#ifdef GDL_GAME
    {
        /* The game's own main loop; a function it reaches without C stops
         * it from its stub (src/game/stub_log.c). */
        static char *game_argv[] = {"gdl", NULL};
        int rc;
        printf("gdl: starting the game\n");
        fflush(stdout);
        rc = gdl_game_main(1, game_argv);
        printf("gdl: the game returned %d after %llu frames\n", rc,
               (unsigned long long)gdl_clock_frame());
        gdl_platform_shutdown();
#ifdef __ANDROID__
        /* SDLActivity would keep the process (and the game's state) for
         * the next start; a fresh one each time, as on the PC. */
        exit(rc);
#endif
        return rc;
    }
#else
    while (gdl_platform_poll()) {
        gdl_platform_end_frame();
        if (gdl_config.max_frames && gdl_clock_frame() >= (uint64_t)gdl_config.max_frames)
            break;
    }
    /* ctest and ci.py read this line; the pointer size shows the Win32
     * reference build really is 32-bit. */
    printf("gdl: %llu frames, clock %llu us%s, %u-bit\n", (unsigned long long)gdl_clock_frame(),
           (unsigned long long)gdl_clock_us(), gdl_config.fixed_clock ? " (fixed)" : "",
           (unsigned)(sizeof(void *) * 8));
    gdl_platform_shutdown();
    return 0;
#endif
}
