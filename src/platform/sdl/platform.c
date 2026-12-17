#include "gdl_gamescope.h"
#include "gdl_loadstats.h"
#include "gdl_platform.h"
#include "gdl_net.h"
#include "gdl_rt.h"

#include <SDL.h>
#ifdef __APPLE__
#include <SDL_syswm.h>
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __SWITCH__
#include "../switch/nx_platform.h"
#endif
#ifdef __APPLE__
/* mac_vsync.c */
int gdl_mac_vsync_start(SDL_Window *win);
void gdl_mac_vsync_stop(void);
#endif

static SDL_Window *window;
static SDL_GLContext gl_context;
static SDL_AudioDeviceID audio_device;
static GdlHostStatus host;
static int fullscreen;
static int window_w, window_h; /* the windowed size to go back to */

static void SDLCALL audio_callback(void *user, Uint8 *stream, int len)
{
    (void)user;
    /* The DirectSound layer (src/platform/xdk/audio) mixes. */
    gdl_audio_mix(stream, len);
    /* The player's master volume, after the game's own mix. */
    if (gdl_config.volume < 100) {
        Sint16 *s = (Sint16 *)stream;
        int i, n = len / 2, v = gdl_config.volume * 256 / 100;
        for (i = 0; i < n; i++)
            s[i] = (Sint16)(s[i] * v / 256);
    }
}

static void open_audio(void)
{
    SDL_AudioSpec want, have;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "gdl: no audio: %s\n", SDL_GetError());
        return;
    }
    SDL_zero(want);
    want.freq = 48000; /* the MCPX mixes at 48 kHz */
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = audio_callback;
    audio_device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audio_device == 0) {
        fprintf(stderr, "gdl: no audio device: %s\n", SDL_GetError());
        return;
    }
    SDL_PauseAudioDevice(audio_device, 0);
}

/* With no size set: the largest whole multiple of 640x480 that fits in the
 * desktop's usable area with some room to spare, at least 640x480. */
static void default_window_size(int *w, int *h)
{
    SDL_Rect r;
    int n = 1;

    if (SDL_GetDisplayUsableBounds(0, &r) == 0)
        while (640 * (n + 1) <= r.w * 9 / 10 && 480 * (n + 1) <= r.h * 9 / 10)
            n++;
    *w = 640 * n;
    *h = 480 * n;
}

#ifdef __ANDROID__
/* Leaving the app (Home, the app switcher, the screen going off): SDL backs
 * up the GL context the main thread holds and lets go of the window's EGL
 * surface, and on the way back makes a new surface current with it, again
 * on the main thread (SDL_androidevents.c). With GDL_RENDER_THREAD the
 * render thread holds the context, so SDL backed up nothing and the render
 * thread went on drawing into the old, destroyed surface: a black screen
 * with the game still running (Legacy-Unbound issue 4). The context comes
 * back to the main thread here first; SDL sends this event from the main
 * thread's event pump, before its backup, and watchers run as it is sent.
 * It stays there while in the background: the backup comes a pump or two
 * later, and a frame end in between would hand the context straight back.
 * SDL sends DIDENTERFOREGROUND from the pump that then restores the
 * context with the new surface, so the first frame end after it engages
 * the render thread again, whose SDL_GL_MakeCurrent picks up that surface. */
static int android_background;

static int SDLCALL android_lifecycle(void *data, SDL_Event *ev)
{
    (void)data;
    if (ev->type == SDL_APP_WILLENTERBACKGROUND) {
        printf("gdl: app in the background\n");
        fflush(stdout);
        android_background = 1;
        if (!gdl_rt_here())
            gdl_rt_release();
    } else if (ev->type == SDL_APP_DIDENTERFOREGROUND) {
        android_background = 0;
        printf("gdl: app in the foreground\n");
        fflush(stdout);
    } else if (ev->type == SDL_RENDER_DEVICE_RESET) {
        /* SDL made a new context: the old one's textures are gone. */
        fprintf(stderr, "gdl: the GL context was lost while in the background\n");
    }
    return 1;
}
#endif

