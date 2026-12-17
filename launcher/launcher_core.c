/* The launcher's jobs (launcher_core.h). */
#include "launcher_core.h"

#include "gdl_disc_find.h"
#include "gdl_platform.h"
#include "gdl_portable.h"
#include "xapi_internal.h"

#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define SEP "\\"
#define GL_CALL __stdcall
#else
#define SEP "/"
#define GL_CALL
#endif
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#endif
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

static char exe_dir[1024], root[1024], disc[1024], image[1024], game[1024];
/* lc_play set GDL_USER_DIR for the game (portable mode). */
static int portable_env_ours;

static int exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        fclose(f);
    return f != NULL;
}

/* dir without its last component; 0 at the top. */
static int up(char *dir)
{
    size_t n = strlen(dir);

    while (n > 0 && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
        dir[--n] = 0;
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
        n--;
    if (n <= 1)
        return 0;
    dir[n - 1] = 0;
    return 1;
}

const char *lc_exe_dir(void)
{
#ifdef __APPLE__
    /* The executable's own folder: in an app bundle SDL's base path is
     * Contents/Resources, and the game is next to the launcher in
     * Contents/MacOS (docs/macos.md). */
    if (!exe_dir[0]) {
        char raw[PATH_MAX], real[PATH_MAX];
        uint32_t n = sizeof raw;
        if (_NSGetExecutablePath(raw, &n) == 0 && realpath(raw, real)) {
            snprintf(exe_dir, sizeof exe_dir, "%s", real);
            up(exe_dir);
        }
    }
#endif
    if (!exe_dir[0]) {
        char *b = SDL_GetBasePath();
        size_t n;
        snprintf(exe_dir, sizeof exe_dir, "%s", b ? b : ".");
        SDL_free(b);
        /* Without its trailing separator. */
        n = strlen(exe_dir);
        while (n > 1 && (exe_dir[n - 1] == '/' || exe_dir[n - 1] == '\\'))
            exe_dir[--n] = 0;
    }
    return exe_dir;
}

const char *lc_root(void)
{
    if (!root[0]) {
        char dir[1024], probe[1100];
        int i;
        snprintf(dir, sizeof dir, "%s", lc_exe_dir());
        snprintf(root, sizeof root, "%s", dir);
        for (i = 0; i < 6; i++) {
            snprintf(probe, sizeof probe, "%s" SEP "play.bat", dir);
            if (exists(probe)) {
                snprintf(root, sizeof root, "%s", dir);
                break;
            }
            if (!up(dir))
                break;
        }
    }
    return root;
}

const char *lc_app_bundle(void)
{
#ifdef __APPLE__
    /* <name>.app/Contents/MacOS/gdl-launcher: the bundle's own folder. */
    static char app[1024];
    const char *d = lc_exe_dir();
    size_t n = strlen(d);
    const char *tail = "/Contents/MacOS";

    if (!app[0] && n > strlen(tail) && !strcmp(d + n - strlen(tail), tail)) {
        snprintf(app, sizeof app, "%.*s", (int)(n - strlen(tail)), d);
        if (strlen(app) < 4 || strcmp(app + strlen(app) - 4, ".app") != 0)
            app[0] = 0;
    }
    return app;
#else
    return "";
#endif
}

/* Where a player puts their disc: next to the launcher, or on a Mac next to
 * the app (nothing goes inside a signed bundle). */
static const char *install_dir(void)
{
    static char dir[1024];

    if (gdl_app_folder(dir, sizeof dir, lc_exe_dir()))
        return dir;
    return lc_exe_dir();
}

/* An install keeps the game next to the launcher as the Switch keeps it in
 * sdmc:/switch/gdl: the extracted files in disc\, or the disc image as
 * gdl.iso. A checkout keeps the files in assets\disc. */
static int has_xbe(const char *dir)
{
    char probe[1100];

    /* Default.xbe as well off Windows (gdl_disc_find.h). */
    return gdl_find_ci(probe, sizeof probe, dir, "default.xbe");
}

const char *lc_disc_dir(void)
{
    const char *env = getenv("GDL_DISC_DIR");

    if (env && *env) {
        snprintf(disc, sizeof disc, "%s", env);
        return disc;
    }
    snprintf(disc, sizeof disc, "%s" SEP "disc", install_dir());
    /* A checkout (play.bat above the launcher) keeps them in assets\disc. */
    if (!has_xbe(disc) && strcmp(lc_root(), lc_exe_dir()) != 0)
        snprintf(disc, sizeof disc, "%s" SEP "assets" SEP "disc", lc_root());
    return disc;
}

const char *lc_disc_image(void)
{
    const char *env = getenv("GDL_DISC_IMAGE");

    if (env && *env) {
        snprintf(image, sizeof image, "%s", env);
        if (!exists(image))
            image[0] = 0;
    } else if (!gdl_find_ci(image, sizeof image, install_dir(), "gdl.iso")) {
        image[0] = 0;
    }
    return image;
}

int lc_has_disc_dir(void)
{
    return has_xbe(lc_disc_dir());
}

int lc_has_disc(void)
{
    return lc_has_disc_dir() || lc_disc_image()[0];
}

/* xiso.c's one call into the game's host layer (hostfs.c there). */
int gdl_host_seek(FILE *f, int64_t pos)
{
#ifdef _MSC_VER
    return _fseeki64(f, pos, SEEK_SET);
#else
    return fseeko(f, (off_t)pos, SEEK_SET);
#endif
}

int lc_image_ok(const char *path)
{
    GdlXiso iso;
    GdlXisoEntry e;
    int ok;

    if (!path || !*path || gdl_xiso_open(&iso, path) != 0)
        return 0;
    ok = gdl_xiso_lookup(&iso, "default.xbe", &e) == 0 && !(e.attributes & GDL_XISO_ATTR_DIRECTORY) && e.size > 0;
    gdl_xiso_close(&iso);
    return ok;
}

const char *lc_disc_where(void)
{
    return lc_has_disc_dir() || !lc_disc_image()[0] ? lc_disc_dir() : lc_disc_image();
}

const char *lc_hd_disc(void)
{
    if (lc_has_disc_dir())
        return lc_disc_dir();
    return lc_image_ok(lc_disc_image()) ? lc_disc_image() : "";
}

int lc_disc_video_only(void)
{
    char dir[1100];

    if (lc_has_disc())
        return 0;
    snprintf(dir, sizeof dir, "%s" SEP "disc", install_dir());
    return gdl_disc_video_only(lc_disc_dir()) || gdl_disc_video_only(dir);
}

const char *lc_disc_help(void)
{
    static char help[1400];

    /* LU issue #2: a PC's DVD drive reads an Xbox disc's video part only. */
    if (lc_disc_video_only()) {
        snprintf(help, sizeof help,
                 "The disc folder holds only VIDEO_TS. That's the disc's small video part, the only part a PC's "
                 "DVD drive can read, and the game isn't in it. The game needs a full image of your disc, made "
                 "on an Xbox or a drive made for dumping Xbox discs: put it next to "
#ifdef __linux__
                 "gdl-launcher"
#elif defined(__APPLE__)
                 "Legacy Unbound"
#else
                 "gdl-launcher.exe"
#endif
                 " as gdl.iso (%s" SEP "gdl.iso).",
                 install_dir());
        return help;
    }
    snprintf(help, sizeof help,
#ifdef __linux__
             "Put your own disc image next to gdl-launcher as gdl.iso"
#elif defined(__APPLE__)
             "Put your own disc image next to Legacy Unbound as gdl.iso"
#else
             "Put your own disc image next to gdl-launcher.exe as gdl.iso"
#endif
             " (%s" SEP "gdl.iso), or the files "
             "extracted from it in a folder named disc there.",
             install_dir());
    return help;
}

const char *lc_game_exe(void)
{
    const char *env = getenv("GDL_EXE");
    const char *tries[4] = {"%s" SEP "boot" SEP "gdlboot.exe", "%s" SEP "gdlboot.exe",
                            "%s" SEP "build" SEP "w32" SEP "boot" SEP "gdlboot.exe",
                            "%s" SEP "build" SEP "ci-Win32" SEP "boot" SEP "gdlboot.exe"};
    int i;

    game[0] = 0;
    if (env && *env) {
        snprintf(game, sizeof game, "%s", env);
        return exists(game) ? game : (game[0] = 0, game);
    }
#ifdef _WIN32
    /* A release install: gdl.exe (the 64-bit game build, docs/pc64.md) next
     * to the launcher. A build folder keeps its gdl.exe a level down. */
    snprintf(game, sizeof game, "%s" SEP "gdl.exe", lc_exe_dir());
    if (exists(game))
        return game;
#elif defined(__linux__) || defined(__APPLE__)
    /* The Linux folder build (docs/linux.md): gdl next to the launcher, as
     * both are in a build folder and in package_linux.py's folder. On a
     * Mac, the same in a build folder and in the app's Contents/MacOS. */
    snprintf(game, sizeof game, "%s" SEP "gdl", lc_exe_dir());
    if (exists(game))
        return game;
#endif
    for (i = 0; i < 4; i++) {
        snprintf(game, sizeof game, tries[i], i < 2 ? lc_exe_dir() : lc_root());
        if (exists(game))
            return game;
    }
    game[0] = 0;
    return game;
}

double lc_vsync_fps(int hz)
{
    int n;
    double period;

    if (hz <= 0)
        return 0.0;
    n = (34 * hz + 500) / 1000;
    if (n < 1)
        n = 1;
    period = 1e6 * n / hz;
    if (period < 34000.0 * 0.97 || period > 34000.0 * 1.03)
        return 0.0;
    return 1e6 / period;
}

void lc_hardware(LcHardware *hw, int probe_gpu, int typical)
{
    SDL_DisplayMode mode;

    memset(hw, 0, sizeof *hw);
    if (typical) {
        snprintf(hw->renderer, sizeof hw->renderer, "a typical graphics card");
        hw->screen_w = 1920;
        hw->screen_h = 1080;
        hw->hz = 60;
        return;
    }
    if (SDL_GetDesktopDisplayMode(0, &mode) == 0) {
        hw->screen_w = mode.w;
        hw->screen_h = mode.h;
        hw->hz = mode.refresh_rate;
    }
#ifdef _WIN32
    {
        /* Real pixels: SDL's size is after display scaling. */
        DEVMODEA dm;
        memset(&dm, 0, sizeof dm);
        dm.dmSize = sizeof dm;
        if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm)) {
            hw->screen_w = (int)dm.dmPelsWidth;
            hw->screen_h = (int)dm.dmPelsHeight;
            if (dm.dmDisplayFrequency > 1)
                hw->hz = (int)dm.dmDisplayFrequency;
        }
    }
