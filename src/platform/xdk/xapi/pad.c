/* XAPI pad: XInput on SDL game controllers and the keyboard, or on a
 * deterministic pad script (docs/xapi.md). */
#include "gdl_net.h"
#include "gdl_pad_layout.h"
#include "gdl_platform.h"
#include "xapi_internal.h"
#include "xdk/xapi.h"

#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PORTS 4

XPP_DEVICE_TYPE XDEVICE_TYPE_GAMEPAD_TABLE;

typedef GdlPadState PadState;

/* One script line: from `frame` on, `port` reads `state` (or is gone). */
typedef struct ScriptEvent {
    uint64_t frame;
    int order;
    int port;
    int connected;
    PadState state;
} ScriptEvent;

typedef struct Port {
    int open;          /* a handle is open on it */
    unsigned open_gen; /* the connection it was opened on */
    unsigned gen;      /* bumped on every connect */
    int connected;
    SDL_GameController *gc;
    SDL_JoystickID joy;
    int slot;          /* SDL device index it was opened from */
    DWORD packet;
    PadState last;
    int have_last;
    WORD rumble_left, rumble_right;
} Port;

static Port ports[PORTS];
/* What the game was last told (XGetDevices, XGetDeviceChanges). A port
 * that dropped and came back since counts as removed and inserted. */
static DWORD reported;
static unsigned reported_gen[PORTS];

static int inited;
static int live; /* real pads and the keyboard */
static ScriptEvent *script;
static int script_len;
static int script_on;
static int unplug_leaves; /* GDL_PAD_UNPLUG_LEAVES=1: netrun.py's reference */

/* Pad scripts ---------------------------------------------------------- */

