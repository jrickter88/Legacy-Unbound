/* The game builds' start screen (gdl.exe from GDL_GAME_C, and gdl.nro):
 * Play, Host a LAN game or Join a LAN game, then the lobby while the
 * consoles gather (src/platform/xdk/xapi/net.c, docs/netplay.md). Drawn by
 * the launcher's code (launcher/ui_net.c) into a canvas, which goes to the
 * window as a texture through a framebuffer blit, before the game has
 * touched GL.
 *
 * Shown to a player only: never headless, with GDL_FRAMES (tests and
 * hardware runs) or with GDL_START_SCREEN=0 ([net] start_screen in
 * gdl.ini). With GDL_NET set the menu is skipped and the lobby shows.
 * GDL_NET_LOBBY_FRAMES draws the lobby (only) in those cases too.
 *
 * On the Switch a release build also looks for a newer release while the
 * menu shows, and offers it (Y on the Xbox pad, X on the Switch's): gdl.nro
 * downloads next to the running one, is checked against SHA256SUMS,
 * replaces it, and the game quits for the player to start it again (or,
 * with [update] restart = 1, starts it itself; docs/updater.md).
 *
 * The menu's X button (the Switch's Y) is "Report a problem" (docs/report.md,
 * launcher/ui_report.c), and the first start after a crash asks whether to
 * report it. */
#include "gdl_gl.h"
#include "gdl_invite.h"
#include "gdl_net.h"
#include "gdl_pad_layout.h"
#include "gdl_platform.h"
#include "gdl_report.h"
#include "gdl_rt.h"
#include "gdl_run.h"
#include "gdl_update.h"
#include "ui_draw.h"
#include "ui_font.h"
#include "ui_net.h"
#include "ui_report.h"
#include "ui_saves.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __SWITCH__
#include <switch.h>
extern const char *gdl_nx_self; /* src/platform/sdl/main.c */
int gdl_nx_sockets(void);       /* src/platform/switch/nx_init.c */
void gdl_nx_sockets_exit(void);
#endif

void gdl_start_screen(void);

#define W ((int)UI_NET_W)
#define H ((int)UI_NET_H)

enum { B_UP = 1, B_DOWN = 2, B_OK = 4, B_BACK = 8, B_START = 16, B_Y = 32, B_LEFT = 64, B_RIGHT = 128, B_X = 256 };

static struct {
    uint32_t *px, *rgba;
    GLuint tex, fbo;
    UiCanvas c;
    UiNet s;
    SDL_Window *win;
    uint64_t start, last_draw;
    unsigned held;
    UiReport *report; /* the report's pages show instead of ui_net's */
    UiSaves *saves;   /* so do the saves pages */
} g;

static int screen_open(void)
{
    gdl_rt_release(); /* this screen draws itself */
    g.win = SDL_GL_GetCurrentWindow();
    if (!g.win || !gdl_gl_ready() || ui_font_init() != 0)
        return -1;
    g.px = (uint32_t *)malloc((size_t)W * H * 4);
    g.rgba = (uint32_t *)malloc((size_t)W * H * 4);
    if (!g.px || !g.rgba) {
        free(g.px);
        free(g.rgba);
        g.px = g.rgba = NULL;
        return -1;
    }
    ui_canvas_init(&g.c, g.px, W, H, 1.0f);
    memset(&g.s, 0, sizeof g.s);
    g.s.switch_buttons = gdl_glyphs_switch();
    g.s.address = gdl_setting("GDL_NET_ADDRESS");
    g.start = SDL_GetTicks64();
    GLF(GenTextures)(1, &g.tex);
    GLF(BindTexture)(GL_TEXTURE_2D, g.tex);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    GLF(TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    GLF(GenFramebuffers)(1, &g.fbo);
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, g.fbo);
    GLF(FramebufferTexture2D)(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g.tex, 0);
    GLF(Disable)(GL_SCISSOR_TEST);
    return 0;
}

/* GDL_NET_LOBBY_FRAMES=<folder>: each picture of this screen also goes to
 * <folder>/lobby-<ms>.ppm at 1920 x 1080 (ms since the screen opened), for
 * recording the lobby; headless too, where the screen is otherwise never
 * shown (docs/netplay.md). */
static void frames_save(void)
{
    static uint32_t *big;
    const char *dir = getenv("GDL_NET_LOBBY_FRAMES");
    const int bw = 1920, bh = 1080;
    char path[1024];
    UiCanvas c;
    FILE *f;

    if (!dir || !*dir)
        return;
    if (!big && !(big = (uint32_t *)malloc((size_t)bw * bh * 4)))
        return;
    ui_canvas_init(&c, big, bw, bh, (float)bw / UI_NET_W);
    if (g.report)
        ui_report_draw(&c, g.report, UI_NET_W, UI_NET_H);
    else
        ui_net_draw(&c, &g.s);
    snprintf(path, sizeof path, "%s/lobby-%08llu.ppm", dir, (unsigned long long)(g.last_draw - g.start));
    if (!(f = fopen(path, "wb")))
        return;
    fprintf(f, "P6 %d %d 255\n", bw, bh);
    /* RGB in place over the canvas (it is drawn again next time), one write */
    for (int i = 0; i < bw * bh; i++) {
        uint32_t v = big[i];
        unsigned char *o = (unsigned char *)big + i * 3;
        o[0] = (unsigned char)(v >> 16);
        o[1] = (unsigned char)(v >> 8);
        o[2] = (unsigned char)v;
    }
    fwrite(big, 3, (size_t)bw * bh, f);
    fclose(f);
}