static int open_window(void)
{
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE;
    int w = gdl_config.width, h = gdl_config.height;
    const char *whole_screen = NULL;

#ifdef __SWITCH__
    /* The whole screen, at the mode the console starts in; docking
     * resizes it (handle_host). */
    gdl_nx_screen_size(&w, &h);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    /* gamescope (the Steam Deck's Game Mode) shows one app on the whole
     * screen and scales a smaller window up: desktop fullscreen at the
     * display's size there, and on the Deck's own screen, unless the
     * settings ask for a size or GDL_FULLSCREEN is set (gdl_gamescope.h).
     * Not written to gdl.ini. */
    if (!gdl_config.headless && !gdl_config.fullscreen && w <= 0 && h <= 0 &&
        !(getenv("GDL_FULLSCREEN") && *getenv("GDL_FULLSCREEN")))
        whole_screen = gdl_gamescope();
    if (whole_screen) {
        SDL_Rect r;
        if (SDL_GetDisplayBounds(0, &r) == 0 && r.w > 0 && r.h > 0) {
            w = r.w;
            h = r.h;
        }
    }
#endif
#ifdef __ANDROID__
    /* Phones and handhelds (docs/android.md): the whole screen, in the
     * device's normal landscape (SDLActivity maps "LandscapeLeft" to
     * SCREEN_ORIENTATION_LANDSCAPE; GameActivity.setOrientationBis holds it
     * there anyway). Both names would be sensor landscape, which ignores
     * rotation lock and turned the Ayn Thor upside down. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft");
    /* Back (which many handhelds also send for a pad's B) reaches the
     * game as a key instead of closing the activity. */
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    flags &= ~(Uint32)SDL_WINDOW_RESIZABLE;
#endif
    if (gdl_config.headless)
        flags |= SDL_WINDOW_HIDDEN;
    if (w <= 0 || h <= 0)
        default_window_size(&w, &h);
    window_w = w;
    window_h = h;
#ifdef GDL_GLES
    /* Android (docs/android.md): OpenGL ES 3.2, and 8-bit color, where
     * SDL would otherwise take the first EGL config (often RGB565). */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    window = SDL_CreateWindow("Legacy Unbound", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              w, h, flags);
    if (!window) {
        fprintf(stderr, "gdl: no window: %s\n", SDL_GetError());
        return -1;
    }
    SDL_SetWindowMinimumSize(window, 320, 240);
    gl_context = SDL_GL_CreateContext(window);
#ifdef GDL_GLES
    if (!gl_context) {
        /* ES 3.0 where 3.2 isn't there (the Android emulator on a Mac):
         * the renderer gets by with extensions or without (gl.c). */
        fprintf(stderr, "gdl: no OpenGL ES 3.2 context (%s); trying 3.0\n", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        gl_context = SDL_GL_CreateContext(window);
    }
#endif
    if (!gl_context) {
#ifdef GDL_GLES
        fprintf(stderr, "gdl: no OpenGL ES 3.2 context: %s\n", SDL_GetError());
#else
        fprintf(stderr, "gdl: no GL 3.3 core context: %s\n", SDL_GetError());
#endif
        return -1;
    }
#ifdef __ANDROID__
    SDL_AddEventWatch(android_lifecycle, NULL);
#endif
    /* Headless runs are paced by the fixed clock, not by vsync. */
    SDL_GL_SetSwapInterval(gdl_config.headless ? 0 : 1);
    if (gdl_config.fullscreen || whole_screen)
        gdl_platform_set_fullscreen(1);
    if (whole_screen) {
        SDL_GL_GetDrawableSize(window, &w, &h);
        fprintf(stderr, "gdl: %s: fullscreen at %dx%d\n", whole_screen, w, h);
    }
    return gdl_gl_init();
}

#ifdef __APPLE__
/* The NSWindow, for its own fullscreen (a Space of its own): the green
 * button, Cmd+Ctrl+F and the Window menu's item put the window there
 * without SDL's fullscreen flag. */
static id mac_nswindow(void)
{
    SDL_SysWMinfo wm;

    SDL_VERSION(&wm.version);
    if (!window || !SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_COCOA)
        return NULL;
    return (id)wm.info.cocoa.window;
}

static int mac_native_fullscreen(void)
{
    id w = mac_nswindow();
    unsigned long mask;

    if (!w)
        return 0;
    mask = ((unsigned long (*)(id, SEL))objc_msgSend)(w, sel_registerName("styleMask"));
    return (mask & (1ul << 14)) != 0; /* NSWindowStyleMaskFullScreen */
}

/* After each resize: take the window's own state, so the next toggle
 * leaves fullscreen and the pointer is hidden there as with the keys. */
static void mac_sync_fullscreen(void)
{
    int on;

    if (gdl_config.headless || (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP))
        return;
    on = mac_native_fullscreen();
    if (on == fullscreen)
        return;
    fullscreen = on;
    SDL_ShowCursor(on ? SDL_DISABLE : SDL_ENABLE);
    fprintf(stderr, "gdl: fullscreen %s (the Mac's own)\n", on ? "on" : "off");
}
#endif

void gdl_platform_set_fullscreen(int on)
{
    on = on != 0;
    if (!window || on == fullscreen)
        return;
    if (gdl_config.headless) {
        /* Never show anything: the hidden window takes the desktop's size,
         * which is what the renderer sees in real fullscreen. */
        SDL_Rect r;
        if (on && SDL_GetDisplayBounds(SDL_GetWindowDisplayIndex(window), &r) == 0)
            SDL_SetWindowSize(window, r.w, r.h);
        else if (!on)
            SDL_SetWindowSize(window, window_w, window_h);
#ifdef __APPLE__
    } else if (!on && mac_native_fullscreen() &&
               !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP)) {
        /* In the Mac's own fullscreen, which SDL doesn't know it is in. */
        id w = mac_nswindow();
        ((void (*)(id, SEL, id))objc_msgSend)(w, sel_registerName("toggleFullScreen:"), NULL);
#endif
    } else if (SDL_SetWindowFullscreen(window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) {
        fprintf(stderr, "gdl: fullscreen: %s\n", SDL_GetError());
        return;
    }
    fullscreen = on;
    if (!gdl_config.headless)
        SDL_ShowCursor(on ? SDL_DISABLE : SDL_ENABLE);
    {
        int w, h;
        SDL_GL_GetDrawableSize(window, &w, &h);
        fprintf(stderr, "gdl: fullscreen %s (%dx%d)\n", on ? "on" : "off", w, h);
    }
}

int gdl_platform_fullscreen(void)
{
    return fullscreen;
}

int gdl_platform_screen_height(void)
{
    SDL_Rect r;
    int h = 0, ww = 0, wh = 0, dw = 0, dh = 0;

    if (!window)
        return 0;
    SDL_GetWindowSize(window, &ww, &wh);
    SDL_GL_GetDrawableSize(window, &dw, &dh);
    if (SDL_GetDisplayBounds(SDL_GetWindowDisplayIndex(window), &r) == 0 && r.h > 0) {
        h = r.h;
        /* Points to pixels, as the window's own drawable has them. */
        if (wh > 0 && dh > wh)
            h = (int)((long long)h * dh / wh);
    }
    return dh > h ? dh : h;
}

uint64_t gdl_platform_set_vsync(int on)
{
    gdl_rt_release(); /* the swap interval is the context's */
    SDL_DisplayMode mode;
    uint64_t period = 0;
    int hz = 0, n = 0;

    if (!window || !gl_context)
        return 0;
    if (on && SDL_GetWindowDisplayMode(window, &mode) == 0)
        hz = mode.refresh_rate;
    if (hz > 0) {
        /* The vblanks closest to the game's 34 ms frame. */
        n = (34 * hz + 500) / 1000;
        if (n < 1)
            n = 1;
        period = 1000000u * (uint64_t)n / (uint64_t)hz;
        if (period < 34000u * 97 / 100 || period > 34000u * 103 / 100) {
            fprintf(stderr, "gdl: vsync off: %d Hz has no frame near the game's 29.4 fps\n", hz);
            period = 0;
        /* GDL_INTERPOLATE shows two pictures a frame (gl_d3d.c), the second
         * from the game's wait half way through it: half the interval. */
        } else if (SDL_GL_SetSwapInterval(gdl_config.interpolate && n > 1 ? n / 2 : n) != 0) {
            fprintf(stderr, "gdl: vsync off: swap interval %d: %s\n", n, SDL_GetError());
            period = 0;
        } else {
            fprintf(stderr, "gdl: vsync on: %d Hz, every %d vblanks (%.2f fps)\n", hz, n, 1e6 / period);
        }
    } else if (on) {
        fprintf(stderr, "gdl: vsync off: the display's refresh rate is unknown\n");
    }
    if (!period)
        SDL_GL_SetSwapInterval(0);
#ifdef __SWITCH__
    /* The frame clock lines frames up with the vblanks (timer.c), as a
     * swap here doesn't wait for one. */
    if (period)
        gdl_nx_vsync_start();
#endif
#ifdef __APPLE__
    /* The same from a display link (mac_vsync.c). */
    if (period)
        gdl_mac_vsync_start(window);
    else
        gdl_mac_vsync_stop();
#endif
    gdl_clock_set_vsync(period);
    return period;
}

int gdl_platform_init(void)
{
    if (gdl_config.headless) {
        /* Before SDL_Init: dummy audio, and no pads or haptics opened. */
        SDL_SetHint(SDL_HINT_AUDIODRIVER, "dummy");
#ifdef __APPLE__
        /* The hidden window's app takes no focus and has no Dock icon
         * (docs/macos.md). */
        SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
#endif
    }
#ifdef __ANDROID__
    /* Face buttons by position, as on the Switch (nx_init.c): SDL's own
     * Android mappings for Nintendo-style pads (8BitDo's, the Switch Pro
     * Controller) go by position only with this at 0, and its Switch
     * driver reads it too (docs/android.md, "Controllers"). */
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
#endif
    /* Alt+Tab out of fullscreen leaves the game where it is. */
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
#ifdef __APPLE__
    /* A swap after a resize updates the GL context on the main thread; from
     * the render thread SDL would wait for the main thread there, while the
     * main thread waits for the render thread's frame: any resize (the
     * fullscreen keys, the green button, dragging the window's edge) hung
     * the game. Asynchronously, the update lands on the main thread's next
     * event poll. */
    SDL_SetHint(SDL_HINT_MAC_OPENGL_ASYNC_DISPATCH, "1");
#endif
#ifdef __SWITCH__
    gdl_nx_applet_init();
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "gdl: SDL_Init: %s\n", SDL_GetError());
        if (!gdl_config.headless)
            return -1;
    } else if (open_window() != 0 && !gdl_config.headless) {
        return -1;
    }
    if (!gdl_config.headless) {
        /* Scale and MSAA choices above what this screen and GPU need
         * (docs/pc-settings.md); headless runs keep what they ask for. */
        gdl_config_apply_caps(gdl_platform_screen_height(), gdl_config.gpu_size);
        SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    gdl_vpad_init();
    open_audio();
    /* After the GL context and audio, whose drivers may set their own. */
    gdl_fpu_init();
    gdl_clock_init(gdl_config.fixed_clock);
#ifdef __SWITCH__
    /* Under hbloader an NRO's exit returns to the loader in the same
     * process, and a thread still alive then (SDL's audio thread, its
     * timer thread for timeSetEvent) brings up "The software was closed
     * because an error occurred" even after a clean exit. A stub's
     * exit(70) and any other exit() skip main's shutdown, so it runs
     * from atexit too; the second call does nothing. */
    atexit(gdl_platform_shutdown);
#endif
    return 0;
}