static const struct {
    const char *name;
    WORD bit;
} digital_names[] = {
    {"UP", XINPUT_GAMEPAD_DPAD_UP},        {"DOWN", XINPUT_GAMEPAD_DPAD_DOWN},
    {"LEFT", XINPUT_GAMEPAD_DPAD_LEFT},    {"RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT},
    {"START", XINPUT_GAMEPAD_START},       {"BACK", XINPUT_GAMEPAD_BACK},
    {"LTHUMB", XINPUT_GAMEPAD_LEFT_THUMB}, {"RTHUMB", XINPUT_GAMEPAD_RIGHT_THUMB},
};

static const char *const analog_names[8] = {"A", "B", "X", "Y", "BLACK", "WHITE", "LT", "RT"};

static int script_cmp(const void *a, const void *b)
{
    const ScriptEvent *x = a, *y = b;

    if (x->frame != y->frame)
        return x->frame < y->frame ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

/* Splits *p at blanks; returns the next token or NULL. */
static char *next_token(char **p)
{
    char *s = *p, *t;

    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return NULL;
    t = s;
    while (*s && *s != ' ' && *s != '\t')
        s++;
    if (*s)
        *s++ = 0;
    *p = s;
    return t;
}

static int parse_item(char *tok, ScriptEvent *ev)
{
    char *eq = strchr(tok, '=');
    long v = 255;
    size_t i;

    if (eq) {
        char *end;
        *eq = 0;
        v = strtol(eq + 1, &end, 0);
        if (*end || end == eq + 1)
            return -1;
    }
    for (char *c = tok; *c; c++)
        *c = (char)toupper((unsigned char)*c);
    if (!eq && strcmp(tok, "NONE") == 0)
        return 0;
    if (!eq && strcmp(tok, "UNPLUG") == 0) {
        ev->connected = 0;
        return 0;
    }
    for (i = 0; i < sizeof(digital_names) / sizeof(digital_names[0]); i++)
        if (!eq && strcmp(tok, digital_names[i].name) == 0) {
            ev->state.buttons |= digital_names[i].bit;
            return 0;
        }
    for (i = 0; i < 8; i++)
        if (strcmp(tok, analog_names[i]) == 0) {
            if (v < 0 || v > 255)
                return -1;
            ev->state.analog[i] = (BYTE)v;
            return 0;
        }
    if (!eq || v < -32768 || v > 32767)
        return -1;
    if (strcmp(tok, "LX") == 0)
        ev->state.lx = (SHORT)v;
    else if (strcmp(tok, "LY") == 0)
        ev->state.ly = (SHORT)v;
    else if (strcmp(tok, "RX") == 0)
        ev->state.rx = (SHORT)v;
    else if (strcmp(tok, "RY") == 0)
        ev->state.ry = (SHORT)v;
    else
        return -1;
    return 0;
}

int gdl_pad_script_load(const char *text, const char *name)
{
    ScriptEvent *evs = NULL;
    int n = 0, cap = 0, line_no = 0;
    uint64_t prev = 0;
    const char *p = text;

    if (!name)
        name = "pad script";
    while (*p) {
        char line[1024], *rest = line, *tok, *hash, *end;
        size_t len = strcspn(p, "\r\n");
        ScriptEvent ev;

        line_no++;
        if (len >= sizeof(line)) {
            fprintf(stderr, "gdl: %s:%d: line too long\n", name, line_no);
            goto fail;
        }
        memcpy(line, p, len);
        line[len] = 0;
        p += len;
        if (*p == '\r')
            p++;
        if (*p == '\n')
            p++;
        if ((hash = strchr(line, '#')) != NULL)
            *hash = 0;
        if (!(tok = next_token(&rest)))
            continue;
        memset(&ev, 0, sizeof(ev));
        ev.connected = 1;
        ev.order = n;
        if (!isdigit((unsigned char)tok[tok[0] == '+'])) {
            fprintf(stderr, "gdl: %s:%d: bad frame '%s'\n", name, line_no, tok);
            goto fail;
        }
        ev.frame = strtoull(tok + (tok[0] == '+'), &end, 10);
        if (tok[0] == '+')
            ev.frame += prev;
        if (*end) {
            fprintf(stderr, "gdl: %s:%d: bad frame '%s'\n", name, line_no, tok);
            goto fail;
        }
        tok = next_token(&rest);
        if (!tok || tok[1] || tok[0] < '0' || tok[0] > '3') {
            fprintf(stderr, "gdl: %s:%d: port must be 0-3\n", name, line_no);
            goto fail;
        }
        ev.port = tok[0] - '0';
        while ((tok = next_token(&rest)) != NULL) {
            char item[64];
            snprintf(item, sizeof(item), "%s", tok);
            if (parse_item(item, &ev) != 0) {
                fprintf(stderr, "gdl: %s:%d: unknown item '%s'\n", name, line_no, tok);
                goto fail;
            }
        }
        if (!ev.connected)
            memset(&ev.state, 0, sizeof(ev.state));
        prev = ev.frame;
        if (n == cap) {
            ScriptEvent *grown;
            cap = cap ? cap * 2 : 64;
            grown = realloc(evs, (size_t)cap * sizeof(*evs));
            if (!grown)
                goto fail;
            evs = grown;
        }
        evs[n++] = ev;
    }
    if (n)
        qsort(evs, (size_t)n, sizeof(*evs), script_cmp);
    free(script);
    script = evs;
    script_len = n;
    script_on = 1;
    return 0;
fail:
    free(evs);
    return -1;
}

/* A port's script state at `frame`, and how many times it has been
 * plugged in by then, so a pull and replug between two polls is seen even
 * when nothing polled in between. */
static void script_state(uint64_t frame, int port, int *connected, unsigned *gen, PadState *st)
{
    *connected = 0;
    *gen = 0;
    memset(st, 0, sizeof(*st));
    for (int i = 0; i < script_len && script[i].frame <= frame; i++)
        if (script[i].port == port) {
            if (script[i].connected && !*connected)
                ++*gen;
            *connected = script[i].connected;
            *st = script[i].state;
        }
}

static int load_script_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *text;
    int r;

    if (!f) {
        fprintf(stderr, "gdl: GDL_PAD_SCRIPT: can't open %s\n", path);
        return -1;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    text = size >= 0 ? malloc((size_t)size + 1) : NULL;
    if (!text || fread(text, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(text);
        return -1;
    }
    fclose(f);
    text[size] = 0;
    r = gdl_pad_script_load(text, path);
    free(text);
    return r;
}

/* Recording: GDL_PAD_RECORD=<file> writes each port's state, as the game
 * reads it, as a pad script line at every frame it changes. Recorded with
 * the fixed clock, the file replays the run through GDL_PAD_SCRIPT. */
static FILE *record;
static int record_tried;
static PadState recorded[PORTS];
static int recorded_on[PORTS];

static void record_state(int port, const PadState *st)
{
    char line[256];
    int n, base, i;

    if (!record_tried) {
        const char *path = getenv("GDL_PAD_RECORD");
        record_tried = 1;
        if (path && *path) {
            record = fopen(path, "w");
            if (!record)
                fprintf(stderr, "gdl: GDL_PAD_RECORD: can't write %s\n", path);
            else
                fprintf(record, "# recorded by GDL_PAD_RECORD%s\n",
                        gdl_config.fixed_clock ? "" : " without the fixed clock: frames are approximate");
        }
    }
    if (!record || (recorded_on[port] && memcmp(st, &recorded[port], sizeof(*st)) == 0))
        return;
    /* A port's first line is at frame 0: it was plugged in from the start. */
    n = base = snprintf(line, sizeof(line), "%llu %d",
                        recorded_on[port] ? (unsigned long long)gdl_clock_frame() : 0ull, port);
    for (i = 0; i < (int)(sizeof(digital_names) / sizeof(digital_names[0])); i++)
        if (st->buttons & digital_names[i].bit)
            n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", digital_names[i].name);
    for (i = 0; i < 8; i++)
        if (st->analog[i] == 255)
            n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", analog_names[i]);
        else if (st->analog[i])
            n += snprintf(line + n, sizeof(line) - (size_t)n, " %s=%d", analog_names[i], st->analog[i]);
    if (st->lx)
        n += snprintf(line + n, sizeof(line) - (size_t)n, " LX=%d", st->lx);
    if (st->ly)
        n += snprintf(line + n, sizeof(line) - (size_t)n, " LY=%d", st->ly);
    if (st->rx)
        n += snprintf(line + n, sizeof(line) - (size_t)n, " RX=%d", st->rx);
    if (st->ry)
        n += snprintf(line + n, sizeof(line) - (size_t)n, " RY=%d", st->ry);
    fprintf(record, "%s%s\n", line, n == base ? " NONE" : "");
    fflush(record);
    recorded[port] = *st;
    recorded_on[port] = 1;
}

/* GDL_BOT (src/game/trailer_bot.c) sets this to drive some ports itself. */
GdlPadBotFn gdl_pad_bot_hook;
GdlPadBotFn gdl_pad_rollback_hook;
GdlPadPresenceFn gdl_pad_presence_hook;
unsigned gdl_pad_left;

/* Live pads --------------------------------------------------------------- */

#ifdef __SWITCH__
/* src/platform/switch/nx_pad.c: switch-sdl2 opens every Npad slot as a
 * controller whether or not one is attached, so libnx says which are. */
int gdl_nx_pad_present(int device_index);
/* The system's controller screen, for up to four players. */
int gdl_nx_pad_setup(void);

/* Minus and plus held together on any pad open the controller screen
 * (docs/switch.md, "Pads"), once per press: the way to pair a third and
 * fourth controller, or split a Joy-Con pair, during a game. */
static void nx_setup_combo(int port, SDL_GameController *gc)
{
    static int held[PORTS];
    int both = SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_BACK) &&
               SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_START);

    if (both && !held[port])
        gdl_nx_pad_setup();
    held[port] = both;
}
#endif

/* A real controller is behind the port's SDL device. */
static int port_present(int i)
{
#ifdef __SWITCH__
    return gdl_nx_pad_present(ports[i].slot);
#else
    (void)i;
    return 1;
#endif
}

static void connect_port(int i)
{
    ports[i].connected = 1;
    ports[i].gen++;
}

static int port_of_joystick(SDL_JoystickID id)
{
    for (int i = 0; i < PORTS; i++)
        if (ports[i].gc && ports[i].joy == id)
            return i;
    return -1;
}

#ifdef __ANDROID__
/* Face buttons go by position on every platform (the bottom one is the
 * Xbox's A). Pads whose Android key layout follows the printed letters
 * instead (gdl_pad_layout.h: the RG552, the first Odin, Retroid's) have A
 * and B, and where needed X and Y, swapped in SDL's own mapping for the
 * device, for the game, the menus and the button pictures alike. Only a
 * pair still at SDL's Android default is swapped, so a pad SDL's list
 * already maps by position, or one opened again, isn't swapped back. */
static void by_position(SDL_GameController *gc)
{
    SDL_Joystick *joy = SDL_GameControllerGetJoystick(gc);
    const char *name = SDL_JoystickName(joy);
    int flags = gdl_pad_layout(SDL_GameControllerGetVendor(gc), SDL_GameControllerGetProduct(gc), name);
    char *m, out[1024];

    if (!(flags & (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY)))
        return;
    m = SDL_GameControllerMapping(gc);
    if (m && gdl_pad_swap_mapping(m, flags, out, sizeof out) > 0 && SDL_GameControllerAddMapping(out) >= 0)
        printf("gdl: pad: %s: %s swapped to go by position\n", name,
               (flags & GDL_PAD_SWAP_XY) && strstr(m, ",x:b2") ? "A/B and X/Y" : "A and B");
    SDL_free(m);
}
#endif

static void add_controller(int device_index)
{
    SDL_GameController *gc;
    SDL_JoystickID id;
    int i;

    if (!SDL_IsGameController(device_index))
        return;
#ifdef __ANDROID__
    {
        /* Handhelds' own pad-to-touchscreen mappers show up as a second
         * pad that repeats the built-in one (Anbernic's joy2touch on an
         * RG552); first to be listed, it took player 1. */
        const char *name = SDL_JoystickNameForIndex(device_index);
        if (name && strstr(name, "joy2touch")) {
            printf("gdl: pad: %s is the system's touch mapper, not a pad; skipped\n", name);
            fflush(stdout);
            return;
        }
    }
#endif
    id = SDL_JoystickGetDeviceInstanceID(device_index);
    if (port_of_joystick(id) >= 0)
        return;
    for (i = 0; i < PORTS && ports[i].gc; i++)
        ;
    if (i == PORTS)
        return;
    gc = SDL_GameControllerOpen(device_index);
    if (!gc)
        return;
    ports[i].gc = gc;
    ports[i].joy = id;
    ports[i].slot = device_index;
    printf("gdl: pad: player %d's controller is %s\n", i + 1, SDL_GameControllerName(gc));
#ifdef __ANDROID__
    by_position(gc);
#endif
    fflush(stdout);
    /* Port 0 is always there for the keyboard; a pad joining it is not a
     * new device. */
    if (i != 0 && port_present(i))
        connect_port(i);
}

static void remove_controller(SDL_JoystickID id)
{
    int i = port_of_joystick(id);

    if (i < 0)
        return;
    SDL_GameControllerClose(ports[i].gc);
    ports[i].gc = NULL;
    if (i != 0)
        ports[i].connected = 0;
}

/* GDL_PAD_LIVE=<port>@<frame>: from that frame on, that port reads the
 * controller (and on port 0 the keyboard) although a script runs, so a
 * script can take a player through the menus and hand over to a person
 * (a recorded play session: docs/xapi.md, "Recording"). With a script the
 * live pads aren't opened, so the first controller is opened here for that
 * port alone; the script keeps every port's connections. */
static int pad_live_port = -1;
static uint64_t live_from;
static int live_read, live_pads, live_seen;

static void read_live(void)
{
    const char *e = getenv("GDL_PAD_LIVE");

    if (live_read)
        return;
    live_read = 1;
    if (e && *e >= '0' && *e < '0' + PORTS) {
        pad_live_port = *e - '0';
        live_from = e[1] == '@' ? strtoull(e + 2, NULL, 10) : 0;
    }
}

static int port_live_now(int port)
{
    read_live();
    return port == pad_live_port && gdl_clock_frame() >= live_from;
}

static void open_live_pad(int device_index)
{
    SDL_GameController *gc;
    Port *p;

    if (pad_live_port < 0 || ports[pad_live_port].gc)
        return;
    if (!SDL_IsGameController(device_index)) {
        fprintf(stderr, "gdl: GDL_PAD_LIVE: device %d (%s) isn't a game controller SDL knows; skipped\n",
                device_index, SDL_JoystickNameForIndex(device_index));
        return;
    }
    gc = SDL_GameControllerOpen(device_index);
    if (!gc) {
        fprintf(stderr, "gdl: GDL_PAD_LIVE: can't open controller %d: %s\n", device_index, SDL_GetError());
        return;
    }
#ifdef __ANDROID__
    by_position(gc);
#endif
    p = &ports[pad_live_port];
    p->gc = gc;
    p->joy = SDL_JoystickGetDeviceInstanceID(device_index);
    p->slot = device_index;
    printf("gdl: GDL_PAD_LIVE: player %d's controller is %s, live from frame %llu\n", pad_live_port + 1,
           SDL_GameControllerName(gc), (unsigned long long)live_from);
    fflush(stdout);
}

static void live_pads_init(void)
{
    read_live();
    if (pad_live_port < 0)
        return;
    /* headless runs don't start the controllers; asked for a live port, do */
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER) && SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "gdl: GDL_PAD_LIVE: no controllers: %s\n", SDL_GetError());
        return;
    }
    live_pads = 1;
    /* a session someone plays: their pad still counts while another window
     * has the focus */
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    for (int d = 0; d < SDL_NumJoysticks(); d++)
        open_live_pad(d);
    if (!ports[pad_live_port].gc)
        printf("gdl: GDL_PAD_LIVE: no controller yet (%d joystick devices); the keyboard drives player %d "
               "and a controller plugged in later is taken\n", SDL_NumJoysticks(), pad_live_port + 1);
}

