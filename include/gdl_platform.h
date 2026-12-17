/* The port's platform layer: window, GL context, clock and audio device.
 * The XDK replacement modules (docs/architecture.md) build on these. */
#ifndef GDL_PLATFORM_H
#define GDL_PLATFORM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Settings read once at startup: the environment, then gdl.ini in the user
 * folder (src/platform/sdl/config.c, docs/pc-settings.md). */
typedef struct GdlConfig {
    int headless;     /* GDL_HEADLESS=1: hidden window, dummy audio, no pads */
    int fixed_clock;  /* GDL_FIXED_CLOCK, on by default when headless */
    int max_frames;   /* GDL_FRAMES=N: quit after N frames (0 = run until closed) */
    int width, height; /* window size; 0 picks one from the desktop */
    int fullscreen;    /* GDL_FULLSCREEN=1: start in desktop fullscreen */
    int scale;          /* GDL_SCALE: internal resolution, N x 640x480; 0 = fit the window */
    int filter_nearest; /* GDL_FILTER=nearest: sharp pixels when presenting */
    float aspect;       /* GDL_ASPECT=W:H wider than 4:3: Hor+ widescreen; 0 = the game's own */
    int stretch;        /* GDL_ASPECT=stretch: fill the window, distorted */
    int aspect_auto;    /* GDL_ASPECT=auto (windowed default): as wide as the window */
    int volume;         /* GDL_VOLUME: master volume, 0-100 */
    int vsync;          /* GDL_VSYNC=1: frames end at a vblank (gdl_platform_set_vsync) */
    int anisotropy;     /* GDL_ANISOTROPY: anisotropic texture filtering, 1 = off */
    int msaa;           /* GDL_MSAA: multisample anti-aliasing samples, 0 = off */
    int scale_cap;      /* the highest scale this screen is offered (gdl_config_apply_caps); 0 unknown */
    int scale_asked;    /* the scale the file, environment or Options > Graphics asks for; scale is
                         * that at most scale_cap */
    int gpu_size;       /* the GL's largest texture and renderbuffer side; 0 unknown */
    int interpolate;    /* GDL_INTERPOLATE=1: a frame drawn between each two of the game's */
    int net;            /* GDL_NET: 0 off, 1 host, 2 join a LAN session (include/gdl_net.h) */
} GdlConfig;

extern GdlConfig gdl_config;

void gdl_config_load(void);
/* GDL_ASPECT's value (auto, stretch, W:H; NULL or "" for the default) into
 * gdl_config's aspect, aspect_auto and stretch. The renderer takes a new
 * one from the next frame (gdl_d3d_present). */
void gdl_config_set_aspect(const char *value);
/* 1 if the HD texture pack is off for this run (hd_textures = off when it
 * started; src/platform/gl/gl_d3d.c, docs/hd-textures.md). */
int gdl_hd_textures_off(void);
/* A log line on the pack's textures: how many came from it, its memory on
 * the GPU, and the time reading them took (nothing without a pack). */
void gdl_hd_textures_report(void);
/* A setting by its environment name: the environment, else gdl.ini, else
 * NULL. Valid until the next gdl_config_load. */
const char *gdl_setting(const char *env);
/* The value a new gdl.ini gets for it, or NULL for an unknown name. */
const char *gdl_setting_default(const char *env);
/* gdl_setting, or the default when neither the environment nor the file
 * sets it (a new or unwritable gdl.ini, a setting the file predates). */
const char *gdl_setting_or_default(const char *env);
/* The online server: GDL_NET_SERVER, else [net] server, else the build's
 * own (GDL_DEFAULT_SERVER in gdl_server.h, when the file has none or there
 * is no file). NULL when online play is off: the value is off or empty. */
const char *gdl_net_server(void);
/* The settings file in use, or "" when none (headless runs). */
const char *gdl_config_path(void);
/* 1 if the last gdl_config_load found no file and wrote a new one. */
int gdl_config_is_new(void);
/* 1 in the Switch build: its gdl.ini files before version 4 had the old
 * default interpolate = 0 written out, which a load turns into 1. Tests
 * set it to check that migration on any host. */
extern int gdl_config_old_interp_off;
/* 1 in the Android build: its gdl.ini files before version 8 had the old
 * default glyphs = xbox written out, which a load turns into auto. Tests
 * set it as for interpolate. */