void gdl_platform_shutdown(void)
{
    static int done;

    if (done)
        return;
    done = 1;
#ifdef __SWITCH__
    gdl_nx_rumble_stop();
    gdl_nx_applet_exit();
#endif
    if (audio_device)
        SDL_CloseAudioDevice(audio_device);
    if (gl_context)
        SDL_GL_DeleteContext(gl_context);
    if (window)
        SDL_DestroyWindow(window);
    SDL_Quit();
}

#ifdef __SWITCH__
static int suspended;
static uint64_t suspended_ms;
static uint64_t last_poll; /* the performance counter at the last poll */

static void suspend(void)
{
    suspended = 1;
    suspended_ms = SDL_GetTicks64();
    host.suspends++;
    printf("gdl: suspend (focus lost): audio, rumble and clock paused\n");
    if (audio_device)
        SDL_PauseAudioDevice(audio_device, 1);
    gdl_nx_rumble_stop();
    gdl_clock_pause();
}

static void resume(void)
{
    suspended = 0;
    host.resumes++;
    printf("gdl: resume after %llu ms\n", (unsigned long long)(SDL_GetTicks64() - suspended_ms));
    gdl_clock_resume();
    gdl_nx_rumble_resume();
    if (audio_device)
        SDL_PauseAudioDevice(audio_device, 0);
    last_poll = 0;
}