static void pad_init(void)
{
    const char *path = getenv("GDL_PAD_SCRIPT");

    if (inited)
        return;
    inited = 1;
    unplug_leaves = getenv("GDL_PAD_UNPLUG_LEAVES") && atoi(getenv("GDL_PAD_UNPLUG_LEAVES")) > 0;
    if (path && *path) {
        if (!gdl_config.fixed_clock)
            fprintf(stderr, "gdl: GDL_PAD_SCRIPT is read by frame; use the fixed clock "
                            "(GDL_FIXED_CLOCK=1) for repeatable runs\n");
        if (load_script_file(path) != 0)
            exit(2);
        live_pads_init();
        return;
    }
    if (script_on || (gdl_config.headless && !gdl_vpad_on()))
        return;
    live = 1;
    connect_port(0);
    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER))
        for (int d = 0; d < SDL_NumJoysticks(); d++)
            add_controller(d);
}

void gdl_pad_event(const void *sdl_event)
{
    const SDL_Event *ev = sdl_event;

    if (!ev)
        return;
    if (live_pads) {
        if (ev->type == SDL_CONTROLLERDEVICEADDED)
            open_live_pad(ev->cdevice.which);
        else if (ev->type == SDL_CONTROLLERDEVICEREMOVED && pad_live_port >= 0 &&
                 ports[pad_live_port].gc && ports[pad_live_port].joy == ev->cdevice.which) {
            SDL_GameControllerClose(ports[pad_live_port].gc);
            ports[pad_live_port].gc = NULL;
            printf("gdl: GDL_PAD_LIVE: player %d's controller was unplugged\n", pad_live_port + 1);
        }
        return;
    }
    if (!live)
        return;
    if (ev->type == SDL_CONTROLLERDEVICEADDED)
        add_controller(ev->cdevice.which);
    else if (ev->type == SDL_CONTROLLERDEVICEREMOVED)
        remove_controller(ev->cdevice.which);
}