#endif
    if (probe_gpu) {
        SDL_Window *w = SDL_CreateWindow("", 0, 0, 16, 16,
                                         SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | SDL_WINDOW_ALLOW_HIGHDPI);
        SDL_GLContext ctx = w ? SDL_GL_CreateContext(w) : NULL;
#ifdef __APPLE__
        if (w) {
            /* Real pixels: a Retina Mac's display mode is in points, as
             * many as the window's own drawable has per point. */
            int ww = 0, wh = 0, dw = 0, dh = 0;
            SDL_GetWindowSize(w, &ww, &wh);
            SDL_GL_GetDrawableSize(w, &dw, &dh);
            if (ww > 0 && wh > 0 && dw > ww && dh > wh) {
                hw->screen_w = (int)((long long)hw->screen_w * dw / ww);
                hw->screen_h = (int)((long long)hw->screen_h * dh / wh);
            }
        }
#endif
        if (ctx) {
            typedef const unsigned char *(GL_CALL * GetString)(unsigned);
            GetString get = (GetString)SDL_GL_GetProcAddress("glGetString");
            const unsigned char *r = get ? get(0x1F01 /* GL_RENDERER */) : NULL;
            if (r)
                snprintf(hw->renderer, sizeof hw->renderer, "%s", (const char *)r);
            SDL_GL_DeleteContext(ctx);
        }
        if (w)
            SDL_DestroyWindow(w);
    }
}