/* The canvas to the window, at most 30 times a second. */
static void screen_present(void)
{
    uint64_t now = SDL_GetTicks64();
    int dw = 0, dh = 0, bw, bh, bx, by, i;

    if (now - g.last_draw < 33)
        return;
    g.last_draw = now;
    g.s.t = 30.0 + (double)(now - g.start) / 1000.0;
    if (g.report) {
        g.report->t = g.s.t;
        ui_report_draw(&g.c, g.report, UI_NET_W, UI_NET_H);
    } else if (g.saves) {
        g.saves->t = g.s.t;
        ui_saves_draw(&g.c, g.saves, UI_NET_W, UI_NET_H);
    } else {
        ui_net_draw(&g.c, &g.s);
    }
    frames_save();
    for (i = 0; i < W * H; i++) {
        uint32_t v = g.px[i];
        uint8_t *o = (uint8_t *)&g.rgba[i];
        o[0] = (uint8_t)(v >> 16);
        o[1] = (uint8_t)(v >> 8);
        o[2] = (uint8_t)v;
        o[3] = 255;
    }
    GLF(BindTexture)(GL_TEXTURE_2D, g.tex);
    GLF(TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, g.rgba);
    SDL_GL_GetDrawableSize(g.win, &dw, &dh);
    GLF(BindFramebuffer)(GL_READ_FRAMEBUFFER, g.fbo);
    GLF(BindFramebuffer)(GL_DRAW_FRAMEBUFFER, 0);
    GLF(Viewport)(0, 0, dw, dh);
    GLF(ClearColor)(0, 0, 0, 1);
    GLF(Clear)(GL_COLOR_BUFFER_BIT);
    /* 16:9, letterboxed; the canvas's first row is the top. */
    bw = dw;
    bh = dw * H / W;
    if (bh > dh) {
        bh = dh;
        bw = dh * W / H;
    }
    bx = (dw - bw) / 2;
    by = (dh - bh) / 2;
    GLF(BlitFramebuffer)(0, 0, W, H, bx, by + bh, bx + bw, by, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    SDL_GL_SwapWindow(g.win);
}

static void screen_close(void)
{
    /* GL as the game expects to find it, and the screen black. */
    GLF(BindFramebuffer)(GL_FRAMEBUFFER, 0);
    GLF(DeleteFramebuffers)(1, &g.fbo);
    GLF(BindTexture)(GL_TEXTURE_2D, 0);
    GLF(DeleteTextures)(1, &g.tex);
    GLF(Clear)(GL_COLOR_BUFFER_BIT);
    SDL_GL_SwapWindow(g.win);
    free(g.px);
    free(g.rgba);
    g.px = g.rgba = NULL;
}

/* Buttons pressed since the last call, from this console's pad 0 and the
 * keyboard (the game's own bindings: Enter is START, Z is A, X is B). */
static unsigned pressed(void)
{
    GdlNetPad p;
    unsigned now = 0, down;

    gdl_pad_local_state(&p);
    if ((p.buttons & 0x0001) || p.ly > 16000)
        now |= B_UP;
    if ((p.buttons & 0x0002) || p.ly < -16000)
        now |= B_DOWN;
    if (p.analog[0] > 128)
        now |= B_OK;
    if (p.analog[1] > 128 || (p.buttons & 0x0020))
        now |= B_BACK;
    if (p.buttons & 0x0010)
        now |= B_START;
    if (p.analog[2] > 128)
        now |= B_X;
    if (p.analog[3] > 128)
        now |= B_Y;
    if ((p.buttons & 0x0004) || p.lx < -16000)
        now |= B_LEFT;
    if ((p.buttons & 0x0008) || p.lx > 16000)
        now |= B_RIGHT;
    down = now & ~g.held;
    g.held = now;
    return down;
}

/* Ctrl (or Cmd on a Mac) and a key on the keyboard, pressed since the
 * last call: C copies, V pastes. */
static int ctrl_held(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    return k[SDL_SCANCODE_LCTRL] || k[SDL_SCANCODE_RCTRL] || k[SDL_SCANCODE_LGUI] || k[SDL_SCANCODE_RGUI];
}

static int ctrl_key(SDL_Scancode sc, int *was)
{
#ifdef __SWITCH__
    (void)sc;
    (void)was;
    return 0;
#else
    int now = SDL_GetKeyboardState(NULL)[sc] && ctrl_held();
    int down = now && !*was;
    *was = now;
    return down;
#endif
}

static int copy_pressed(void)
{
    static int was;
    return ctrl_key(SDL_SCANCODE_C, &was);
}

/* The host's room can be shared as an invite link only on the build's own
 * server: the link's page and a friend's game both mean that one. */
static int invite_server(void)
{
    const char *s = gdl_net_server();
    return s && (!SDL_strcasecmp(s, GDL_DEFAULT_SERVER) || !SDL_strcasecmp(s, GDL_DEFAULT_SERVERS));
}

/* The host's picked card: the next joiner in, from `from` in direction d. */
static int next_joiner(unsigned in_mask, int from, int d)
{
    for (int k = 1; k <= 3; k++) {
        int i = ((from - 1 + d * k) % 3 + 3) % 3 + 1;
        if ((in_mask >> i) & 1)
            return i;
    }
    return -1;
}

/* The lobby's room settings into the screen's (ui_net.h). */
static void room_show(const GdlNetLobby *l)
{
    g.s.room_known = l->room_known;
    g.s.room_listed = l->room.listed;
    g.s.room_locked = l->room.locked;
    g.s.room_max = l->room.max_players;
    g.s.room_difficulty = l->room.difficulty;
    g.s.room_mp = l->room.mp_mode;
    g.s.room_best = l->room.best_host;
    g.s.room_changed = l->room_changed;
    gdl_net_room_name(l->room.name, g.s.room_name, (int)sizeof g.s.room_name);
}

/* The host's settings panel: up and down pick a row, left and right
 * change it (A gives the name row a new name), B or X closes it. */
static void settings_input(const GdlNetLobby *l, unsigned b)
{
    int rows[UI_NET_ROWS], n = ui_net_room_rows(&g.s, rows), at = 0, d = 0;
    GdlNetRoom r = l->room;

    for (int i = 0; i < n; i++)
        if (rows[i] == g.s.settings_row)
            at = i;
    if (b & B_UP)
        at = (at + n - 1) % n;
    if (b & B_DOWN)
        at = (at + 1) % n;
    g.s.settings_row = rows[at];
    if (b & (B_BACK | B_X)) {
        g.s.settings_open = 0;
        return;
    }
    if (b & B_LEFT)
        d = -1;
    if (b & B_RIGHT)
        d = 1;
    if (!d && !((b & B_OK) && g.s.settings_row == UI_NET_ROW_NAME))
        return;
    switch (g.s.settings_row) {
    case UI_NET_ROW_WHO:
        r.listed = !r.listed;
        break;
    case UI_NET_ROW_PLAYERS:
        r.max_players = (r.max_players - 2 + d + 3) % 3 + 2;
        break;
    case UI_NET_ROW_NEW:
        r.locked = !r.locked;
        break;
    case UI_NET_ROW_DIFFICULTY:
        r.difficulty = (r.difficulty + d + 3) % 3;
        break;
    case UI_NET_ROW_SHOTS:
        r.mp_mode = (r.mp_mode + d + 3) % 3;
        break;
    case UI_NET_ROW_BEST:
        r.best_host = !r.best_host;
        break;
    case UI_NET_ROW_NAME: {
        /* Another pair of words and number, from the clock. */
        uint64_t z = SDL_GetPerformanceCounter() * 0x9E3779B97F4A7C15ull;
        z ^= z >> 29;
        r.name[0] = (unsigned)(z & 0xFFFF);
        r.name[1] = (unsigned)((z >> 16) & 0xFFFF);
        r.name[2] = (unsigned)((z >> 32) & 0xFF);
        break;
    }
    default:
        g.s.details = !g.s.details;
        return;
    }
    gdl_net_lobby_set(&r);
}

static int lobby_hook(const GdlNetLobby *l)
{
    static uint64_t toast_until;
    unsigned b = pressed();
    uint64_t now = SDL_GetTicks64();

    g.s.page = UI_NET_LOBBY;
    g.s.mode = l->mode;
    g.s.stage = l->stage;
    g.s.players = l->players;
    g.s.you = l->you;
    g.s.where = l->where;
    g.s.note = l->note;
    g.s.online = l->online;
    memcpy(g.s.path, l->path, sizeof g.s.path);
    memcpy(g.s.ping, l->ping, sizeof g.s.ping);
    g.s.delay = l->delay;
    g.s.delay_auto = l->delay_auto;
    g.s.in_mask = l->in_mask;
    g.s.ready_mask = l->ready_mask;
    g.s.all_ready = l->all_ready;
    g.s.ready = l->ready;
    memcpy(g.s.loss, l->loss, sizeof g.s.loss);
    memcpy(g.s.mesh_ping, l->mesh_ping, sizeof g.s.mesh_ping);
    g.s.mesh = 1;
    for (int i = 0; i < 4; i++)
        g.s.bars[i] = gdl_net_bars(l->ping[i], l->loss[i]);
    room_show(l);
    if (l->mode != 1 || l->stage != GDL_NET_WAITING)
        g.s.settings_open = 0;
#ifndef __SWITCH__
    g.s.copy_hint = 1;
    g.s.copy_link = invite_server();
#endif
    /* The host's picked joiner stays on one that is in. */
    if (l->mode == 1 && (g.s.sel_player < 1 || !((l->in_mask >> g.s.sel_player) & 1)))
        g.s.sel_player = next_joiner(l->in_mask, g.s.sel_player < 1 ? 1 : g.s.sel_player, 1);
    if (g.s.kick_confirm && !((l->in_mask >> (g.s.kick_confirm - 1)) & 1))
        g.s.kick_confirm = 0; /* it left meanwhile */
    if (now >= toast_until)
        g.s.toast = NULL;
    if (copy_pressed() && l->mode == 1 && l->online && l->code[0]) {
        char link[96];
        if (invite_server()) {
            /* A friend clicks it: their launcher opens the game straight
             * into this room (include/gdl_invite.h). */
            gdl_invite_link(l->code, link, sizeof link);
            SDL_SetClipboardText(link);
            g.s.toast = "Invite link copied";
        } else {
            SDL_SetClipboardText(l->code);
            g.s.toast = "Room code copied";
        }
        toast_until = now + 2000;
        printf("gdl: net: the room %s is on the clipboard\n", invite_server() ? "invite link" : "code");
        fflush(stdout);
    }
    if (g.s.kick_confirm) {
        /* Remove player N? A removes, B keeps them. */
        int port = g.s.kick_confirm - 1;
        if (b & B_OK) {
            gdl_net_lobby_remove(port);
            g.s.kick_confirm = 0;
        } else if (b & (B_BACK | B_Y)) {
            g.s.kick_confirm = 0;
        }
        screen_present();
        return GDL_NET_KEEP;
    }
    if (g.s.settings_open) {
        settings_input(l, b);
        room_show(l);
        screen_present();
        /* START still begins the game from here. */
        return (b & B_START) ? GDL_NET_BEGIN : GDL_NET_KEEP;
    }
    if ((b & B_X) && l->mode == 1 && l->stage == GDL_NET_WAITING) {
        int rows[UI_NET_ROWS];
        g.s.settings_open = 1;
        ui_net_room_rows(&g.s, rows);
        g.s.settings_row = rows[0];
    } else if (b & B_X) {
        g.s.details = !g.s.details;
    }
    if (l->mode == 1 && g.s.sel_player > 0) {
        if (b & B_LEFT)
            g.s.sel_player = next_joiner(l->in_mask, g.s.sel_player, -1);
        if (b & B_RIGHT)
            g.s.sel_player = next_joiner(l->in_mask, g.s.sel_player, 1);
        if (b & B_Y)
            g.s.kick_confirm = g.s.sel_player + 1;
    }
    if (l->mode == 2 && (b & B_OK))
        gdl_net_lobby_ready(!l->ready);
    screen_present();
    if (b & B_BACK)
        return GDL_NET_CANCEL;
    if (l->mode == 1 && (b & (B_START | B_OK)) && !g.s.kick_confirm)
        return GDL_NET_BEGIN;
    return GDL_NET_KEEP;
}

/* A desync stopped the session: say so over the game until the player
 * presses a button or closes the window; then the game exits. */
static void desync_hook(unsigned frame, const char *report)
{
    if (screen_open() != 0)
        return;
    g.s.page = UI_NET_DESYNC;
    g.s.online = gdl_net_room_code() && *gdl_net_room_code();
    g.s.desync_frame = frame;
    g.s.note = report;
    g.held = ~0u;
    for (;;) {
        if (!gdl_platform_poll())
            break;
        if (pressed() & (B_OK | B_BACK | B_START))
            break;
        screen_present();
        SDL_Delay(5);
    }
}

/* src/platform/gl/gl_d3d.c: the last frame again, with a band over it. */
int gdl_d3d_show_notice(int width, int height, const uint32_t *rgba, int bw, int bh);

/* A frame waits for another console: "Waiting for player 2" over the
 * game's last frame, until the frame goes on. GDL_NET_SHOT=<file.ppm>
 * saves the first one shown (headless runs draw to a hidden window). */
static void notice_hook(const char *text, const char *line)
{
    enum { NW = (int)UI_NET_NOTICE_W, NH = (int)UI_NET_NOTICE_H };
    static uint32_t px[NW * NH], rgba[NW * NH];
    static int fonts = -1, shot;
    static UiCanvas c;
    SDL_Window *win;
    int dw = 0, dh = 0, i;

    gdl_rt_release(); /* it swaps itself */
    win = SDL_GL_GetCurrentWindow();

    if (!win || !gdl_gl_ready())
        return;
    if (fonts < 0) {
        fonts = ui_font_init() == 0;
        ui_canvas_init(&c, px, NW, NH, 1.0f);
    }
    if (!fonts)
        return;
    ui_net_notice(&c, text, line, (double)SDL_GetTicks64() / 1000.0);
    for (i = 0; i < NW * NH; i++) {
        uint32_t v = px[i];
        uint8_t *o = (uint8_t *)&rgba[i];
        o[0] = (uint8_t)(v >> 16);
        o[1] = (uint8_t)(v >> 8);
        o[2] = (uint8_t)v;
        o[3] = 255;
    }
    SDL_GL_GetDrawableSize(win, &dw, &dh);
    if (!gdl_d3d_show_notice(dw, dh, rgba, NW, NH))
        return;
    if (!shot) {
        const char *path = getenv("GDL_NET_SHOT");
        shot = 1;
        if (path && *path && gdl_gl_save_window(path, dw, dh) == 0)
            printf("gdl: net: the notice \"%s\" saved to %s\n", text, path);
    }
    {
        unsigned was = gdl_gl_swap_begin();
        SDL_GL_SwapWindow(win);
        gdl_gl_swap_end(was);
    }
}

static void save_canvas(const char *path);
void gdl_title_restart(int code, const char *next); /* net_title.c */

/* Hardware tests: GDL_NET_PAGE_SECS=<n> lets a page that waits for a
 * button (a session's end, a refusal) go on by itself after n seconds, as
 * if pressed, so a console run without anyone at it goes on to the start
 * screen. 0 when unset. */
static uint64_t page_until(void)
{
    const char *e = getenv("GDL_NET_PAGE_SECS");
    int n = e ? atoi(e) : 0;
    return n > 0 ? SDL_GetTicks64() + (uint64_t)n * 1000u : 0;
}

/* The session ended on this console (the host ended it, removed this
 * console, or the link was lost): say so until the player presses a button
 * or closes the window; then net.c goes back to the start screen
 * (gdl_net_title_hook). Headless the page is only logged (and saved with
 * GDL_NET_END_SHOT=<file.ppm>), with no wait. */
static void end_hook(const char *title, const char *line)
{
    const char *shot = getenv("GDL_NET_END_SHOT");

    printf("gdl: net: shown: %s\n", title);
    fflush(stdout);
    if (screen_open() != 0)
        return;
    g.s.page = UI_NET_ENDED;
    g.s.online = gdl_net_room_code() && *gdl_net_room_code(); /* the page's ONLINE GAME or LAN GAME */
    g.s.end_title = title;
    g.s.end_line = line;
    g.s.end_back = 1;
    g.held = ~0u;
    if (shot && *shot) {
        g.s.t = 31.0;
        ui_net_draw(&g.c, &g.s);
        save_canvas(shot);
    }
    for (uint64_t until = page_until(); !gdl_config.headless;) {
        if (!gdl_platform_poll())
            break;
        if (pressed() & (B_OK | B_BACK | B_START))
            break;
        if (until && SDL_GetTicks64() >= until) {
            printf("gdl: net: the page went on by itself (GDL_NET_PAGE_SECS)\n");
            break;
        }
        screen_present();
        SDL_Delay(5);
    }
    screen_close();
}

/* The canvas as it is to a PPM file (GDL_NET_SHOT, for headless tests). */
static void save_canvas(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        unsigned char b[3] = {(unsigned char)(g.px[i] >> 16), (unsigned char)(g.px[i] >> 8), (unsigned char)g.px[i]};
        fwrite(b, 1, 3, f);
    }
    fclose(f);
    printf("gdl: net: the page saved to %s\n", path);
}