static SHORT flip(Sint16 v)
{
    /* SDL's Y axes point down, XInput's up. */
    return (SHORT)(v == -32768 ? 32767 : -v);
}

static BYTE trigger(Sint16 v)
{
    return (BYTE)(v <= 0 ? 0 : v * 255 / 32767);
}

/* A pad's own buttons and triggers, by SDL's numbers. */
static void controller_phys(SDL_GameController *gc, GdlPhys *ph)
{
    int i;

    memset(ph, 0, sizeof(*ph));
    for (i = 0; i < SDL_CONTROLLER_BUTTON_MAX && i < GDL_PHYS_BUTTONS; i++)
        ph->button[i] = SDL_GameControllerGetButton(gc, (SDL_GameControllerButton)i) ? 255 : 0;
    for (i = 0; i < SDL_CONTROLLER_AXIS_MAX && i < GDL_PHYS_AXES; i++)
        ph->axis[i] = trigger(SDL_GameControllerGetAxis(gc, (SDL_GameControllerAxis)i));
}

/* The player's controls from a pad, through the bindings (bindings.c);
 * the sticks stay the sticks. */
static void controller_state(int player, SDL_GameController *gc, PadState *st)
{
    GdlPhys ph;

    controller_phys(gc, &ph);
    gdl_bind_pad(player, &ph, st);
    st->lx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX);
    st->ly = flip(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY));
    st->rx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTX);
    st->ry = flip(SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTY));
}