/* The last run's log becomes previous-run.log before a new run writes
 * last-run.log, so a report after a crash still has it (docs/report.md). */
static void keep_last_log(const char *dir, const char *log_path)
{
    char prev[1100];

    snprintf(prev, sizeof prev, "%s" SEP "previous-run.log", dir);
    if (exists(log_path)) {
        remove(prev);
        rename(log_path, prev);
    }
}

int lc_play(char *err, int errsz, int wait, int *exit_code)
{
    const char *exe = lc_game_exe();

    if (exit_code)
        *exit_code = 0;
    if (!lc_has_disc()) {
        snprintf(err, (size_t)errsz, "The game files weren't found. %s", lc_disc_help());
        return -1;
    }
    /* Any file named gdl.iso passed, and the game then stopped at its own
     * Play with no word on a Mac (v0.9.0): look inside it first. */
    if (!lc_has_disc_dir() && !lc_image_ok(lc_disc_image())) {
        snprintf(err, (size_t)errsz,
                 "%s isn't an Xbox disc image with the game on it, or it's damaged. Use an image of the US "
                 "Xbox release (a .iso, not a .cso, .chd or archive), or the files extracted from it in a "
                 "folder named disc next to it.",
                 lc_disc_image());
        return -1;
    }
    if (!exe[0]) {
#ifdef __APPLE__
        snprintf(err, (size_t)errsz,
                 "gdl isn't next to gdl-launcher. Download the app again from the release, or "
                 "build the game (docs/macos.md).");
#elif defined(__linux__)
        snprintf(err, (size_t)errsz,
                 "gdl isn't next to gdl-launcher. Download it from the same release, or "
                 "build the game (docs/linux.md).");
#else
        snprintf(err, (size_t)errsz,
                 "gdl.exe isn't next to gdl-launcher.exe. Download it from the same release, or "
                 "build the game (docs/build.md).");
#endif
        return -1;
    }
    {
        /* Portable mode: the game gets the launcher's folder by name, so the
         * two agree even when they aren't side by side (a build folder). */
        char pd[1024];
        int on = !lc_portable_locked() && gdl_portable_dir(pd, sizeof pd);
#ifdef _WIN32
        if (on || portable_env_ours)
            _putenv_s("GDL_USER_DIR", on ? pd : ""); /* "" removes it */
#else
        if (on)
            setenv("GDL_USER_DIR", pd, 1);
        else if (portable_env_ours)
            unsetenv("GDL_USER_DIR");
#endif
        portable_env_ours = on;
    }
#ifdef _WIN32
    {
        char cmd[1100], log_path[1100], dir[1024];
        const char *cfg;
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        HANDLE log = INVALID_HANDLE_VALUE;
        static const char *const clear[] = {"GDL_HEADLESS", "GDL_FRAMES", "GDL_FIXED_CLOCK", "GDL_PAD_SCRIPT",
                                            "GDL_SHOT"};
        int i;

        /* A player's run, as play.bat sets it up. */
        for (i = 0; i < 5; i++)
            SetEnvironmentVariableA(clear[i], NULL);
        /* The extracted files if there are any, else the disc image. */
        if (lc_has_disc_dir()) {
            SetEnvironmentVariableA("GDL_DISC_DIR", lc_disc_dir());
            SetEnvironmentVariableA("GDL_DISC_IMAGE", NULL);
        } else {
            SetEnvironmentVariableA("GDL_DISC_IMAGE", lc_disc_image());
            SetEnvironmentVariableA("GDL_DISC_DIR", NULL);
        }
        SetEnvironmentVariableA("GDL_FROM_LAUNCHER", "1");
        cfg = gdl_config_path();
        if (cfg && *cfg) {
            snprintf(dir, sizeof dir, "%s", cfg);
            up(dir);
            snprintf(log_path, sizeof log_path, "%s" SEP "last-run.log", dir);
            keep_last_log(dir, log_path);
            log = CreateFileA(log_path, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
        }
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        if (log != INVALID_HANDLE_VALUE) {
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = si.hStdError = log;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        }
        snprintf(cmd, sizeof cmd, "\"%s\"", exe);
        snprintf(dir, sizeof dir, "%s", exe);
        up(dir);
        if (!CreateProcessA(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, dir, &si, &pi)) {
            snprintf(err, (size_t)errsz, "Windows couldn't start %s (error %lu).", exe, GetLastError());
            if (log != INVALID_HANDLE_VALUE)
                CloseHandle(log);
            return -1;
        }
        if (wait) {
            DWORD code = 0;
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
            if (exit_code)
                *exit_code = (int)code;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (log != INVALID_HANDLE_VALUE)
            CloseHandle(log);
        return 0;
    }
#elif defined(__linux__)
    {
        char log_path[1100], dir[1024];
        const char *cfg;
        static const char *const clear[] = {"GDL_HEADLESS", "GDL_FRAMES", "GDL_FIXED_CLOCK", "GDL_PAD_SCRIPT",
                                            "GDL_SHOT"};
        pid_t pid;
        int i;

        /* A player's run, as on Windows above. */
        for (i = 0; i < 5; i++)
            unsetenv(clear[i]);
        if (lc_has_disc_dir()) {
            setenv("GDL_DISC_DIR", lc_disc_dir(), 1);
            unsetenv("GDL_DISC_IMAGE");
        } else {
            setenv("GDL_DISC_IMAGE", lc_disc_image(), 1);
            unsetenv("GDL_DISC_DIR");
        }
        setenv("GDL_FROM_LAUNCHER", "1", 1);
        log_path[0] = 0;
        cfg = gdl_config_path();
        if (cfg && *cfg) {
            snprintf(dir, sizeof dir, "%s", cfg);
            up(dir);
            snprintf(log_path, sizeof log_path, "%s" SEP "last-run.log", dir);
            keep_last_log(dir, log_path);
        }
        snprintf(dir, sizeof dir, "%s", exe);
        up(dir);
        pid = fork();
        if (pid < 0) {
            snprintf(err, (size_t)errsz, "Couldn't start %s (%s).", exe, strerror(errno));
            return -1;
        }
        if (pid == 0) {
            if (log_path[0]) {
                int fd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (fd >= 0) {
                    dup2(fd, 1);
                    dup2(fd, 2);
                    if (fd > 2)
                        close(fd);
                }
            }
            if (chdir(dir) == 0)
                execl(exe, exe, (char *)NULL);
            _exit(127);
        }
        /* Without wait the GUI quits right after; the game carries on. */
        if (wait) {
            int status = 0;
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            if (exit_code)
                *exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        return 0;
    }
#elif defined(__APPLE__)
    {
        /* As on Linux, with posix_spawn. In the app the game runs in the
         * settings folder (its run files land in the current folder, and
         * nothing may be written inside the signed bundle). */
        char log_path[1100], dir[1024];
        const char *cfg;
        static const char *const clear[] = {"GDL_HEADLESS", "GDL_FRAMES", "GDL_FIXED_CLOCK", "GDL_PAD_SCRIPT",
                                            "GDL_SHOT"};
        posix_spawn_file_actions_t fa;
        char *argv[2];
        pid_t pid;
        int i, rc;

        for (i = 0; i < 5; i++)
            unsetenv(clear[i]);
        if (lc_has_disc_dir()) {
            setenv("GDL_DISC_DIR", lc_disc_dir(), 1);
            unsetenv("GDL_DISC_IMAGE");
        } else {
            setenv("GDL_DISC_IMAGE", lc_disc_image(), 1);
            unsetenv("GDL_DISC_DIR");
        }
        setenv("GDL_FROM_LAUNCHER", "1", 1);
        log_path[0] = 0;
        cfg = gdl_config_path();
        if (cfg && *cfg) {
            snprintf(dir, sizeof dir, "%s", cfg);
            up(dir);
            snprintf(log_path, sizeof log_path, "%s" SEP "last-run.log", dir);
            keep_last_log(dir, log_path);
        }
        if (lc_app_bundle()[0] && lc_user_dir()[0]) {
            snprintf(dir, sizeof dir, "%s", lc_user_dir());
        } else {
            snprintf(dir, sizeof dir, "%s", exe);
            up(dir);
        }
        posix_spawn_file_actions_init(&fa);
        if (log_path[0]) {
            posix_spawn_file_actions_addopen(&fa, 1, log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            posix_spawn_file_actions_adddup2(&fa, 1, 2);
        }
        /* The _np name: posix_spawn_file_actions_addchdir is macOS 26 on,
         * and the app runs from macOS 13. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        posix_spawn_file_actions_addchdir_np(&fa, dir);
#pragma clang diagnostic pop
        argv[0] = (char *)exe;
        argv[1] = NULL;
        rc = posix_spawn(&pid, exe, &fa, NULL, argv, environ);
        posix_spawn_file_actions_destroy(&fa);
        if (rc != 0) {
            snprintf(err, (size_t)errsz, "Couldn't start %s (%s).", exe, strerror(rc));
            return -1;
        }
        if (wait) {
            int status = 0;
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
                ;
            if (exit_code)
                *exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        return 0;
    }
#else
    (void)wait;
    snprintf(err, (size_t)errsz, "The game runs on Windows only for now (the boot path, docs/boot.md).");
    return -1;
#endif
}

/* ---- HD textures (docs/hd-textures.md) ---- */

const char *lc_user_dir(void)
{
    static char dir[1024];
    size_t n;

    snprintf(dir, sizeof dir, "%s", gdl_config_path());
    n = strlen(dir);
    while (n > 0 && dir[n - 1] != '/' && dir[n - 1] != '\\')
        n--;
    while (n > 0 && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
        n--;
    dir[n] = 0;
    return dir;
}

const char *lc_upscaler_dir(void)
{
    static char dir[1100];
    const char *env = getenv("GDL_UPSCALER_DIR");

    if (env && *env)
        snprintf(dir, sizeof dir, "%s", env);
    else if (lc_app_bundle()[0])
        /* Never inside the app: that breaks its signature, an update
         * replaces it, and a translocated app is read-only. */
        snprintf(dir, sizeof dir, "%s" SEP "upscaler", lc_user_dir());
    else
        snprintf(dir, sizeof dir, "%s" SEP "upscaler", lc_exe_dir());
    return dir;
}

const char *lc_hd_work_dir(void)
{
    static char dir[1100];

    snprintf(dir, sizeof dir, "%s" SEP "hd-textures-work", lc_user_dir());
    return dir;
}

const char *lc_hd_pack(int nx)
{
    static char path[2][1100];

    if (nx)
        snprintf(path[1], sizeof path[1], "%s" SEP "switch-sd" SEP "switch" SEP "gdl" SEP "hd-textures.gtp",
                 lc_user_dir());
    else
        snprintf(path[0], sizeof path[0], "%s" SEP "hd-textures.gtp", lc_user_dir());
    return path[nx ? 1 : 0];
}

/* ---- Portable mode (gdl_portable.h) ---- */

int lc_portable_locked(void)
{
    const char *u = getenv("GDL_USER_DIR");
    /* GDL_USER_DIR from outside wins over portable mode; lc_play's own
     * doesn't count. */
    return u && *u && !portable_env_ours;
}

int lc_portable_on(void)
{
    char d[1024];
    return !lc_portable_locked() && gdl_portable_dir(d, sizeof d);
}

const char *lc_portable_game_dir(void)
{
    static char d[1024];
    if (!gdl_portable_game_dir(d, sizeof d))
        d[0] = 0;
    return d;
}

static int is_dir(const char *p)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat s;
    return stat(p, &s) == 0 && S_ISDIR(s.st_mode);
#endif
}

static int make_dir(const char *p)
{
#ifdef _WIN32
    CreateDirectoryA(p, NULL);
#else
    mkdir(p, 0755);
#endif
    return is_dir(p) ? 0 : -1;
}

static int copy_file(const char *from, const char *to)
{
    char buf[65536];
    size_t n;
    int ok = 1;
    FILE *in = fopen(from, "rb"), *out;

    if (!in)
        return -1;
    out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    ok = ok && !ferror(in);
    fclose(in);
    ok = fclose(out) == 0 && ok;
    return ok ? 0 : -1;
}

/* Folders a copy leaves out: rebuilt or downloaded again when needed, and
 * big (docs/hd-textures.md). */
static int skipped(const char *name)
{
    return !strcmp(name, "hd-textures-work") || !strcmp(name, "upscaler") || !strcmp(name, ".") ||
           !strcmp(name, "..");
}

/* Every file and folder of from into to (made), but for skipped ones; a
 * file already in to is left as it is. *files counts the files copied. */
static int copy_tree(const char *from, const char *to, int *files)
{
    char a[1100], b[1100];
    int rc = 0;

    if (make_dir(to) != 0)
        return -1;
#ifdef _WIN32
    {
        WIN32_FIND_DATAA fd;
        HANDLE h;
        snprintf(a, sizeof a, "%s" SEP "*", from);
        h = FindFirstFileA(a, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        do {
            const char *name = fd.cFileName;
            if (skipped(name))
                continue;
            snprintf(a, sizeof a, "%s" SEP "%s", from, name);
            snprintf(b, sizeof b, "%s" SEP "%s", to, name);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                rc |= copy_tree(a, b, files);
            else if (!exists(b))
                rc |= copy_file(a, b) == 0 ? (++*files, 0) : -1;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR *d = opendir(from);
        struct dirent *e;
        if (!d)
            return 0;
        while ((e = readdir(d)) != NULL) {
            if (skipped(e->d_name))
                continue;
            snprintf(a, sizeof a, "%s" SEP "%s", from, e->d_name);
            snprintf(b, sizeof b, "%s" SEP "%s", to, e->d_name);
            if (is_dir(a))
                rc |= copy_tree(a, b, files);
            else if (!exists(b))
                rc |= copy_file(a, b) == 0 ? (++*files, 0) : -1;
        }
        closedir(d);
    }
#endif
    return rc;
}

static int has_settings(const char *dir)
{
    char p[1100];
    snprintf(p, sizeof p, "%s" SEP "gdl.ini", dir);
    return exists(p);
}

static int same_dir(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a == '\\' ? '/' : *a, y = *b == '\\' ? '/' : *b;
#ifdef _WIN32
        x = (char)tolower((unsigned char)x);
        y = (char)tolower((unsigned char)y);
#endif
        if (x != y)
            return 0;
    }
    while (*a == '/' || *a == '\\')
        a++;
    while (*b == '/' || *b == '\\')
        b++;
    return !*a && !*b;
}

int lc_portable_set(int on, char *msg, int msgsz)
{
    char game[1024], marker[1100], portable[1100], from[1100], to[1100], probe[1200];
    char *pref;
    int files = 0, copied, rc;
    FILE *f;

    msg[0] = 0;
    if (lc_portable_locked()) {
        snprintf(msg, (size_t)msgsz, "GDL_USER_DIR is set, so the game uses %s whatever this says.",
                 getenv("GDL_USER_DIR"));
        return -1;
    }
    if (!gdl_portable_game_dir(game, sizeof game)) {
        snprintf(msg, (size_t)msgsz, "The game's own folder couldn't be found.");
        return -1;
    }
    snprintf(marker, sizeof marker, "%s" SEP GDL_PORTABLE_MARKER, game);
    snprintf(portable, sizeof portable, "%s" SEP GDL_PORTABLE_FOLDER, game);
    pref = SDL_GetPrefPath("gdl-port", "gdl");
    snprintf(from, sizeof from, "%s", lc_user_dir());
    if (on) {
        snprintf(to, sizeof to, "%s", portable);
    } else {
        snprintf(to, sizeof to, "%s", pref ? pref : "");
        {
            size_t n = strlen(to);
            while (n > 1 && (to[n - 1] == '/' || to[n - 1] == '\\'))
                to[--n] = 0;
        }
    }
    SDL_free(pref);
    if (!to[0]) {
        snprintf(msg, (size_t)msgsz, "The per-user folder couldn't be found.");
        return -1;
    }
    if (on == lc_portable_on()) {
        snprintf(msg, (size_t)msgsz, "Already using %s.", from);
        return 0;
    }
    /* 1. The new folder, and a test that it can be written. */
    snprintf(probe, sizeof probe, "%s" SEP ".write-test", to);
    if (make_dir(to) != 0 || !(f = fopen(probe, "wb")) || (fclose(f), remove(probe)) != 0) {
        snprintf(msg, (size_t)msgsz,
                 on ? "%s can't be written to, so nothing was changed. Move the game to a folder you own "
                      "(not Program Files or a read-only drive) and try again."
                    : "%s can't be written to, so nothing was changed.",
                 on ? game : to);
        return -1;
    }
    /* 2. The files there now, unless the new folder has settings of its
     *    own already: then that folder's are used and neither is changed.
     *    A copy, never a move: the old folder stays as it was. */
    copied = 0;
    if (from[0] && !same_dir(from, to) && !has_settings(to)) {
        if (copy_tree(from, to, &files) != 0) {
            snprintf(msg, (size_t)msgsz,
                     "Some files couldn't be copied from %s to %s, so nothing was switched. Close the game "
                     "if it is running and try again.",
                     from, to);
            return -1;
        }
        copied = 1;
    }
    /* 3. The marker on or off. */
    if (on) {
        f = fopen(marker, "w");
        rc = f ? 0 : -1;
        if (f) {
            fputs("Portable mode: Legacy Unbound keeps its settings, saves, HD pack and logs in the\n"
                  "user-data folder next to this file. Delete this file (or switch it off in the\n"
                  "launcher's Graphics page) to go back to the per-user folder.\n",
                  f);
            rc = fclose(f) == 0 ? 0 : -1;
        }
    } else {
        rc = remove(marker) == 0 || !exists(marker) ? 0 : -1;
    }
    if (rc != 0) {
        snprintf(msg, (size_t)msgsz, on ? "%s couldn't be written, so nothing was switched."
                                        : "%s couldn't be removed, so nothing was switched.",
                 marker);
        return -1;
    }
    gdl_config_load();
    if (copied)
        snprintf(msg, (size_t)msgsz, "Now using %s. %d file%s copied there from %s, which is left as it was.",
                 to, files, files == 1 ? " was" : "s were", from);
    else if (!same_dir(from, to))
        snprintf(msg, (size_t)msgsz, "Now using %s, which already had settings; %s is left as it was.", to,
                 from);
    else
        snprintf(msg, (size_t)msgsz, "Now using %s.", to);
    return 0;
}