extern int gdl_config_old_glyphs_xbox;

/* Per-device caps on the [video] choices (docs/pc-settings.md). The scale
 * choices are 1, 2, 3, 4, 6 and 8 (1 to 3 on the Switch). */
/* The highest scale a platform offers: 3 on the Switch, else 8. */
int gdl_scale_platform_max(void);
/* The scale always offered whatever the screen: 3 on Android, else 1. */
int gdl_scale_platform_floor(void);
/* The highest scale worth offering on a screen screen_h real pixels tall:
 * the largest choice whose 480*N is at most twice the screen's height,
 * never below what Auto picks there (gdl_scale_auto) or floor, never above
 * most (the platform's or the GPU's). screen_h <= 0 (unknown): most. */
int gdl_scale_cap(int screen_h, int most, int floor);
/* gdl_scale_cap with this platform's limits and floor and a GPU whose
 * largest side is gpu_size (0: unknown). */
int gdl_scale_device_cap(int screen_h, int gpu_size);
/* 1 on Android: a scale above the screen's cap is lowered for the run but
 * stays in gdl.ini, since the device may be on a TV next time. Tests set
 * it to check both on any host. */
extern int gdl_config_scale_run_only;
/* The scale Auto picks to show 480 lines at shown_h: the smallest whole
 * scale at least as tall, at least 1. */
int gdl_scale_auto(int shown_h);
/* The highest scale a GPU whose largest texture and renderbuffer side is
 * size can draw the 640x480 picture at (8 when size <= 0, unknown). */
int gdl_scale_gpu_max(int size);
/* The most MSAA samples offered: 2 on the Switch, 4 on Android, else 8. */
int gdl_msaa_cap(void);
/* The back buffer's width at 1x for an aspect (W/H; 0 or below 4:3: the
 * game's own 640), as the renderer draws it with widescreen on. */
int gdl_view_width(float aspect);
/* Lowers gdl_config's scale and msaa to the caps for a screen screen_h
 * pixels tall and a GPU whose largest side is gpu_size (0: unknown), with
 * a log line each. A value from gdl.ini is written back lowered, so the
 * launcher and Options > Graphics show what runs (a scale over only this
 * screen's cap not on Android: gdl_config_scale_run_only); one from the
 * environment is only lowered for this run. Sets scale_cap, scale_asked
 * and gpu_size. */
void gdl_config_apply_caps(int screen_h, int gpu_size);
/* The window is now on a screen screen_h pixels tall (a TV plugged in or
 * out, the window moved): scale_cap again, and scale back to scale_asked
 * at most that. Nothing is written. */
void gdl_config_screen_changed(int screen_h);

/* The settings table, for the launcher (launcher/), which edits the same
 * file and so can never offer a setting the game doesn't read. */
typedef struct GdlSetting {
    const char *env;     /* the environment variable, which wins */
    const char *section; /* [section] and key in gdl.ini */
    const char *key;
    const char *def;     /* written to a new file */
    const char *help;    /* the comment above it */
} GdlSetting;
int gdl_setting_count(void);
const GdlSetting *gdl_setting_at(int i);
/* The file's value, ignoring the environment, else the default; NULL for
 * an unknown name. */
const char *gdl_setting_saved(const char *env);
/* Sets one setting and writes the whole file (through a temporary file, so
 * a crash never leaves half of one). 0 on success. */
int gdl_setting_save(const char *env, const char *value);
/* The same for n settings at once, with one write. */
int gdl_setting_save_many(const char *const *envs, const char *const *values, int n);

/* SDL, window, GL 3.3 core context and the audio device. Returns 0 on
 * success. Headless runs keep going without GL if the host has no display. */
int gdl_platform_init(void);
void gdl_platform_shutdown(void);

/* Pumps events; returns 0 once the window is closed. Alt+Enter and F11
 * toggle fullscreen here and never reach the pad layer. */
int gdl_platform_poll(void);
/* Sees each event gdl_platform_poll pumps (an SDL_Event pointer) before
 * anything else; nonzero keeps it from the pads. The start screen's text
 * box takes typed text this way (src/game/net_screen.c). NULL: none. */
extern int (*gdl_event_hook)(const void *ev);

/* Desktop fullscreen on or off. The game image keeps its aspect either way,
 * letterboxed in the window (gdl_d3d_present). Headless runs only resize
 * the hidden window to the desktop, so nothing is ever shown. */