const uint8_t *gdl_pad_keys(int *nkeys)
{
    int n = 0;
    const Uint8 *k;

    *nkeys = 0;
    if (live && (k = gdl_vpad_keys(&n)) != NULL) {
        *nkeys = n;
        return k;
    }
    if (!live || !SDL_WasInit(SDL_INIT_VIDEO) || !(k = SDL_GetKeyboardState(&n)))
        return NULL;
    *nkeys = n;
    return k;
}

/* The keyboard drives port 0. */
static void keyboard_state(PadState *st)
{
    const uint8_t *k;
    int n;

    if (!(k = gdl_pad_keys(&n)))
        return;
    gdl_bind_keys(k, n, (SDL_GetModState() & KMOD_ALT) != 0, st);
}

/* Devices, from either source ---------------------------------------------- */

static void refresh_connections(void)
{
    /* Netplay: the ports with a player in the session, the same on every
     * console at every frame. */
    if (gdl_net_active()) {
        for (int i = 0; i < PORTS; i++) {
            int now = gdl_net_port_connected(i);
            if (gdl_pad_presence_hook)
                now = gdl_pad_presence_hook(i, gdl_clock_frame(), now);
            if (now && !ports[i].connected)
                connect_port(i);
            else if (!now) {
                if (ports[i].connected)
                    gdl_pad_left |= 1u << i; /* a player left the session */
                ports[i].connected = 0;
            }
        }
        return;
    }
#ifdef __SWITCH__
    /* No hot-plug events on the Switch: ask libnx each time. */
    if (live) {
        for (int i = 1; i < PORTS; i++) {
            int now = ports[i].gc && port_present(i);
            if (now && !ports[i].connected)
                connect_port(i);
            else if (!now)
                ports[i].connected = 0;
        }
        return;
    }
#endif
    if (!script_on)
        return;
    for (int i = 0; i < PORTS; i++) {
        PadState st;
        int was = ports[i].connected;
        script_state(gdl_clock_frame(), i, &ports[i].connected, &ports[i].gen, &st);
        /* GDL_ROLLBACK_SIM: a remote port's presence is predicted too. The
         * script's connection count stays, so a port predicted present
         * keeps its handle and one predicted absent opens again after. */
        if (gdl_pad_presence_hook)
            ports[i].connected = gdl_pad_presence_hook(i, gdl_clock_frame(), ports[i].connected);
        /* netrun.py's one-console reference: its UNPLUG stands for a player
         * leaving the session, so it leaves as one does there. */
        if (was && !ports[i].connected && unplug_leaves)
            gdl_pad_left |= 1u << i;
    }
}