/* Under title takeover HOME (and so, presumably, sleep) freezes the
 * process with no focus message before or after (seen on hardware,
 * 2026-11-16), so the hooks never see it. A gap of over a second between
 * polls is taken as such a freeze: the clock skips it, leaving one frame,
 * and held rumble is sent again. A load stall that long reads the same,
 * which costs the game nothing but a long frame it would otherwise see. */
static void check_freeze(void)
{
    uint64_t last = last_poll;
    uint64_t now = SDL_GetPerformanceCounter(), freq = SDL_GetPerformanceFrequency();

    if (last && now - last > freq && gdl_clock_frame() > 2) {
        uint64_t us = (now - last) * 1000000u / freq;
        host.suspends++;
        host.resumes++;
        printf("gdl: frozen %llu ms with no applet message; the clock skips it\n",
               (unsigned long long)(us / 1000));
        gdl_clock_skip_us(us - 1000000u / GDL_FRAME_RATE);
        gdl_timer_clock_skipped(us - 1000000u / GDL_FRAME_RATE);
        gdl_nx_rumble_resume();
        /* It may have been a sleep: a session's socket is made again. */
        gdl_net_wake();
    }
    last_poll = now;
}

/* What the applet hooks saw during SDL's pump. Returns 1 while suspended. */
static int handle_host(void)
{
    unsigned e = gdl_nx_applet_take();

    if (!suspended)
        check_freeze();
    if (e & GDL_NX_RESUME) {
        host.wakes++;
        printf("gdl: woke from sleep\n");
        gdl_nx_log_after_wake();
        /* Sleep took the Wi-Fi down: a session's socket is made again and
         * its links go through the reconnect (docs/online.md). */
        gdl_net_wake();
    }
    if (e & GDL_NX_MODE) {
        int w, h;
        gdl_nx_screen_size(&w, &h);
        host.mode_changes++;
        printf("gdl: %s, screen %dx%d\n", gdl_nx_docked() ? "docked" : "handheld", w, h);
        /* switch-sdl2 also does this for a resizable window; the EGL
         * surface is remade at the new size, and the present blit reads
         * the drawable size every frame. */
        if (window)
            SDL_SetWindowSize(window, w, h);
        gdl_nx_vsync_mode_changed();
    }
    if (!gdl_nx_focused() && !suspended)
        suspend();
    else if (gdl_nx_focused() && suspended)
        resume();
    return suspended;
}
#else
static int handle_host(void)
{
    return 0;
}
#endif