/* The host couldn't let this console in (another build, or no room): say
 * why until a button is pressed. back: the press goes back to the start
 * screen, else the game closes after it. Headless, with GDL_NET_SHOT the
 * page is saved and there is no wait. 1 if there was something to say. */
static int refused_page(int back)
{
    const char *line = NULL, *title = gdl_net_refused(&line), *shot = getenv("GDL_NET_SHOT");

    if (!title)
        return 0;
    printf("gdl: net: shown: %s\n", title);
    fflush(stdout);
    g.s.page = UI_NET_REFUSED;
    g.s.end_title = title;
    g.s.end_line = line;
    g.s.end_back = back;
    g.held = ~0u;
    if (shot && *shot) {
        g.s.t = 31.0;
        ui_net_draw(&g.c, &g.s);
        save_canvas(shot);
    }
    if (gdl_config.headless)
        return 1;
    for (uint64_t until = page_until();;) {
        if (!gdl_platform_poll())
            break;
        if (pressed() & (B_OK | B_BACK | B_START))
            break;
        if (until && SDL_GetTicks64() >= until) {
            printf("gdl: net: the page went on by itself (GDL_NET_PAGE_SECS)\n");
            break;
        }
        screen_present();
        SDL_Delay(5);
    }
    g.held = ~0u;
    return 1;
}

/* Use the same alphabet as clipboard and invite-link validation. */
static const char room_letters[] = GDL_INVITE_LETTERS;

/* Cross-save keeps its existing key-state input. Room codes use key events
 * below so a short tap and the keyboard layout are preserved. */
static int typed_keys(int any)
{
    static Uint8 was[SDL_NUM_SCANCODES];
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    int got = 0;

    for (int sc = 0; sc < SDL_NUM_SCANCODES; sc++) {
        int c = 0;
        if (!k[sc] || was[sc]) {
            was[sc] = k[sc];
            continue;
        }
        was[sc] = 1;
        if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
            c = 'A' + (sc - SDL_SCANCODE_A);
        else if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)
            c = '1' + (sc - SDL_SCANCODE_1);
        else if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9)
            c = '1' + (sc - SDL_SCANCODE_KP_1);
        else if (any && (sc == SDL_SCANCODE_0 || sc == SDL_SCANCODE_KP_0))
            c = '0';
        else if (sc == SDL_SCANCODE_BACKSPACE)
            c = '\b';
        if (c && (c == '\b' || any || strchr(room_letters, c)))
            got = c;
    }
    return got;
}

/* Room-code text must not also operate a game binding. With the default
 * bindings, T is D-pad Up; applying both inputs turns a freshly typed T
 * into U. Consume logical key-down events rather than polling held keys,
 * which also misses a press released before the next poll. */