static DWORD connected_mask(void)
{
    DWORD m = 0;

    refresh_connections();
    for (int i = 0; i < PORTS; i++)
        if (ports[i].connected)
            m |= 1u << i;
    return m;
}

VOID WINAPI XInitDevices(DWORD dwPreallocTypeCount, PXDEVICE_PREALLOC_TYPE PreallocTypes)
{
    (void)dwPreallocTypeCount;
    (void)PreallocTypes;
    pad_init();
}

DWORD WINAPI XGetDevices(PXPP_DEVICE_TYPE DeviceType)
{
    DWORD m;

    pad_init();
    if (DeviceType != XDEVICE_TYPE_GAMEPAD)
        return 0;
    m = connected_mask();
    reported = m;
    for (int i = 0; i < PORTS; i++)
        reported_gen[i] = ports[i].gen;
    return m;
}

BOOL WINAPI XGetDeviceChanges(PXPP_DEVICE_TYPE DeviceType, LPDWORD pdwInsertions,
                              LPDWORD pdwRemovals)
{
    DWORD now, ins = 0, rem = 0;

    pad_init();
    if (DeviceType == XDEVICE_TYPE_GAMEPAD) {
        now = connected_mask();
        for (int i = 0; i < PORTS; i++) {
            DWORD bit = 1u << i;
            int churn = (now & reported & bit) && ports[i].gen != reported_gen[i];
            if ((reported & bit) && (!(now & bit) || churn))
                rem |= bit;
            if ((now & bit) && (!(reported & bit) || churn))
                ins |= bit;
            reported_gen[i] = ports[i].gen;
        }
        reported = now;
    }
    if (pdwInsertions)
        *pdwInsertions = ins;
    if (pdwRemovals)
        *pdwRemovals = rem;
    return (ins | rem) != 0;
}

static Port *port_of(HANDLE h)
{
    for (int i = 0; i < PORTS; i++)
        if (h == (HANDLE)&ports[i])
            return ports[i].open ? &ports[i] : NULL;
    return NULL;
}

HANDLE WINAPI XInputOpen(PXPP_DEVICE_TYPE DeviceType, DWORD dwPort, DWORD dwSlot,
                         PXINPUT_POLLING_PARAMETERS pPollingParameters)
{
    Port *p;

    (void)dwSlot;
    (void)pPollingParameters;
    pad_init();
    if (DeviceType != XDEVICE_TYPE_GAMEPAD || dwPort >= PORTS) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    refresh_connections();
    p = &ports[dwPort];
    if (!p->connected) {
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return NULL;
    }
    p->open = 1;
    p->open_gen = p->gen;
    p->have_last = 0;
    return p;
}

VOID WINAPI XInputClose(HANDLE hDevice)
{
    Port *p = port_of(hDevice);

    if (p)
        p->open = 0;
}

/* The pad the handle was opened on, if it is still plugged in. */
static Port *live_port(HANDLE h)
{
    Port *p = port_of(h);

    if (!p)
        return NULL;
    refresh_connections();
    if (!p->connected || p->gen != p->open_gen)
        return NULL;
    return p;
}

/* GDL_PAD_SCRIPT_RAW=1: a script's lines are the pad's own buttons, in
 * Xbox positions, and go through the player's bindings as a real pad's
 * do (tests of the Buttons page). Otherwise a line is what the game reads. */
static int script_raw(void)
{
    static int raw = -1;

    if (raw < 0) {
        const char *v = getenv("GDL_PAD_SCRIPT_RAW");
        raw = v && *v && *v != '0';
    }
    return raw;
}

int gdl_pad_phys(int port, GdlPhys *ph)
{
    memset(ph, 0, sizeof(*ph));
    pad_init();
    if (port < 0 || port >= PORTS)
        return 0;
    if (script_on) {
        PadState st;
        int c;
        unsigned gen;
        script_state(gdl_clock_frame(), port, &c, &gen, &st);
        gdl_bind_xbox_phys(&st, ph);
        return c;
    }
    if (!ports[port].gc)
        return 0;
    controller_phys(ports[port].gc, ph);
    return 1;
}

/* A port's own pad now, as the player's controls: its script line, or its
 * controller (and on port 0 the keyboard). Nothing while the Buttons page
 * waits for a press on it. */