void gdl_platform_set_fullscreen(int on);
int gdl_platform_fullscreen(void);
/* The height in real pixels of the screen the window is on (a Retina
 * Mac's display bounds are in points), or the window's drawable height if
 * that is larger; 0 with no window. */
int gdl_platform_screen_height(void);

/* Ends a frame: presents and advances the clock by one frame, then calls
 * gdl_frame_hook if one is set. The game builds (src/game/entry.c) set it
 * for GDL_FRAMES and the progress lines, as the game's own loop runs the
 * frames there. */
void gdl_platform_end_frame(void);
/* GDL_INTERPOLATE: shows the game's frame held back at the last frame end,
 * if any; GetTickCount calls it half a frame on. */
void gdl_platform_mid_frame(void);
/* GDL_FRAME_STATS: pictures sent to the window since the last call, with
 * the sum and the worst of the times between them (us) and how many of
 * those were over 25 ms (a picture missed at 60 fps); clears them. */
unsigned gdl_platform_picture_stats(uint64_t *sum_us, uint64_t *worst_us, unsigned *over);
extern void (*gdl_frame_hook)(void);
/* Set by the game builds (src/game/entry.c), whose own loop never calls
 * gdl_platform_poll: the frame end pumps the events then, so pads, the
 * keyboard, HOME and closing the window reach the port. */
extern int gdl_platform_end_frame_polls;

/* Vsync for a game that paces itself at 34 ms (29.4 fps). On, the swap
 * interval is the number of vblanks closest to 34 ms (2 at 60 Hz, 5 at
 * 144 Hz) when that is within 3% of it, and the live GetTickCount is
 * shaped to it (gdl_vsync_game_us); else, or off, the interval is 0.
 * Returns the frame period in microseconds, or 0 with vsync off. */
uint64_t gdl_platform_set_vsync(int on);

/* The host's screen and lifecycle, which gdl_platform_poll handles itself.
 * On the Switch, HOME and sleep pause the audio device, rumble and the
 * clock, and poll waits until the port has focus again; docking resizes
 * the window (docs/switch.md). Other hosts say "desktop" and never
 * suspend. */
typedef struct GdlHostStatus {
    const char *mode;  /* "handheld", "docked" or "desktop" */
    int width, height; /* the window's drawable size; 0 without one */
    unsigned suspends, resumes, wakes, mode_changes;
} GdlHostStatus;
void gdl_platform_status(GdlHostStatus *st);

/* Rumble on a host with its own motor API (the Switch's HD rumble) for an
 * SDL joystick instance id, motors 0-65535; 0 if it took it, -1 to use
 * SDL_GameControllerRumble. */
int gdl_host_rumble(int joystick, unsigned low, unsigned high);

/* GL renderer (src/platform/gl). gdl_gl_ready is 0 when no context exists. */
int gdl_gl_init(void);
int gdl_gl_ready(void);
void gdl_gl_begin_frame(int width, int height);
/* The window's framebuffer as last drawn, to a binary PPM. 0 on success. */
int gdl_gl_save_window(const char *path, int width, int height);
/* The same as RGB bytes, bottom row first. 0 on success. */
int gdl_gl_read_window(void *rgb, int width, int height);
/* Around SDL_GL_SwapWindow: the window's framebuffer bound for drawing,
 * then the one that was. Apple's GL shows black for a swap made with a
 * framebuffer object bound for drawing. */
unsigned gdl_gl_swap_begin(void);
void gdl_gl_swap_end(unsigned was);
/* GDL_CAPTURE (src/platform/sdl/capture.c): each picture shown, read
 * before its swap; mid is 1 for GDL_INTERPOLATE's held game frame. */
void gdl_capture_picture(int width, int height, int mid);
/* GDL_CAPTURE_WAV: one frame's mix as it is made (S16 stereo, 48 kHz). */
void gdl_capture_audio(const int16_t *frames, unsigned count);
/* The D3D back buffer's size in GL pixels: the game's 640x480 times the
 * internal scale. Returns 0 when there is no device. */
int gdl_gl_back_buffer_size(int *w, int *h);

/* Game time. With the fixed clock every frame is exactly 1/60 s, so the
 * same input always gives the same run. */