/* Alt+Enter (either Alt, either Enter) and F11. On a Mac, Cmd+Ctrl+F is
 * SDL's Window menu item, the Mac's own fullscreen (as the green button);
 * the menu is greyed out in SDL's fullscreen, so the key comes here then
 * and leaves it. */
static int is_fullscreen_key(const SDL_KeyboardEvent *k)
{
    SDL_Keycode sym = k->keysym.sym;

    if (sym == SDLK_F11)
        return 1;
#ifdef __APPLE__
    if (sym == SDLK_f && (k->keysym.mod & KMOD_GUI) && (k->keysym.mod & KMOD_CTRL))
        return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP);
#endif
    return (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) && (k->keysym.mod & KMOD_ALT);
}

int (*gdl_event_hook)(const void *ev);

/* GDL_FULLSCREEN_TEST=<secs>:<how>,...: at each time since start, switch
 * fullscreen as a player would, for checking it in a window without
 * sending keys. <how> is `key` (an F11 press through the keys' path) or,
 * on a Mac, `mac` (the green button: the window's own toggleFullScreen:). */
static void fullscreen_test(void)
{
    static const char *next;
    static int started;
    char *end;
    double at;

    if (!started) {
        started = 1;
        next = getenv("GDL_FULLSCREEN_TEST");
    }
    if (!next || !*next)
        return;
    at = strtod(next, &end);
    if (end == next || *end != ':' || SDL_GetTicks() < at * 1000)
        return;
    next = end + 1;
    if (strncmp(next, "key", 3) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_KEYDOWN;
        ev.key.keysym.sym = SDLK_F11;
        SDL_PushEvent(&ev);
        ev.type = SDL_KEYUP;
        SDL_PushEvent(&ev);
#ifdef __APPLE__
    } else if (strncmp(next, "mac", 3) == 0 && mac_nswindow()) {
        ((void (*)(id, SEL, id))objc_msgSend)(mac_nswindow(), sel_registerName("toggleFullScreen:"),
                                              NULL);
#endif
    }
    fprintf(stderr, "gdl: fullscreen test: %.*s at %.1f s\n", 3, next, at);
    next = strchr(next, ',');
    if (next)
        next++;
}