static void local_state(Port *p, int player, PadState *st)
{
    memset(st, 0, sizeof(*st));
    if (gdl_bind_holding((int)(p - ports)))
        return;
    if (script_on && !port_live_now((int)(p - ports))) {
        int c;
        unsigned gen;
        script_state(gdl_clock_frame(), (int)(p - ports), &c, &gen, st);
        if (script_raw()) {
            GdlPhys ph;
            gdl_bind_xbox_phys(st, &ph);
            st->buttons = 0;
            memset(st->analog, 0, sizeof(st->analog));
            gdl_bind_pad(player, &ph, st);
        }
    } else {
#ifdef __SWITCH__
        if (p->gc)
            nx_setup_combo((int)(p - ports), p->gc);
#endif
        if (p->gc)
            controller_state(player, p->gc, st);
        if (live_pads && !live_seen && (st->buttons || st->lx > 8000 || st->lx < -8000 || st->ly > 8000 ||
                                        st->ly < -8000 || st->analog[0] || st->analog[1])) {
            live_seen = 1;
            printf("gdl: GDL_PAD_LIVE: first input from player %d at frame %llu\n", (int)(p - ports) + 1,
                   (unsigned long long)gdl_clock_frame());
            fflush(stdout);
        }
        if (p == &ports[0]) {
            PadState kb;
            memset(&kb, 0, sizeof(kb));
            keyboard_state(&kb);
            st->buttons |= kb.buttons;
            for (int i = 0; i < 8; i++)
                if (kb.analog[i] > st->analog[i])
                    st->analog[i] = kb.analog[i];
            if (kb.lx)
                st->lx = kb.lx;
            if (kb.ly)
                st->ly = kb.ly;
            if (kb.rx)
                st->rx = kb.rx;
            if (kb.ry)
                st->ry = kb.ry;
        }
    }
}

/* Netplay's local player: pad 0 and the keyboard, or the script's port 0,
 * through the bindings of the player this console is. */
void gdl_pad_local_state(GdlNetPad *np)
{
    PadState st;

    pad_init();
    local_state(&ports[0], gdl_net_local_port(), &st);
    np->buttons = st.buttons;
    memcpy(np->analog, st.analog, 8);
    np->lx = st.lx;
    np->ly = st.ly;
    np->rx = st.rx;
    np->ry = st.ry;
}

DWORD WINAPI XInputGetState(HANDLE hDevice, PXINPUT_STATE pState)
{
    Port *p = live_port(hDevice);
    PadState st;

    if (!p)
        return ERROR_DEVICE_NOT_CONNECTED;
    if (!pState)
        return ERROR_INVALID_PARAMETER;
    memset(&st, 0, sizeof(st));
    if (gdl_net_active()) {
        GdlNetPad np;
        gdl_net_port_state((int)(p - ports), &np);
        st.buttons = np.buttons;
        memcpy(st.analog, np.analog, 8);
        st.lx = np.lx;
        st.ly = np.ly;
        st.rx = np.rx;
        st.ry = np.ry;
        /* Rollback: a frame past the final ones gets a predicted pad. */
        if (gdl_pad_rollback_hook)
            gdl_pad_rollback_hook((int)(p - ports), gdl_clock_frame(), &st.buttons, st.analog, &st.lx, &st.ly,
                                  &st.rx, &st.ry);
    } else {
        local_state(p, (int)(p - ports), &st);
        if (gdl_pad_bot_hook)
            gdl_pad_bot_hook((int)(p - ports), gdl_clock_frame(), &st.buttons, st.analog, &st.lx, &st.ly, &st.rx,
                             &st.ry);
        if (gdl_pad_rollback_hook)
            gdl_pad_rollback_hook((int)(p - ports), gdl_clock_frame(), &st.buttons, st.analog, &st.lx, &st.ly,
                                  &st.rx, &st.ry);
    }
    record_state((int)(p - ports), &st);
    if (!p->have_last || memcmp(&st, &p->last, sizeof(st)) != 0) {
        p->packet++;
        p->last = st;
        p->have_last = 1;
    }
    pState->dwPacketNumber = p->packet;
    pState->Gamepad.wButtons = st.buttons;
    memcpy(pState->Gamepad.bAnalogButtons, st.analog, 8);
    pState->Gamepad.sThumbLX = st.lx;
    pState->Gamepad.sThumbLY = st.ly;
    pState->Gamepad.sThumbRX = st.rx;
    pState->Gamepad.sThumbRY = st.ry;
    return ERROR_SUCCESS;
}

/* Rollback (src/game/rollback.c): while frames are replayed the motors
 * keep what they last had; once the replays end each port's latest values
 * go out (gdl_pad_rumble_hold(0)), not every replayed frame's. */
static int rumble_held;
static unsigned char rumble_owed[PORTS];