#define GDL_FRAME_RATE 60
uint64_t gdl_clock_us(void);
uint64_t gdl_clock_frame(void);
void gdl_clock_init(int fixed);
void gdl_clock_advance_frame(void);
/* The fixed clock's step: 0 (the default) is 1/60 s a frame; netplay sets
 * the game's own 34 ms (src/platform/xdk/xapi/net.c), so game time, timers
 * and the audio mixed each frame match real time at 29.4 fps. Set before
 * the first frame. gdl_clock_frame_start_us is frame N's start in game
 * time under the fixed clock. */
void gdl_clock_set_frame_us(uint64_t us);
uint64_t gdl_clock_frame_us(void);
uint64_t gdl_clock_frame_start_us(uint64_t frame);
/* While suspended the real clock stands still, so the game doesn't see
 * one long frame after HOME or sleep. The fixed clock ignores both. */
void gdl_clock_pause(void);
void gdl_clock_resume(void);
/* Takes time the process spent frozen, found afterwards, out of the real
 * clock. */
void gdl_clock_skip_us(uint64_t us);
/* After a skip: the frame timing's own times move back with the clock
 * (src/platform/xdk/xapi/timer.c). */
void gdl_timer_clock_skipped(uint64_t us);
/* The display's frame period under vsync (gdl_platform_set_vsync), or 0. */
void gdl_clock_set_vsync(uint64_t period_us);
uint64_t gdl_clock_vsync_us(void);
/* The display's vblanks, where the host can see them (the Switch,
 * nx_vsync.c, and a Mac, mac_vsync.c, from their own threads):
 * gdl_clock_note_vblank at each one, or gdl_clock_note_vblank_at with the
 * vblank's own time as a performance count, gdl_clock_forget_vblank when
 * they stop. gdl_clock_vblank_interval_us is the display's refresh where
 * the host knows it, else 0 (half the frame period is assumed). gdl_clock_last_vblank_us gives
 * the last one on gdl_clock_us's scale and returns 1, or returns 0 with
 * none known. */
void gdl_clock_note_vblank(void);
void gdl_clock_note_vblank_at(uint64_t count);
void gdl_clock_set_vblank_interval_us(uint64_t us);
uint64_t gdl_clock_vblank_interval_us(void);
void gdl_clock_forget_vblank(void);
int gdl_clock_last_vblank_us(uint64_t *us);

/* The x87 control word game code runs under (src/platform/sdl/fpu.c):
 * 53-bit precision, round to nearest, every exception masked, as the Xbox
 * C runtime sets it. gdl_platform_init sets it on the calling thread, and
 * gdl_platform_end_frame puts it back if something changed it. Each
 * returns -1 / does nothing on builds without game code on the x87. */
#define GDL_X87_CW_XBOX 0x027F
int gdl_fpu_init(void);           /* sets it (or GDL_X87_CW); returns the word read back */
int gdl_fpu_control_word(void);   /* this thread's word */
int gdl_fpu_check(int *was);      /* 1 if it had changed (old word in *was) and was restored */

/* Hooks the XDK modules in src/platform/xdk give the platform layer, so the
 * SDL code here stays the same as they grow. Each module owns its hooks. */

/* audio: fills the SDL audio stream (S16 stereo, 48 kHz). Runs on SDL's
 * audio thread; the headless dummy driver calls it too. */
void gdl_audio_mix(void *stream, int len);
/* audio: once per frame before the clock advances, for lock-step mixing
 * under the fixed clock. */
void gdl_audio_frame(void);
/* audio: times the device ran dry since the start (a gap heard). */
unsigned long gdl_audio_dry_count(void);
/* pad: a bot's say over a port's state (src/game/trailer_bot.c, GDL_BOT).
 * Called on every XInputGetState outside netplay, after the script or the
 * controller; returns 1 when it set the state. Null when no bot runs. */
typedef int (*GdlPadBotFn)(int port, unsigned long long frame, uint16_t *buttons, uint8_t analog[8],
                           int16_t *lx, int16_t *ly, int16_t *rx, int16_t *ry);
extern GdlPadBotFn gdl_pad_bot_hook;
/* pad: rollback's say over a port's state (src/game/rollback.c), after the
 * bot's: a remote player's predicted or known pad. */
extern GdlPadBotFn gdl_pad_rollback_hook;
/* pad: rollback's say over whether a port has a player at `frame` (the
 * session's answer, or the pad script's, in `connected`): returns the
 * presence the frame runs with. A frame not final yet keeps the presence of
 * the last frame known, as its pads are predicted; rollback.c compares it
 * with the final one. Null outside rollback. */