/* An event after which the window may be on another screen. */
static int screen_event(const SDL_Event *ev)
{
    if (ev->type == SDL_WINDOWEVENT)
        return ev->window.event == SDL_WINDOWEVENT_SIZE_CHANGED
#if SDL_VERSION_ATLEAST(2, 0, 18)
               || ev->window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED
#endif
            ;
#if SDL_VERSION_ATLEAST(2, 0, 9)
    return ev->type == SDL_DISPLAYEVENT;
#else
    return 0;
#endif
}

int gdl_platform_poll(void)
{
    SDL_Event ev;

    fullscreen_test();
    gdl_vpad_frame();
    for (;;) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT)
                return 0;
            if (gdl_event_hook && gdl_event_hook(&ev))
                continue;
            if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && is_fullscreen_key(&ev.key)) {
                if (ev.type == SDL_KEYDOWN && !ev.key.repeat)
                    gdl_platform_set_fullscreen(!fullscreen);
                continue;
            }
#ifdef __APPLE__
            if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                mac_sync_fullscreen();
#endif
            /* Another screen (a handheld plugged into a TV, the window
             * moved to another monitor): the Resolution cap is its own. */
            if (!gdl_config.headless && screen_event(&ev))
                gdl_config_screen_changed(gdl_platform_screen_height());
            gdl_pad_event(&ev);
        }
        /* Suspended: no frames, presents or game time until focus is back. */
        if (!handle_host())
            return 1;
        SDL_Delay(10);
    }
}

void gdl_platform_status(GdlHostStatus *st)
{
    *st = host;
#ifdef __SWITCH__
    st->mode = gdl_nx_docked() ? "docked" : "handheld";
#else
    st->mode = "desktop";
#endif
    st->width = st->height = 0;
    if (window && gl_context)
        SDL_GL_GetDrawableSize(window, &st->width, &st->height);
}

int gdl_host_rumble(int joystick, unsigned low, unsigned high)
{
#ifdef __SWITCH__
    return gdl_nx_rumble(joystick, low, high);
#else
    (void)joystick;
    (void)low;
    (void)high;
    return -1;
#endif
}

static void check_fpu(void)
{
    static int reported;
    int was;

    if (gdl_fpu_check(&was) && reported++ < 4)
        fprintf(stderr, "gdl: frame %llu: x87 control word was 0x%04X; set back to 0x%04X\n",
                (unsigned long long)gdl_clock_frame(), (unsigned)was, (unsigned)gdl_fpu_control_word());
}

/* GDL_SHOT_WINDOW=N[,M...]: the window as presented on frame N, letterbox
 * and all, as window-<N>.ppm in the working directory. */
static void shot_window(int w, int h, uint64_t want, const char *suffix)
{
    const char *list = getenv("GDL_SHOT_WINDOW");
    char name[64];

    for (; list && *list; list = strchr(list, ',') ? strchr(list, ',') + 1 : "") {
        if ((uint64_t)strtoull(list, NULL, 10) != want)
            continue;
        snprintf(name, sizeof name, "window-%llu%s.ppm", (unsigned long long)want, suffix);
        if (gdl_gl_save_window(name, w, h) == 0)
            fprintf(stderr, "gdl: frame %llu window (%dx%d) saved to %s\n", (unsigned long long)want, w,
                    h, name);
        return;
    }
}

void (*gdl_frame_hook)(void);

/* src/platform/gl/gl_d3d.c: GDL_INTERPOLATE's held frame to the window. */
int gdl_d3d_present_held(int width, int height);

static SDL_threadID gl_thread;
static int have_gl_thread;

/* Time blocked in SDL_GL_SwapWindow: [0] at frame ends, [1] for the held
 * frame mid-frame (ticks), [2] and [3] their counts (GDL_FRAME_STATS=2). */
uint64_t gdl_swap_ticks[4];

/* GDL_FRAME_STATS: the time between pictures sent to the window (each
 * frame end's swap and, with GDL_INTERPOLATE, the held frame's), so the
 * rate the screen gets is seen, not only the game's. */
static Uint64 picture_last;
static uint64_t picture_sum_us, picture_worst_us;
static unsigned picture_n, picture_over;

static void picture_sent(void)
{
    Uint64 now = SDL_GetPerformanceCounter();
    if (picture_last) {
        uint64_t d = (uint64_t)((now - picture_last) * 1000000u / SDL_GetPerformanceFrequency());
        picture_sum_us += d;
        picture_n++;
        if (d > picture_worst_us)
            picture_worst_us = d;
        if (d > 25000u) /* a picture missed at 60 fps */
            picture_over++;
    }
    picture_last = now;
}