static int code_keyboard;
static unsigned code_action;
static int code_event(const void *e)
{
    const SDL_Event *ev = (const SDL_Event *)e;
    SDL_Keycode key;
    int c = 0, pos;

    if (ev->type != SDL_KEYDOWN)
        return 0;
    key = ev->key.keysym.sym;
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE) {
        code_keyboard = 1;
        if (!ev->key.repeat && !code_action)
            code_action = key == SDLK_ESCAPE ? B_BACK : B_START;
        return 1;
    }
    if (key >= SDLK_a && key <= SDLK_z)
        c = 'A' + (key - SDLK_a);
    else if (key >= SDLK_0 && key <= SDLK_9)
        c = '0' + (key - SDLK_0);
    else if (key >= SDLK_KP_1 && key <= SDLK_KP_9)
        c = '1' + (key - SDLK_KP_1);
    else if (key == SDLK_KP_0)
        c = '0';
    else if (key == SDLK_BACKSPACE)
        c = '\b';
    if (!c)
        return 0; /* Arrow keys and controllers keep their normal bindings. */

    /* SDL's merged keyboard/pad state still sees these physical keys. */
    code_keyboard = 1;
    if (ev->key.repeat)
        return 1;
    if (ev->key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) {
        if (key == SDLK_v) {
            char pasted[7];
            char *t = SDL_GetClipboardText();
            if (gdl_invite_from_text(t, pasted)) {
                memcpy(g.s.code, pasted, 7);
                g.s.code_pos = 5;
                g.s.note = "Pasted. Press Enter to join.";
            } else {
                g.s.note = "The clipboard holds no room code or invite link.";
            }
            SDL_free(t);
        }
        return 1;
    }

    pos = g.s.code_pos;
    if (c == '\b') {
        if (!g.s.code[pos] && pos > 0)
            pos = --g.s.code_pos;
        g.s.code[pos] = 0;
    } else if (strchr(room_letters, c)) {
        g.s.code[pos] = (char)c;
        if (pos < 5)
            g.s.code_pos++;
    }
    return 1;
}

/* Join online: type a room code or use the pad to pick each letter.
 * Return 1 with all six letters, or 0 when the player backs out. */
static int code_entry(char *code)
{
    int (*old_hook)(const void *) = gdl_event_hook;
    int n = (int)strlen(room_letters);

    const char *last = getenv("GDL_NET_LAST_ROOM");

    g.s.page = UI_NET_CODE;
    memset(g.s.code, 0, sizeof g.s.code);
    g.s.code_pos = 0;
    if (!code[0])
        g.s.note = NULL; /* else the last try's note: why it failed */
    /* The code tried last, or the last room's (a session ended and the game
     * started again, net_title.c), filled in: rejoining is one press. */
    if (!code[0] && last && strlen(last) == 6 && strspn(last, room_letters) == 6) {
        memcpy(code, last, 7);
        g.s.note = "The last room's code is filled in.";
    }
    if (strlen(code) == 6 && strspn(code, room_letters) == 6) {
        memcpy(g.s.code, code, 6);
        g.s.code_pos = 5;
    }
    g.held = ~0u;
    gdl_event_hook = code_event;
    for (;;) {
        unsigned b;
        int pos;
        char *ch;

        code_keyboard = 0;
        code_action = 0;
        if (!gdl_platform_poll()) {
            gdl_event_hook = old_hook;
            screen_close();
            exit(0);
        }
        b = pressed();
        if (code_keyboard)
            b = 0;
        b |= code_action;
        pos = g.s.code_pos;
        ch = &g.s.code[pos];
        if (b & (B_UP | B_DOWN)) {
            const char *at = *ch ? strchr(room_letters, *ch) : NULL;
            int i = !at ? (b & B_UP ? 0 : n - 1) : ((int)(at - room_letters) + (b & B_UP ? 1 : n - 1)) % n;
            *ch = room_letters[i];
        }
        if ((b & B_LEFT) && pos > 0)
            g.s.code_pos--;
        if ((b & B_RIGHT) && pos < 5 && *ch)
            g.s.code_pos++;
        if (b & B_BACK) {
            gdl_event_hook = old_hook;
            return 0;
        }
        if (b & (B_OK | B_START)) {
            if (strlen(g.s.code) == 6) {
                memcpy(code, g.s.code, 7);
                gdl_event_hook = old_hook;
                return 1;
            }
            if (*ch && pos < 5)
                g.s.code_pos++;
        }
        screen_present();
        SDL_Delay(5);
    }
}

/* Find a game: the public games of this version (net.c's gdl_net_browse),
 * up and down pick one, A joins it, Y joins the first open one, X asks
 * again, B goes back. 1 with the chosen room's code in code. */
static int find_page(char *code)
{
    static GdlNetBrowse b;
    static uint64_t note_until;
    char sel_code[8] = {0};
    int refresh = 0;

    g.s.page = UI_NET_FIND;
    g.s.find_sel = 0;
    g.s.find_note = NULL;
    memset(&b, 0, sizeof b);
    g.held = ~0u;
    for (;;) {
        unsigned k;
        int pick = -1;

        if (!gdl_platform_poll()) {
            gdl_net_browse_stop();
            screen_close();
            exit(0);
        }
        k = pressed();
        gdl_net_browse(&b, refresh);
        refresh = 0;
        g.s.find_state = b.state == GDL_NET_BROWSE_LISTED ? 1 : b.state == GDL_NET_BROWSE_FAILED ? 2 : 0;
        g.s.find_n = b.n;
        g.s.find_total = b.total;
        if (b.state == GDL_NET_BROWSE_FAILED)
            g.s.find_note = b.note;
        else if (SDL_GetTicks64() >= note_until)
            g.s.find_note = NULL;
        for (int i = 0; i < b.n && i < UI_NET_FIND_MAX; i++) {
            UiNetGame *o = &g.s.find[i];
            const GdlNetListed *l = &b.rooms[i];
            memcpy(o->code, l->code, sizeof o->code);
            gdl_net_room_name(l->name, o->name, (int)sizeof o->name);
            o->players = l->players;
            o->max_players = l->max_players;
            o->in_game = l->in_game;
            o->locked = l->locked;
            o->difficulty = l->difficulty;
            o->mp_mode = l->mp_mode;
            o->ping_ms = l->ping_ms;
        }
        /* The list reorders as it updates: the pick stays on its room. */
        if (sel_code[0] && b.state == GDL_NET_BROWSE_LISTED) {
            for (int i = 0; i < b.n; i++)
                if (!strcmp(b.rooms[i].code, sel_code))
                    g.s.find_sel = i;
        }
        if (g.s.find_sel >= b.n)
            g.s.find_sel = b.n > 0 ? b.n - 1 : 0;
        if ((k & B_UP) && g.s.find_sel > 0)
            g.s.find_sel--;
        if ((k & B_DOWN) && g.s.find_sel + 1 < b.n)
            g.s.find_sel++;
        if (g.s.find_sel < b.n)
            memcpy(sel_code, b.rooms[g.s.find_sel].code, sizeof sel_code);
        if (k & B_BACK) {
            gdl_net_browse_stop();
            return 0;
        }
        if (k & B_X) {
            if (b.state == GDL_NET_BROWSE_FAILED) {
                gdl_net_browse_stop();
                memset(&b, 0, sizeof b);
            } else {
                refresh = 1;
            }
        }
        if ((k & B_Y) && b.state == GDL_NET_BROWSE_LISTED) {
            pick = gdl_net_browse_open(&b);
            if (pick < 0) {
                g.s.find_note = "No open game right now.";
                note_until = SDL_GetTicks64() + 2500;
            }
        }
        if ((k & (B_OK | B_START)) && b.state == GDL_NET_BROWSE_LISTED && b.n > 0) {
            const GdlNetListed *l = &b.rooms[g.s.find_sel];
            if (l->in_game || l->locked || l->players >= l->max_players) {
                g.s.find_note = l->in_game ? "That game has started: try it again once it's back in its lobby."
                                : l->locked ? "That game is closed to new players."
                                            : "That game is full.";
                note_until = SDL_GetTicks64() + 2500;
            } else {
                pick = g.s.find_sel;
            }
        }
        if (pick >= 0) {
            memcpy(code, b.rooms[pick].code, 7);
            printf("gdl: net: joining public room %s\n", code);
            fflush(stdout);
            gdl_net_browse_stop();
            return 1;
        }
        screen_present();
        SDL_Delay(5);
    }
}

/* A session: 0 once it started, else back to the menu. */
static int run_lobby(void)
{
    int r;

    gdl_net_lobby_hook = lobby_hook;
    g.held = ~0u; /* the press that chose this is not the next one */
    r = gdl_net_start();
    gdl_net_lobby_hook = NULL;
    if (r == 0 && gdl_net_active()) {
        gdl_net_desync_hook = desync_hook;
        gdl_net_end_hook = end_hook;
        gdl_net_title_hook = gdl_title_restart;
    }
    return r == 0 && gdl_net_active() ? 0 : -1;
}