typedef int (*GdlPadPresenceFn)(int port, unsigned long long frame, int connected);
extern GdlPadPresenceFn gdl_pad_presence_hook;
/* pad: the ports whose player left a netplay session (present, then not,
 * in the session's presence) since the frame end last took them, a bit per
 * port; with GDL_PAD_UNPLUG_LEAVES=1 a pad script's UNPLUG counts too
 * (netrun.py's reference). The frame end (src/game/entry.c) takes the
 * player out of the game as one who quits, so the game never asks for the
 * controller back (Legacy-Unbound issue 7). */
extern unsigned gdl_pad_left;

/* pad: every SDL event gdl_platform_poll sees (an SDL_Event pointer). */
void gdl_pad_event(const void *sdl_event);

/* GDL_VPAD (src/platform/sdl/vpad.c): virtual controllers and keys for
 * tests. gdl_vpad_keys is the keyboard state for player 1 while it runs
 * (NULL otherwise). */
void gdl_vpad_init(void);
void gdl_vpad_frame(void);
int gdl_vpad_on(void);
const uint8_t *gdl_vpad_keys(int *nkeys);
/* timer: a wait on the sound side (src/game/patches.txt) begins and ends;
 * in a netplay session or with GDL_WAITS_FREE=1 it takes no game time. */
void gdl_timer_wait_begin(void);
void gdl_timer_wait_end(void);
/* timer: once per frame before the clock advances (timeSetEvent). */
void gdl_timer_frame(void);
/* timer: MBEndFrame (src/game/patches.txt) is about to wait for the tick
 * count to reach target, its 34-tick frame. On the live clock on a PC, Mac
 * or Linux the tick count sleeps through most of that wait in place of the
 * game's spin (GDL_FRAME_SLEEP=0 spins as before); elsewhere it does
 * nothing. */
void gdl_timer_frame_wait(uint32_t target);
/* Sleeps about us microseconds, finer than SDL_Delay where the host can
 * (src/platform/sdl/sleep.c); it may wake late, never early. */
void gdl_sleep_us(uint64_t us);
/* The process's CPU time so far, every thread, user and system; 0 where
 * the host can't say (the Switch). */
uint64_t gdl_process_cpu_us(void);
/* GDL_FRAME_SLEEP's sleeps so far: how many, their total and the margin
 * spun now (timer.c). */
void gdl_timer_sleep_stats(uint64_t *count, uint64_t *total_us, uint64_t *margin_us);
/* timer: GDL_INTERPOLATE's held frame to the window now, if it is still
 * held. In a netplay session the frame's hold (net.c) calls this half way,
 * in real time, in place of the tick count's half way. */
void gdl_timer_mid_frame_now(void);
/* timer: the game time that has passed elapsed_us into a frame under
 * vsync with this period. The game's 34 ms wait ends 3 ms before the
 * vblank the frame is due at, then the count holds at 34 ms so the swap
 * can wait for it; a frame that runs a whole period late sees real time
 * again. A frame on time is exactly 34 ms of game time. */
uint64_t gdl_vsync_game_us(uint64_t elapsed_us, uint64_t period_us);
/* The same with the wait ending lead_us before the vblank. */
uint64_t gdl_vsync_game_lead_us(uint64_t elapsed_us, uint64_t period_us, uint64_t lead_us);
/* The first vblank after now_us on the grid of vblank_us plus whole
 * intervals (interval 0: now_us). */
uint64_t gdl_vsync_next_vblank(uint64_t now_us, uint64_t vblank_us, uint64_t interval_us);
/* GDL_INTERPOLATE paced by the vblanks (the Switch): how long before the
 * vblank the game's wait ends now, or 0 when not paced that way. */
uint64_t gdl_vsync_lead_us(void);
/* Paced that way: the vblank this frame's in-between picture shows at, on
 * the clock (0 when not), and in *late how many held pictures so far went
 * out a vblank late, a sign the in-between one before missed its vblank. */
uint64_t gdl_vsync_shown_us(unsigned *late);
/* Time spent waiting for the GPU at frame ends so paced, in all. */
extern uint64_t gdl_gpu_wait_us;

#ifdef __cplusplus
}
#endif

#endif /* GDL_PLATFORM_H */