unsigned gdl_platform_picture_stats(uint64_t *sum_us, uint64_t *worst_us, unsigned *over)
{
    unsigned n = picture_n;
    *sum_us = picture_sum_us;
    *worst_us = picture_worst_us;
    *over = picture_over;
    picture_n = picture_over = 0;
    picture_sum_us = picture_worst_us = 0;
    return n;
}

/* GDL_REALTIME=1: with the fixed clock, hold each picture until its time
 * comes on the wall clock (frame N's at N steps, an in-between picture half
 * a step earlier), so a windowed run on the fixed clock plays at the game's
 * own speed: a person can play it while GDL_PAD_RECORD records a run that
 * replays frame for frame. GDL_REALTIME=1@<frame> holds from that frame on
 * (the menus a script drives run at full speed). Not in netplay, which
 * holds frames itself. */
static void realtime_hold(double frac)
{
    static int on = -1;
    static Uint64 t0, from;
    double target, now;

    if (on < 0) {
        const char *e = getenv("GDL_REALTIME");
        on = e && e[0] == '1' && gdl_config.fixed_clock;
        from = e && e[0] == '1' && e[1] == '@' ? strtoull(e + 2, NULL, 10) : 0;
        t0 = SDL_GetPerformanceCounter();
    }
    if (!on || gdl_config.net || gdl_clock_frame() < from)
        return;
    if (gdl_clock_frame() == from && frac == 1.0) /* the wall clock starts here */
        t0 = SDL_GetPerformanceCounter() - (Uint64)((double)SDL_GetPerformanceFrequency() * 1.0 *
                                                     (double)(gdl_clock_frame_us() ? gdl_clock_frame_us() : 16667) /
                                                     1e6 * (double)from);
    target = ((double)gdl_clock_frame() + frac) * (double)(gdl_clock_frame_us() ? gdl_clock_frame_us() : 16667);
    for (;;) {
        now = (double)(SDL_GetPerformanceCounter() - t0) * 1e6 / (double)SDL_GetPerformanceFrequency();
        if (now >= target)
            break;
        if (target - now > 2000)
            SDL_Delay((Uint32)((target - now - 1000) / 1000));
    }
    /* far behind (a load): start counting again from here, no rush after */
    if (now - target > 100000)
        t0 += (Uint64)((now - target) * (double)SDL_GetPerformanceFrequency() / 1e6);
}

/* Rollback (src/game/rollback.c): the frame is a replay. It is never shown
 * and its sound isn't heard again: no picture (the in-between picture's
 * poses stay those of the frames shown), no swap, no audio frame. */
int gdl_frame_replaying;

/* A netplay console catching up (src/game/netstate.c): a gameplay frame it
 * won't show. As a replayed frame, it draws nothing and isn't swapped, but
 * its audio frame runs (muted), as it did when the session played. On the
 * Switch the render thread's frame of an undrawn picture (6-8 ms) was what
 * held catching up to 120 frames a second. */
int gdl_frame_unshown;

/* GDL_INTERPOLATE: the game's own frame, held back at its end while the
 * in-between frame was shown, goes to the window now (from GetTickCount,
 * half a frame on). Only the thread that draws may; any other returns.
 * With GDL_SHOT_WINDOW it is saved as window-<N>-game.ppm: frame N as the
 * game drew it, where window-<N>.ppm is then the one between N-1 and N. */
typedef struct MidGl {
    int w, h;
    uint64_t frame;
} MidGl;

/* With GDL_RENDER_THREAD the held frame is posted once a frame, from the
 * game's wait, and the render thread shows it after the frame end's. */
static int mid_posted;

static void mid_frame_gl(void *p);

void gdl_platform_mid_frame(void)
{
    MidGl m;

    if (!window || !gdl_gl_ready() || !have_gl_thread || SDL_ThreadID() != gl_thread || gdl_frame_replaying ||
        gdl_frame_unshown)
        return;
    SDL_GL_GetDrawableSize(window, &m.w, &m.h);
    m.frame = gdl_clock_frame();
    if (gdl_rt_engaged()) {
        if (!mid_posted && gdl_config.interpolate) {
            mid_posted = 1;
            gdl_rt_post(mid_frame_gl, &m, sizeof(m));
        }
        return;
    }
    mid_frame_gl(&m);
}