/* ---- updates (the Switch, and the Linux folder build; docs/updater.md) ---- */

/* The release asset this build installs: gdl.nro replaces itself; the
 * Linux folder build takes its tarball (src/update/update_linux.c). */
/* Android has no updater (the store or the player's sideload updates it). */
#if defined(__linux__) && !defined(__SWITCH__) && !defined(__ANDROID__)
#define UPD_ASSET GDL_UPDATE_LINUX_ASSET
#define UPD_LINUX 1
#include <unistd.h>
#else
#define UPD_ASSET "gdl.nro"
#endif

enum { UPD_NONE, UPD_CHECKING, UPD_AVAILABLE, UPD_DOWNLOADING, UPD_READY, UPD_FAILED };

static struct {
    volatile int state;
    GdlRelease rel;
    char err[400];
    char path[512], next[540]; /* this NRO, and the new one beside it */
    volatile long long got, total;
    volatile int quit;     /* exit: the download stops at its next block */
    SDL_Thread *thread;    /* the check or the download, joined at exit */
} upd;

/* At exit, before the platform's own shutdown (atexit runs the other way
 * round): no thread of this run may outlive it, and libcurl's TLS service
 * is closed, since the Homebrew Menu starts the next NRO in this same
 * process (docs/switch.md, "Starting again from the Homebrew Menu"). A
 * check still waiting on its connection holds the exit up to its 15 s
 * connect timeout. */
static void upd_join(void)
{
    upd.quit = 1;
    if (upd.thread) {
        SDL_WaitThread(upd.thread, NULL);
        upd.thread = NULL;
    }
    gdl_http_cleanup();
}

/* A finished check or download's thread, joined before the next starts. */
static int upd_start(SDL_ThreadFunction fn, const char *name)
{
    static int registered;

    if (upd.thread) {
        SDL_WaitThread(upd.thread, NULL);
        upd.thread = NULL;
    }
    if (!registered) {
        atexit(upd_join);
        registered = 1;
    }
    upd.thread = SDL_CreateThread(fn, name, NULL);
    return upd.thread ? 0 : -1;
}

/* gdl.ini's folder, where update-token.txt may be. */
static const char *user_dir(void)
{
    static char d[1024];
    size_t n;

    snprintf(d, sizeof d, "%s", gdl_config_path());
    n = strlen(d);
    while (n > 0 && d[n - 1] != '/' && d[n - 1] != '\\')
        n--;
    while (n > 0 && (d[n - 1] == '/' || d[n - 1] == '\\'))
        n--;
    d[n] = 0;
    return d[0] ? d : NULL;
}

static const char *settings_dir(void)
{
    return user_dir();
}

static int SDLCALL upd_check_thread(void *u)
{
    int newer = 0;

    (void)u;
    if (gdl_update_fetch(gdl_update_url(gdl_setting("GDL_UPDATE_URL")), gdl_update_token(user_dir()), &upd.rel,
                         &newer, upd.err, (int)sizeof upd.err) != 0) {
        printf("gdl: update check: %s\n", upd.err);
        upd.state = UPD_NONE;
    } else if (!newer) {
        printf("gdl: update check: v%s is the latest\n", gdl_update_current());
        upd.state = UPD_NONE;
    } else if (!gdl_update_notify_only(gdl_setting("GDL_UPDATE_MODE")) &&
               (!gdl_release_asset(&upd.rel, UPD_ASSET) || !gdl_release_asset(&upd.rel, "SHA256SUMS"))) {
        printf("gdl: update check: v%s has no %s and SHA256SUMS\n", upd.rel.version, UPD_ASSET);
        upd.state = UPD_NONE;
    } else {
        printf("gdl: update check: v%s is available\n", upd.rel.version);
        upd.state = UPD_AVAILABLE;
    }
    fflush(stdout);
    return 0;
}

static int upd_progress(void *u, long long got, long long total)
{
    (void)u;
    upd.got = got;
    upd.total = total;
    return upd.quit;
}

static int SDLCALL upd_download_thread(void *u)
{
    (void)u;
#ifdef UPD_LINUX
    /* The tarball checked, unpacked and swapped in, all or nothing; the
     * disc, gdl.iso, saves and settings are never touched. */
    upd.state = gdl_update_linux_apply(&upd.rel, upd.path, gdl_update_token(user_dir()), upd_progress, NULL, NULL, 0,
                                       upd.err, (int)sizeof upd.err) == 0
                    ? UPD_READY
                    : UPD_FAILED;
    return 0;
#endif
    /* Writes only gdl.nro.new beside this NRO: saves, settings, the disc
     * and the data built from it on first run are never touched. */
    upd.state = gdl_update_self_download(&upd.rel, "gdl.nro", upd.path, gdl_update_token(user_dir()), upd_progress,
                                         NULL, upd.err, (int)sizeof upd.err) == 0
                    ? UPD_READY
                    : UPD_FAILED;
    return 0;
}

/* Looks for a newer release on a thread while the menu shows: release
 * builds on the Switch only ([update] check = 0 turns it off), and only
 * when this NRO's own path on the SD card is known. */
static void upd_begin(void)
{
#ifdef __SWITCH__
    const char *on = gdl_setting("GDL_UPDATE_CHECK");
    const char *self = gdl_nx_self;
    size_t n = self ? strlen(self) : 0;

    if (!gdl_version_is_release(gdl_update_current()) || (on && !strcmp(on, "0")) || !gdl_http_available())
        return;
    if (gdl_update_notify_only(gdl_setting("GDL_UPDATE_MODE"))) {
        self = "sdmc:/switch/gdl.nro"; /* never written in notify mode */
        n = strlen(self);
    }
    if (n < 5 || strncmp(self, "sdmc:/", 6) != 0 || strcmp(self + n - 4, ".nro") != 0) {
        printf("gdl: update check: this NRO's path isn't known (%s)\n", self ? self : "no argv[0]");
        return;
    }
    /* The sockets come up here, on the main thread, as the LAN screens
     * bring them up: started first on the check thread, libnx faulted in
     * socketInitialize (tmemCreate) on hardware, once the update had
     * restarted the NRO without nxlink's sockets already up. */
    if (gdl_nx_sockets() != 0) {
        printf("gdl: update check: no network\n");
        return;
    }
    snprintf(upd.path, sizeof upd.path, "%s", self);
    snprintf(upd.next, sizeof upd.next, "%s.new", self);
    upd.state = UPD_CHECKING;
    if (upd_start(upd_check_thread, "update-check") != 0)
        upd.state = UPD_NONE;
#elif defined(UPD_LINUX)
    /* Release builds, where the game's own folder can be written (a
     * folder the player unpacked; not a system or read-only install). */
    const char *on = gdl_setting("GDL_UPDATE_CHECK");
    char *base;
    size_t n;

    if (!gdl_version_is_release(gdl_update_current()) || (on && !strcmp(on, "0")) || !gdl_http_available())
        return;
    base = SDL_GetBasePath();
    if (!base)
        return;
    snprintf(upd.path, sizeof upd.path, "%s", base);
    SDL_free(base);
    n = strlen(upd.path);
    while (n > 1 && upd.path[n - 1] == '/')
        upd.path[--n] = 0;
    if (!gdl_update_notify_only(gdl_setting("GDL_UPDATE_MODE")) && access(upd.path, W_OK) != 0) {
        printf("gdl: update check: %s can't be written, so it isn't updated from here\n", upd.path);
        return;
    }
    gdl_update_linux_cleanup(upd.path);
    upd.state = UPD_CHECKING;
    if (upd_start(upd_check_thread, "update-check") != 0)
        upd.state = UPD_NONE;
#endif
}

/* The new gdl.nro is checked and beside this one: it takes this one's
 * place, and the loader starts it next. */
#ifdef __SWITCH__
/* 1 when an update starts the new version itself: [update] restart = 1
 * and the loader takes a next NRO. Otherwise (the default) it quits. */
static int upd_restarts(void)
{
    const char *restart = gdl_setting_or_default("GDL_UPDATE_RESTART");

    return restart && !strcmp(restart, "1") && envHasNextLoad();
}
#endif