static void rumble_send(Port *p)
{
    /* The Switch sends HD rumble itself (both Joy-Cons); elsewhere SDL. The
     * Xbox holds a rumble until the next one; SDL wants a length. */
    /* Netplay: only this console's player rumbles, on pad 0. */
    Port *pad = p;
    if (gdl_net_active())
        pad = (int)(p - ports) == gdl_net_local_port() ? &ports[0] : NULL;
    if (pad && pad->gc && gdl_host_rumble(pad->joy, p->rumble_left, p->rumble_right) != 0)
        SDL_GameControllerRumble(pad->gc, p->rumble_left, p->rumble_right, 60000);
}

void gdl_pad_rumble_hold(int on)
{
    if (rumble_held && !on)
        for (int i = 0; i < PORTS; i++)
            if (rumble_owed[i]) {
                rumble_owed[i] = 0;
                rumble_send(&ports[i]);
            }
    rumble_held = on;
}

DWORD WINAPI XInputSetState(HANDLE hDevice, PXINPUT_FEEDBACK pFeedback)
{
    Port *p = live_port(hDevice);

    if (!p)
        return ERROR_DEVICE_NOT_CONNECTED;
    if (!pFeedback)
        return ERROR_INVALID_PARAMETER;
    p->rumble_left = pFeedback->Rumble.wLeftMotorSpeed;
    p->rumble_right = pFeedback->Rumble.wRightMotorSpeed;
    if (rumble_held)
        rumble_owed[p - ports] = 1;
    else
        rumble_send(p);
    /* Done at once: the game sees the packet taken. */
    pFeedback->Header.dwStatus = ERROR_SUCCESS;
    return ERROR_SUCCESS;
}

DWORD WINAPI XInputGetCapabilities(HANDLE hDevice, PXINPUT_CAPABILITIES pCapabilities)
{
    Port *p = live_port(hDevice);

    if (!p)
        return ERROR_DEVICE_NOT_CONNECTED;
    if (!pCapabilities)
        return ERROR_INVALID_PARAMETER;
    /* Every control and both motors, at full range. */
    memset(pCapabilities, 0, sizeof(*pCapabilities));
    pCapabilities->SubType = XINPUT_DEVSUBTYPE_GC_GAMEPAD;
    pCapabilities->In.Gamepad.wButtons = 0x00FF;
    memset(pCapabilities->In.Gamepad.bAnalogButtons, 0xFF, 8);
    pCapabilities->In.Gamepad.sThumbLX = (SHORT)-1;
    pCapabilities->In.Gamepad.sThumbLY = (SHORT)-1;
    pCapabilities->In.Gamepad.sThumbRX = (SHORT)-1;
    pCapabilities->In.Gamepad.sThumbRY = (SHORT)-1;
    pCapabilities->Out.Rumble.wLeftMotorSpeed = 0xFFFF;
    pCapabilities->Out.Rumble.wRightMotorSpeed = 0xFFFF;
    return ERROR_SUCCESS;
}

void gdl_pad_rumble(DWORD port, WORD *left, WORD *right)
{
    if (port >= PORTS)
        return;
    if (left)
        *left = ports[port].rumble_left;
    if (right)
        *right = ports[port].rumble_right;
}

/* Rollback (src/game/netstate.c): what a replayed frame must find as it was:
 * each port's packet number and last state, its connection (connected, the
 * connection count, the handle's), and what the game was last told of the
 * devices. The connection goes back with the rest: a frame gone back from
 * may have seen a player leave or come (rollback.c predicts presence), and
 * what the game was told must match the ports it is asked about again.
 * Copied out (restore 0) or back (1); returns the bytes it takes, or 0 when
 * cap is too small. */
size_t gdl_pad_sim_state(void *buf, size_t cap, int restore)
{
    size_t one = sizeof(DWORD) + sizeof(PadState) + sizeof(int) * 3 + sizeof(unsigned) * 2;
    size_t need = PORTS * one + sizeof(reported) + sizeof(reported_gen);
    unsigned char *p = (unsigned char *)buf;

    if (cap < need)
        return 0;
#define GDL_SIM(x)                                                                                                     \
    do {                                                                                                               \
        if (restore)                                                                                                   \
            memcpy(&(x), p, sizeof(x));                                                                                \
        else                                                                                                           \
            memcpy(p, &(x), sizeof(x));                                                                                \
        p += sizeof(x);                                                                                                \
    } while (0)
    for (int i = 0; i < PORTS; i++) {
        GDL_SIM(ports[i].packet);
        GDL_SIM(ports[i].last);
        GDL_SIM(ports[i].have_last);
        GDL_SIM(ports[i].connected);
        GDL_SIM(ports[i].gen);
        GDL_SIM(ports[i].open);
        GDL_SIM(ports[i].open_gen);
    }
    GDL_SIM(reported);
    GDL_SIM(reported_gen);
#undef GDL_SIM
    return need;
}