static void mid_frame_gl(void *p)
{
    const MidGl *m = (const MidGl *)p;
    int w = m->w, h = m->h;

    if (!gdl_d3d_present_held(w, h))
        return;
    shot_window(w, h, m->frame, "-game");
    gdl_capture_picture(w, h, 1);
    if (!gdl_rt_here())
        realtime_hold(0.5);
    {
        Uint64 t0 = SDL_GetPerformanceCounter();
        unsigned was = gdl_gl_swap_begin();
        SDL_GL_SwapWindow(window);
        gdl_gl_swap_end(was);
        gdl_swap_ticks[1] += SDL_GetPerformanceCounter() - t0;
        gdl_swap_ticks[3]++;
        picture_sent();
    }
}

int gdl_platform_end_frame_polls;
uint64_t gdl_gpu_wait_us;

/* The frame end's GL part: present, shots, capture and swap. With
 * GDL_RENDER_THREAD it runs on the render thread (rt.c). */
typedef struct FrameGl {
    int w, h;
    uint64_t frame;
} FrameGl;

static void end_frame_gl(void *p);

void gdl_glb_flush(void); /* gl_d3d.c */

void gdl_platform_end_frame(void)
{
    int w = gdl_config.width, h = gdl_config.height;

    if (window && gdl_gl_ready() && !gdl_frame_replaying && !gdl_frame_unshown) {
        FrameGl f;
        gl_thread = SDL_ThreadID();
        have_gl_thread = 1;
        SDL_GL_GetDrawableSize(window, &w, &h);
        f.w = w;
        f.h = h;
        f.frame = gdl_clock_frame();
        if (gdl_rt_engaged()) {
            gdl_glb_flush();
            realtime_hold(1.0);
            mid_posted = 0;
            gdl_rt_frame(end_frame_gl, &f, sizeof(f));
            gdl_rt_report();
        } else {
            end_frame_gl(&f);
        }
        if (gdl_rt_wanted() && !gdl_rt_engaged()
#ifdef __ANDROID__
            && !android_background
#endif
        )
            gdl_rt_engage(window, gl_context);
    }
    check_fpu();
#ifdef __SWITCH__
    gdl_nx_rumble_frame();
#endif
    if (!gdl_frame_replaying)
        gdl_audio_frame();
    gdl_timer_frame();
    gdl_clock_advance_frame();
    if (gdl_platform_end_frame_polls && !gdl_platform_poll()) {
        printf("gdl: the window was closed\n");
        fflush(stdout);
        exit(0);
    }
    /* Netplay: this console's pad goes out, and the frame waits for every
     * console's (src/platform/xdk/xapi/net.c). */
    gdl_net_frame();
    gdl_ls_frame(gdl_clock_frame());
    if (gdl_frame_hook)
        gdl_frame_hook();
}

static void end_frame_gl(void *p)
{
    const FrameGl *f = (const FrameGl *)p;
    int w = f->w, h = f->h;

    {
        gdl_gl_begin_frame(w, h);
        /* Paced by the vblanks (the Switch): the compositor shows a
         * picture only once the GPU is done with it, and in A1 with
         * GDL_INTERPOLATE (the in-between frame drawn before this swap)
         * the GPU finishes about 10 ms after the swap returns, so a frame
         * end timed from the swap missed its vblank, and the held frame's
         * next draw waited a vblank for a buffer. Waiting here puts the
         * GPU's time in the frame's tail, which the frame clock keeps
         * ahead of the vblank (timer.c). */
        if (gdl_vsync_lead_us()) {
            static void (*finish)(void);
            uint64_t t0;
            if (!finish)
                finish = (void (*)(void))SDL_GL_GetProcAddress("glFinish");
            t0 = gdl_clock_us();
            if (finish)
                finish();
            gdl_gpu_wait_us += gdl_clock_us() - t0;
        }
        shot_window(w, h, f->frame + 1, "");
        gdl_capture_picture(w, h, 0);
        if (!gdl_rt_here())
            realtime_hold(1.0);
        {
            Uint64 t0 = SDL_GetPerformanceCounter();
            unsigned was = gdl_gl_swap_begin();
            SDL_GL_SwapWindow(window);
            gdl_gl_swap_end(was);
            gdl_swap_ticks[0] += SDL_GetPerformanceCounter() - t0;
            gdl_swap_ticks[2]++;
            picture_sent();
        }
    }
}