static void upd_finish(void)
{
#ifdef __SWITCH__
    static char argv[560], note[200];

    romfsExit(); /* the romfs is read from this NRO's file */
    if (gdl_update_replace(upd.path, upd.next, upd.err, (int)sizeof upd.err) != 0) {
        romfsInit();
        remove(upd.next);
        g.s.update_step = UI_NET_UPD_FAILED;
        g.s.update_note = upd.err;
        return;
    }
    printf("gdl: updated %s to v%s\n", upd.path, upd.rel.version);
    fflush(stdout);
    /* Nothing this run handed a system service may outlive it: the loader
     * starts the next NRO in this same process. On the test Switch the restarted
     * NRO twice faulted writing fresh heap memory (docs/updater.md). */
    gdl_http_cleanup();
    gdl_nx_sockets_exit();
    if (upd_restarts()) {
        snprintf(argv, sizeof argv, "\"%s\"", upd.path);
        if (R_SUCCEEDED(envSetNextLoad(upd.path, argv))) {
            printf("gdl: update: starting v%s\n", upd.rel.version);
            fflush(stdout);
            g.s.update_step = UI_NET_UPD_RESTART;
            g.s.update_note = "Starting the new version.";
            g.last_draw = 0;
            screen_present();
            screen_close();
            gdl_platform_shutdown();
            exit(0);
        }
    }
    /* The default ([update] restart = 0): quit, and the player starts the
     * new version from a fresh Homebrew Menu. A second gdl.nro started in
     * the same Homebrew Menu session crashes (docs/updater.md, known
     * issue), so the menu must be closed first. */
    snprintf(note, sizeof note, "Updated. Close the Homebrew Menu (HOME, then X) and start the game again.");
    g.s.update_step = UI_NET_UPD_RESTART;
    g.s.update_note = note;
#elif defined(UPD_LINUX)
    static char note[200];

    /* Already in place (upd_download_thread): this run keeps its own copy
     * of the old files until it exits. */
    printf("gdl: updated %s to v%s\n", upd.path, upd.rel.version);
    fflush(stdout);
    snprintf(note, sizeof note, "Updated to v%s. The game closes now; start it again from Steam or the launcher.",
             upd.rel.version);
    g.s.update_step = UI_NET_UPD_RESTART;
    g.s.update_note = note;
#endif
}

/* The update page: ask, download, then restart or say why not. */
static void upd_page(void)
{
    g.s.page = UI_NET_UPDATE;
    g.s.update_step = UI_NET_UPD_ASK;
    g.s.update_note = NULL;
    if (gdl_update_notify_only(gdl_setting("GDL_UPDATE_MODE"))) {
        /* Notify mode: the release page, nothing downloaded. */
        g.s.update_step = UI_NET_UPD_NOTIFY;
        g.s.update_note = upd.rel.page;
    }
    g.s.update_frac = 0;
    /* The release's notes, scrolled by up and down (held, it goes on). */
    g.s.update_notes = upd.rel.notes;
    g.s.update_scroll = 0;
#ifdef __SWITCH__
    g.s.update_restarts = upd_restarts();
#endif
    g.held = ~0u;
    for (;;) {
        unsigned b;

        if (!gdl_platform_poll()) {
            screen_close();
            exit(0);
        }
        b = pressed();
        if (g.s.update_step == UI_NET_UPD_ASK) {
            if (b & B_BACK)
                break;
            if (g.held & (B_UP | B_DOWN)) {
                static uint64_t last;
                uint64_t now = SDL_GetTicks64();
                float most = ui_net_update_scroll_max(&g.c, &g.s);
                /* A press moves a line; held, 400 units a second. */
                float d = b & (B_UP | B_DOWN) ? 22.0f : (float)(now - last) * 0.4f;
                g.s.update_scroll += g.held & B_DOWN ? d : -d;
                if (g.s.update_scroll > most)
                    g.s.update_scroll = most;
                if (g.s.update_scroll < 0)
                    g.s.update_scroll = 0;
                last = now;
            }
            if (b & (B_OK | B_START)) {
                upd.got = 0;
                upd.total = -1;
                upd.state = UPD_DOWNLOADING;
                if (upd_start(upd_download_thread, "update") == 0) {
                    g.s.update_step = UI_NET_UPD_DOWNLOADING;
                } else {
                    upd.state = UPD_AVAILABLE;
                }
            }
        } else if (g.s.update_step == UI_NET_UPD_DOWNLOADING) {
            g.s.update_frac = upd.total > 0 ? (double)upd.got / (double)upd.total : 0.0;
            if (upd.state == UPD_READY) {
                upd_finish();
            } else if (upd.state == UPD_FAILED) {
                printf("gdl: update: %s\n", upd.err);
                fflush(stdout);
                g.s.update_step = UI_NET_UPD_FAILED;
                g.s.update_note = upd.err;
            }
        } else if (g.s.update_step == UI_NET_UPD_FAILED || g.s.update_step == UI_NET_UPD_NOTIFY) {
            if (b & (B_BACK | B_OK | B_START)) {
                upd.state = UPD_AVAILABLE;
                break;
            }
        } else if (b & (B_OK | B_BACK | B_START)) {
            screen_close();
            exit(0);
        }
        screen_present();
        SDL_Delay(5);
    }
    g.s.page = UI_NET_MENU;
    g.held = ~0u;
}

/* ---- reporting a problem (docs/report.md) ---- */

static UiReport report_state;

/* The report's text box: typed text and its keys, on a keyboard. Enter
 * goes on, Shift+Enter is a new line, Escape goes back; a pad's START and
 * B too. Every key is the box's while it shows, so typing never presses
 * the menu's buttons. */
static volatile unsigned report_keys;
/* The on-screen keyboard (screen_kb): a tap asks for it, its Enter puts
 * it away. */
static volatile int report_tap, report_kb_done;

static int report_event(const void *e)
{
    const SDL_Event *ev = (const SDL_Event *)e;
    UiReport *s = g.report;

    if (s && s->step == UI_REP_TYPE && s->screen_kb) {
        /* Only the keyboard's own keys while it is up: the pad's buttons
         * still go to the page. */
        if (ev->type == SDL_TEXTINPUT && SDL_IsTextInputActive()) {
            ui_report_type(s, ev->text.text);
            return 1;
        }
        if (ev->type == SDL_KEYDOWN && SDL_IsTextInputActive()) {
            SDL_Keycode k = ev->key.keysym.sym;
            if (k == SDLK_BACKSPACE) {
                ui_report_backspace(s);
                return 1;
            }
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                report_kb_done = 1;
                return 1;
            }
        }
        if (ev->type == SDL_FINGERDOWN)
            report_tap = 1;
        return 0;
    }
    if (!s || s->step != UI_REP_TYPE || !s->keyboard)
        return 0;
    if (ev->type == SDL_TEXTINPUT) {
        ui_report_type(s, ev->text.text);
        return 1;
    }
    if (ev->type == SDL_KEYDOWN) {
        SDL_Keycode k = ev->key.keysym.sym;
        if (k == SDLK_BACKSPACE)
            ui_report_backspace(s);
        else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && (ev->key.keysym.mod & KMOD_SHIFT))
            ui_report_type(s, "\n");
        else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && !ev->key.repeat)
            report_keys |= UI_REP_B_START;
        else if (k == SDLK_ESCAPE && !ev->key.repeat)
            report_keys |= UI_REP_B_BACK;
        return 1;
    }
    if (ev->type == SDL_KEYUP)
        return 1;
    if (ev->type == SDL_CONTROLLERBUTTONDOWN) {
        if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_START)
            report_keys |= UI_REP_B_START;
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_B)
            report_keys |= UI_REP_B_BACK;
    }
    return 0;
}

static unsigned report_buttons(unsigned b)
{
    unsigned r = 0;

    if (b & B_UP)
        r |= UI_REP_B_UP;
    if (b & B_DOWN)
        r |= UI_REP_B_DOWN;
    if (b & B_LEFT)
        r |= UI_REP_B_LEFT;
    if (b & B_RIGHT)
        r |= UI_REP_B_RIGHT;
    if (b & B_OK)
        r |= UI_REP_B_OK;
    if (b & B_BACK)
        r |= UI_REP_B_BACK;
    if (b & B_START)
        r |= UI_REP_B_START;
    if (b & B_X)
        r |= UI_REP_B_X;
    return r;
}

#ifdef __SWITCH__
/* The Switch's own keyboard, over the game, for what happened. It takes
 * at most 500 characters (hardware run: a longer limit or initial text is
 * refused), so up to 500 it edits the whole text, and past that each
 * opening adds to it, up to GDL_REPORT_DESC_MAX in all. */
#define SWKBD_MAX 500

static void report_swkbd(UiReport *s)
{
    static char out[SWKBD_MAX * 4 + 1];
    SwkbdConfig kbd;
    size_t have = 0;
    int add;

    for (const char *p = s->text; *p; p++)
        have += ((unsigned char)*p & 0xC0) != 0x80;
    add = have > SWKBD_MAX;
    if (have >= GDL_REPORT_DESC_MAX) {
        printf("gdl: report: the description is full (%d characters)\n", GDL_REPORT_DESC_MAX);
        fflush(stdout);
        return;
    }
    if (R_FAILED(swkbdCreate(&kbd, 0)))
        return;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetType(&kbd, SwkbdType_All);
    swkbdConfigSetStringLenMax(&kbd, add && GDL_REPORT_DESC_MAX - have < SWKBD_MAX ? (u32)(GDL_REPORT_DESC_MAX - have)
                                                                                    : SWKBD_MAX);
    swkbdConfigSetGuideText(&kbd, add ? "More about what happened" : "What happened?");
    swkbdConfigSetHeaderText(&kbd, add ? "This is added to what you wrote." : "What happened? What were you doing?");
    swkbdConfigSetInitialText(&kbd, add ? "" : s->text);
    if (R_SUCCEEDED(swkbdShow(&kbd, out, sizeof out))) {
        if (add) {
            if (out[0]) {
                ui_report_type(s, "\n");
                ui_report_type(s, out);
            }
        } else {
            ui_report_set_text(s, out);
        }
        printf("gdl: report: the keyboard gave %u bytes\n", (unsigned)strlen(s->text));
    } else {
        printf("gdl: report: the keyboard was closed without OK\n");
    }
    fflush(stdout);
    swkbdClose(&kbd);
}
#endif

/* The settings folder (gdl.ini's) and the run files' folder. */
static const char *settings_dir(void);

/* The report's pages, from "Report a problem" (or the crash prompt) until
 * the player is done; then back to the menu. */
static void report_page(int from_crash)
{
    UiReport *s = &report_state;
    const char *dirs[3];
    const char *gpu = (const char *)GLF(GetString)(GL_RENDERER);
    const char *sd = settings_dir();

    dirs[0] = gdl_run_dir();
    dirs[1] = sd && strcmp(sd, gdl_run_dir()) != 0 ? sd : NULL;
    dirs[2] = NULL;
#ifdef __SWITCH__
    s->switch_buttons = 1;
    s->keyboard = 0;
    /* The sockets come up on the main thread (upd_begin says why). */
    if (gdl_nx_sockets() != 0)
        printf("gdl: report: no network; a report will be saved instead\n");
#elif defined(__ANDROID__)
    /* The pad goes on, as on the Switch; OK or a tap on the page brings up
     * Android's on-screen keyboard, which types into the box. */
    s->switch_buttons = g.s.switch_buttons;
    s->keyboard = 0;
    s->screen_kb = 1;
    s->deck = 0;
#else
    s->switch_buttons = g.s.switch_buttons;
    s->keyboard = 1;
    s->deck = strcmp(gdl_report_platform(), "steamdeck") == 0;
#endif
    s->launcher = 0;
    /* A report that can't go is saved with the run files (the Switch's
     * sdmc:/switch/gdl, the settings folder elsewhere). */
    ui_report_open(s, dirs, getenv("GDL_LOG"), gpu, gdl_run_dir(),
                   gdl_report_url(gdl_setting("GDL_REPORT_URL")), from_crash);
    printf("gdl: report: %d files%s\n", gdl_report_count(&s->rep), from_crash ? " (after a crash)" : "");
    fflush(stdout);
    g.report = s;
    gdl_event_hook = report_event;
    g.held = ~0u;
    report_keys = 0;
    report_tap = report_kb_done = 0;
    for (;;) {
        unsigned b;
        int r;

        if (!gdl_platform_poll()) {
            ui_report_close(s);
            screen_close();
            exit(0);
        }
        b = pressed();
        if (s->step == UI_REP_TYPE && s->keyboard) {
            /* The keyboard's letters are also the pad's buttons: only the
             * box's own keys count here. */
            if (!SDL_IsTextInputActive())
                SDL_StartTextInput();
            b = 0;
        } else if (s->step == UI_REP_TYPE && s->screen_kb) {
            if (report_tap && !SDL_IsTextInputActive())
                SDL_StartTextInput();
            if (report_kb_done && SDL_IsTextInputActive())
                SDL_StopTextInput();
        } else if (SDL_IsTextInputActive()) {
            SDL_StopTextInput();
        }
        report_tap = report_kb_done = 0;
        s->typing = s->screen_kb && SDL_IsTextInputActive();
        r = ui_report_input(s, report_buttons(b) | report_keys);
        report_keys = 0;
        ui_report_poll(s);
        if (r != UI_REP_KEEP)
            g.held = ~0u;
        if (r == UI_REP_CLOSE)
            break;
#ifdef __SWITCH__
        if (r == UI_REP_KEYBOARD)
            report_swkbd(s);
#else
        /* OK brings the on-screen keyboard up, or puts it away. */
        if (r == UI_REP_KEYBOARD) {
            if (SDL_IsTextInputActive())
                SDL_StopTextInput();
            else
                SDL_StartTextInput();
        }
#endif
        if (r == UI_REP_OPEN_URL && SDL_OpenURL(s->url_full) != 0)
            printf("gdl: report: no browser to open the issue form (%s)\n", SDL_GetError());
        screen_present();
        SDL_Delay(5);
    }
    if (SDL_IsTextInputActive())
        SDL_StopTextInput();
    gdl_event_hook = NULL;
    g.report = NULL;
    ui_report_close(s);
    g.s.page = UI_NET_MENU;
    g.held = ~0u;
}

/* "Saves" (docs/cross-save.md): export, import, restore, upload, download and sync, until
 * the player backs out; then the menu. Only here, before any session: the
 * start screen is never up during one, and the import refuses then too
 * (gdl_xapi_save_io). */
const char *gdl_xapi_user_dir(void); /* src/platform/xdk/xapi/file.c */

/* ---- cross-save's sync key (docs/cross-save.md, launcher/saves_sync.c) ---- */

/* The pull when the start screen opens, on a thread while the menu shows. */
static struct {
    SavesSync r;
    SDL_Thread *thread;
    volatile int done;
    char note[300];
} boot;

static int SDLCALL boot_thread(void *u)
{
    (void)u;
    saves_sync_run(&boot.r);
    boot.done = 1;
    return 0;
}

static void sync_fill(SavesSync *r, int push_only)
{
    memset(r, 0, sizeof *r);
    snprintf(r->url, sizeof r->url, "%s", gdl_sync_url(gdl_setting("GDL_SYNC_URL"), gdl_setting("GDL_REPORT_URL")));
    snprintf(r->user, sizeof r->user, "%s", gdl_xapi_user_dir());
    snprintf(r->key, sizeof r->key, "%s", saves_sync_key());
    r->io = gdl_xapi_save_io();
    r->push_only = push_only;
}

/* At exit: this run's saves pushed, if they changed. Nothing is ever taken
 * or asked here; a conflict waits for the next start. */
static void sync_at_exit(void)
{
    SavesSync r;

    if (boot.thread) {
        SDL_WaitThread(boot.thread, NULL);
        boot.thread = NULL;
    }
    saves_sync_free(&boot.r);
    if (!saves_sync_key()[0])
        return;
    sync_fill(&r, 1);
    saves_sync_run(&r);
    printf("gdl: sync: at exit: %s%s%s\n", saves_sync_text(&r),
           r.result == SAVES_SYNC_FAILED && r.err[0] ? " " : "", r.result == SAVES_SYNC_FAILED ? r.err : "");
    fflush(stdout);
    saves_sync_free(&r);
    gdl_http_cleanup();
}

static void boot_begin(void)
{
    static int registered;

    if (!saves_sync_key()[0] || !gdl_http_available())
        return;
    if (!registered) {
        atexit(sync_at_exit);
        registered = 1;
    }
    sync_fill(&boot.r, 0);
    boot.done = 0;
    boot.thread = SDL_CreateThread(boot_thread, "saves-sync", NULL);
    if (boot.thread)
        g.s.sync_note = "Syncing your saves...";
}

static void saves_page(SavesSync *ask);

/* The pull's outcome: a note on the menu, or the ask page. wait: block
 * until it is done (leaving the menu). */
static void boot_poll(int wait)
{
    SavesSync *r = &boot.r;

    if (!boot.thread || (!boot.done && !wait))
        return;
    SDL_WaitThread(boot.thread, NULL);
    boot.thread = NULL;
    printf("gdl: sync: at start: %s%s%s\n", saves_sync_text(r), r->err[0] ? " " : "", r->err);
    fflush(stdout);
    g.s.sync_note = NULL;
    switch (r->result) {
    case SAVES_SYNC_TOOK: g.s.sync_note = "Your saves from your other device are here."; break;
    case SAVES_SYNC_PUSHED: g.s.sync_note = "Your saves are synced."; break;
    case SAVES_SYNC_GONE: g.s.sync_note = "Sync is off: this key's saves are gone from the server."; break;
    case SAVES_SYNC_FAILED:
    case SAVES_SYNC_OFF:
        snprintf(boot.note, sizeof boot.note, "Saves not synced: %s", r->err[0] ? r->err : "no answer.");
        g.s.sync_note = boot.note;
        break;
    case SAVES_SYNC_ASK:
        if (!wait) {
            saves_page(r);
            g.s.sync_note = NULL;
        }
        break;
    default: break;
    }
    saves_sync_free(r);
}

static void saves_page(SavesSync *ask)
{
    static UiSaves s;

    /* ui_report.h's buttons are ui_saves.h's (report_buttons). */
    SDL_COMPILE_TIME_ASSERT(saves_buttons, UI_SAVES_B_OK == UI_REP_B_OK && UI_SAVES_B_X == UI_REP_B_X &&
                                               UI_SAVES_B_RIGHT == UI_REP_B_RIGHT);
    s.switch_buttons = g.s.switch_buttons;
    s.launcher = 0;
#ifdef __ANDROID__
    s.phone = 1;
#endif
    if (ask)
        ui_saves_open_ask(&s, gdl_xapi_user_dir(), gdl_xapi_save_io(), ask);
    else
        ui_saves_open(&s, gdl_xapi_user_dir(), gdl_xapi_save_io(), -1);
    g.saves = &s;
    g.held = ~0u;
    typed_keys(1);
    for (;;) {
        unsigned b;
        int c;

        if (!gdl_platform_poll()) {
            ui_saves_close(&s);
            screen_close();
            exit(0);
        }
        b = report_buttons(pressed());
        c = typed_keys(1);
        if (ctrl_held())
            c = 0;
        if (c && s.step == UI_SAVES_ENTRY) {
            /* A letter typed, not the game's A or B on the keyboard. */
            b = 0;
            ui_saves_type(&s, c);
        }
        ui_saves_poll(&s);
        if (ui_saves_input(&s, b) == UI_SAVES_CLOSE)
            break;
        screen_present();
        SDL_Delay(5);
    }
    ui_saves_close(&s);
    g.saves = NULL;
    g.s.page = UI_NET_MENU;
    g.held = ~0u;
}

/* The first start after a crash: offered once per crash report. */
static void report_crash_prompt(void)
{
    char key[160];
    const char *e = getenv("GDL_REPORT_PROMPT");

    if (e && strcmp(e, "0") == 0)
        return;
    if (!gdl_report_crash_pending(gdl_run_dir(), key, sizeof key))
        return;
    printf("gdl: report: the last run crashed (%s); asking to report it\n", key);
    fflush(stdout);
    gdl_report_crash_seen(gdl_run_dir(), key);
    report_page(1);
}

void gdl_start_screen(void)
{
    const char *frames = getenv("GDL_FRAMES"), *on = gdl_setting("GDL_START_SCREEN");
    uint64_t quit_at;
    int quit_secs;

    if (gdl_config.headless || (frames && *frames && strcmp(frames, "0") != 0) || (on && strcmp(on, "0") == 0) ||
        screen_open() != 0) {
        /* Headless too: the notice draws to the hidden window; the end
         * page is logged, and the run starts again only with GDL_NET_THEN
         * (net_title.c). */
        const char *rec = getenv("GDL_NET_LOBBY_FRAMES");

        gdl_net_notice_hook = notice_hook;
        gdl_net_end_hook = end_hook;
        gdl_net_title_hook = gdl_title_restart;
        if (gdl_config.net && rec && *rec && screen_open() == 0) {
            /* Recording the lobby (frames_save): drawn, as a player sees it. */
            run_lobby();
            screen_close();
        } else if (gdl_config.net || getenv("GDL_NET_CATCHUP")) {
            /* GDL_NET_CATCHUP: a session's log played back (tests, net.c). */
            gdl_net_start();
        }
        /* Refused by the host: say why (no start screen to go back to),
         * then close rather than play alone without saying so. */
        if (gdl_net_refused(NULL) && screen_open() == 0) {
            const char *m = gdl_setting("GDL_NET");
            g.s.online = m && strstr(m, "online") != NULL;
            refused_page(0);
            screen_close();
            printf("gdl: net: the host didn't let this console in; the game closes\n");
            fflush(stdout);
            /* Closes with exit 5, unless GDL_NET_THEN says what the next
             * run does (tests). */
            gdl_net_close(0);
            gdl_title_restart(5, NULL);
            exit(5);
        }
        return;
    }
    gdl_net_notice_hook = notice_hook;
    printf("gdl: start screen\n");
    fflush(stdout);
    if (gdl_config.net) {
        if (run_lobby() == 0) {
            screen_close();
            return;
        }
        /* Started straight into a lobby ([net] mode, GDL_NET) and not let
         * in (removed, mid-game, full, another build or settings): say why,
         * as a join from the menu does, then the menu. */
        refused_page(1);
        g.held = ~0u;
    }
    gdl_config.net = 0;
    g.s.page = UI_NET_MENU;
    g.s.server = gdl_net_server();
    g.s.report_hint = 1;
    g.held = ~0u;
    upd_begin();
    report_crash_prompt();
    boot_begin();
    /* Hardware tests: GDL_START_SCREEN_SECS=<n> quits from the menu after
     * n seconds, once any update check has finished, as a player leaving
     * the update page does (two launches in one Homebrew Menu session,
     * docs/switch.md). GDL_FRAMES skips this screen, and the check with it. */
    quit_secs = getenv("GDL_START_SCREEN_SECS") ? atoi(getenv("GDL_START_SCREEN_SECS")) : 0;
    quit_at = SDL_GetTicks64() + (uint64_t)quit_secs * 1000u;
    for (;;) {
        unsigned b;

        if (!gdl_platform_poll() ||
            (quit_secs > 0 && SDL_GetTicks64() >= quit_at && upd.state != UPD_CHECKING)) {
            if (quit_secs > 0)
                printf("gdl: start screen: quit (GDL_START_SCREEN_SECS=%d)\n", quit_secs);
            fflush(stdout);
            screen_close();
            exit(0);
        }
        boot_poll(0);
        b = pressed();
        g.s.page = UI_NET_MENU;
        g.s.update_version = upd.state == UPD_AVAILABLE ? upd.rel.version : NULL;
        if ((b & B_Y) && g.s.update_version) {
            upd_page();
            continue;
        }
        if (b & B_X) {
            report_page(0);
            continue;
        }
        if (b & B_UP)
            g.s.sel = (g.s.sel + UI_NET_ITEMS - 1) % UI_NET_ITEMS;
        if (b & B_DOWN)
            g.s.sel = (g.s.sel + 1) % UI_NET_ITEMS;
        if (b & (B_OK | B_START)) {
            /* The pull finishes before a game starts: it may replace saves. */
            boot_poll(1);
            if (g.s.sel == UI_NET_PLAY)
                break;
            if (g.s.sel == UI_NET_SAVES) {
                boot_poll(1);
                saves_page(NULL);
                continue;
            }
            if (g.s.sel >= UI_NET_HOST_ONLINE) {
                static char code[7 + 160];
                if (!g.s.server || !*g.s.server) {
                    screen_present();
                    SDL_Delay(5);
                    continue;
                }
                if (g.s.sel == UI_NET_JOIN_ONLINE && !code_entry(code)) {
                    g.held = ~0u;
                    continue;
                }
                if (g.s.sel == UI_NET_FIND_ONLINE && !find_page(code)) {
                    g.s.page = UI_NET_MENU;
                    g.held = ~0u;
                    continue;
                }
                gdl_net_set_online(g.s.sel == UI_NET_HOST_ONLINE ? "" : code);
                gdl_net_configure(g.s.sel == UI_NET_HOST_ONLINE ? 1 : 2);
            } else {
                gdl_net_set_online(NULL);
                gdl_net_configure(g.s.sel == UI_NET_HOST ? 1 : 2);
            }
            if (run_lobby() == 0)
                break;
            refused_page(1); /* the host had another build, or was full */
            g.held = ~0u;
        }
        screen_present();
        SDL_Delay(5);
    }
    printf("gdl: start screen: %s\n", gdl_net_active() ? (g.s.online ? "an online game" : "a LAN game") : "play");
    fflush(stdout);
    screen_close();
}
