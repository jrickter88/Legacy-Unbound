/* Bindings: which pad buttons and keys give each of the game's Xbox
 * controls, for each player (gdl_buttons.h, docs/pc-settings.md).
 *
 * gdl.ini's [controller] a ... dpad_right are every pad's buttons, and
 * [keyboard] the keyboard's keys (the keyboard is player 1). [controller]
 * player1 ... player4 are a player's own buttons, as control=buttons pairs
 * ("a=b; b=a; ..."), when that player has changed them on the game's
 * Options > Controls > Buttons page (src/game/buttons_menu.c); empty means
 * the shared ones.
 *
 * pad.c reads every pad through here, before LAN play sends it, so a
 * remap is only ever a different press: every console plays the same
 * frames. The page changes nothing during a LAN game, since the waiting
 * for a press happens on one console only. */
#include "gdl_buttons.h"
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

#define PLAYERS GDL_BUTTONS_PLAYERS
#define MAX_BIND 4
/* Frames a rebinding waits for a press (5 s at the game's 34 ms). */
#define CAPTURE_FRAMES 147

enum { C_BIT, C_ANALOG, C_STICK };

typedef struct Control {
    const char *name; /* GDL_KEY_<NAME> and GDL_BUTTON_<NAME> */
    int kind;
    int target;  /* the button bit, the analog index, or the stick axis (lx ly rx ry) */
    int dir;     /* stick: -1 or +1 */
    int def_axis; /* the pad input in this control's place */
    int def_id;
} Control;

static const Control controls[] = {
    {"A", C_ANALOG, XINPUT_GAMEPAD_A, 0, 0, SDL_CONTROLLER_BUTTON_A},
    {"B", C_ANALOG, XINPUT_GAMEPAD_B, 0, 0, SDL_CONTROLLER_BUTTON_B},
    {"X", C_ANALOG, XINPUT_GAMEPAD_X, 0, 0, SDL_CONTROLLER_BUTTON_X},
    {"Y", C_ANALOG, XINPUT_GAMEPAD_Y, 0, 0, SDL_CONTROLLER_BUTTON_Y},
    {"BLACK", C_ANALOG, XINPUT_GAMEPAD_BLACK, 0, 0, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER},
    {"WHITE", C_ANALOG, XINPUT_GAMEPAD_WHITE, 0, 0, SDL_CONTROLLER_BUTTON_LEFTSHOULDER},
    {"LT", C_ANALOG, XINPUT_GAMEPAD_LEFT_TRIGGER, 0, 1, SDL_CONTROLLER_AXIS_TRIGGERLEFT},
    {"RT", C_ANALOG, XINPUT_GAMEPAD_RIGHT_TRIGGER, 0, 1, SDL_CONTROLLER_AXIS_TRIGGERRIGHT},
    {"START", C_BIT, XINPUT_GAMEPAD_START, 0, 0, SDL_CONTROLLER_BUTTON_START},
    {"BACK", C_BIT, XINPUT_GAMEPAD_BACK, 0, 0, SDL_CONTROLLER_BUTTON_BACK},
    {"LS", C_BIT, XINPUT_GAMEPAD_LEFT_THUMB, 0, 0, SDL_CONTROLLER_BUTTON_LEFTSTICK},
    {"RS", C_BIT, XINPUT_GAMEPAD_RIGHT_THUMB, 0, 0, SDL_CONTROLLER_BUTTON_RIGHTSTICK},
    {"DPAD_UP", C_BIT, XINPUT_GAMEPAD_DPAD_UP, 0, 0, SDL_CONTROLLER_BUTTON_DPAD_UP},
    {"DPAD_DOWN", C_BIT, XINPUT_GAMEPAD_DPAD_DOWN, 0, 0, SDL_CONTROLLER_BUTTON_DPAD_DOWN},
    {"DPAD_LEFT", C_BIT, XINPUT_GAMEPAD_DPAD_LEFT, 0, 0, SDL_CONTROLLER_BUTTON_DPAD_LEFT},
    {"DPAD_RIGHT", C_BIT, XINPUT_GAMEPAD_DPAD_RIGHT, 0, 0, SDL_CONTROLLER_BUTTON_DPAD_RIGHT},
    /* The keyboard's sticks; a pad's sticks stay its sticks. */
    {"LEFT_UP", C_STICK, 1, +1, -1, 0},
    {"LEFT_DOWN", C_STICK, 1, -1, -1, 0},
    {"LEFT_LEFT", C_STICK, 0, -1, -1, 0},
    {"LEFT_RIGHT", C_STICK, 0, +1, -1, 0},
    {"RIGHT_UP", C_STICK, 3, +1, -1, 0},
    {"RIGHT_DOWN", C_STICK, 3, -1, -1, 0},
    {"RIGHT_LEFT", C_STICK, 2, -1, -1, 0},
    {"RIGHT_RIGHT", C_STICK, 2, +1, -1, 0},
};
#define NCONTROLS ((int)(sizeof(controls) / sizeof(controls[0])))
#define NBUTTONS 16 /* the ones a pad binds */

/* A pad input: a button, or an axis read from 0 (rest) to 255 (full). */
typedef struct PadInput {
    int axis;
    int id;
} PadInput;

static PadInput shared_bind[NBUTTONS][MAX_BIND];
static int nshared[NBUTTONS];
static PadInput pad_bind[PLAYERS][NBUTTONS][MAX_BIND];
static int npad[PLAYERS][NBUTTONS];
static int own[PLAYERS]; /* the player has its own buttons */
static int pad_changed[PLAYERS];
static SDL_Scancode key_bind[NCONTROLS][MAX_BIND];
static int nkeys[NCONTROLS];
static int keys_changed;
static int loaded;
static int prompt_player;

/* Parsing ------------------------------------------------------------------ */

/* Splits a comma-separated list into trimmed names; returns how many. */
static int split_names(const char *list, char names[MAX_BIND][32])
{
    int n = 0;

    while (list && *list && n < MAX_BIND) {
        const char *end = strchr(list, ',');
        size_t len = end ? (size_t)(end - list) : strlen(list);
        while (len && isspace((unsigned char)*list))
            list++, len--;
        while (len && isspace((unsigned char)list[len - 1]))
            len--;
        if (len && len < 32) {
            memcpy(names[n], list, len);
            names[n++][len] = 0;
        }
        list = end ? end + 1 : NULL;
    }
    return n;
}

int gdl_pad_parse_keys(const char *list, int *codes, int max)
{
    char names[MAX_BIND][32];
    int i, n = split_names(list, names), k = 0;

    for (i = 0; i < n && k < max; i++) {
        SDL_Scancode sc = SDL_GetScancodeFromName(names[i]);
        if (sc == SDL_SCANCODE_UNKNOWN)
            return -1 - i;
        codes[k++] = (int)sc;
    }
    return k;
}

int gdl_pad_parse_buttons(const char *list, int *axis, int *ids, int max)
{
    char names[MAX_BIND][32];
    int i, n = split_names(list, names), k = 0;

    for (i = 0; i < n && k < max; i++) {
        SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(names[i]);
        SDL_GameControllerAxis a = SDL_GameControllerGetAxisFromString(names[i]);
        if (b != SDL_CONTROLLER_BUTTON_INVALID && (int)b < GDL_PHYS_BUTTONS) {
            axis[k] = 0;
            ids[k++] = (int)b;
        } else if (a != SDL_CONTROLLER_AXIS_INVALID && (int)a < GDL_PHYS_AXES) {
            axis[k] = 1;
            ids[k++] = (int)a;
        } else {
            return -1 - i;
        }
    }
    return k;
}

static const char *binding(const char *prefix, const char *name)
{
    char env[64];

    snprintf(env, sizeof env, "%s%s", prefix, name);
    return gdl_setting_or_default(env);
}

/* A [controller] list into binds; the count, or -1 if it names nothing. */
static int parse_pad_list(const char *list, PadInput *out)
{
    int axis[MAX_BIND], ids[MAX_BIND], n, i;

    n = gdl_pad_parse_buttons(list, axis, ids, MAX_BIND);
    for (i = 0; i < n; i++) {
        out[i].axis = axis[i];
        out[i].id = ids[i];
    }
    return n < 0 ? -1 : n;
}

static void parse_keys(int c, const char *keys)
{
    int codes[MAX_BIND], n, i;

    n = gdl_pad_parse_keys(keys, codes, MAX_BIND);
    if (n < 0) {
        fprintf(stderr, "gdl: [keyboard] %s = %s: entry %d is no SDL key name\n", controls[c].name, keys, -n);
        n = 0;
    }
    for (i = 0; i < n; i++)
        key_bind[c][i] = (SDL_Scancode)codes[i];
    nkeys[c] = n;
}

static int control_by_key(const char *key)
{
    int c;

    for (c = 0; c < NBUTTONS; c++)
        if (SDL_strcasecmp(controls[c].name, key) == 0)
            return c;
    return -1;
}

/* A player's own buttons: "a=b; b=a, x; ..." over the shared ones. */
static void parse_player(int p, const char *s)
{
    char item[160];

    while (s && *s) {
        const char *end = strchr(s, ';');
        size_t len = end ? (size_t)(end - s) : strlen(s);
        char *eq, *k;
        int c, n;
        PadInput in[MAX_BIND];

        if (len >= sizeof item)
            len = sizeof item - 1;
        memcpy(item, s, len);
        item[len] = 0;
        s = end ? end + 1 : NULL;
        if (!(eq = strchr(item, '=')))
            continue;
        *eq = 0;
        k = item;
        while (isspace((unsigned char)*k))
            k++;
        for (n = (int)strlen(k); n > 0 && isspace((unsigned char)k[n - 1]); n--)
            k[n - 1] = 0;
        c = control_by_key(k);
        n = c >= 0 ? parse_pad_list(eq + 1, in) : -1;
        if (n < 0) {
            fprintf(stderr, "gdl: [controller] player%d: '%s=%s' names no control and SDL buttons\n", p + 1, k,
                    eq + 1);
            continue;
        }
        memcpy(pad_bind[p][c], in, sizeof in);
        npad[p][c] = n;
        own[p] = 1;
    }
}

static void load(void)
{
    int c, p;

    if (loaded)
        return;
    loaded = 1;
    for (c = 0; c < NCONTROLS; c++)
        parse_keys(c, binding("GDL_KEY_", controls[c].name));
    for (c = 0; c < NBUTTONS; c++) {
        const char *list = binding("GDL_BUTTON_", controls[c].name);
        int n = parse_pad_list(list, shared_bind[c]);
        if (n < 0) {
            fprintf(stderr, "gdl: [controller] %s = %s: an entry is no SDL button or axis name\n",
                    controls[c].name, list);
            n = 0;
        }
        nshared[c] = n;
    }
    for (p = 0; p < PLAYERS; p++) {
        char env[32];
        memcpy(pad_bind[p], shared_bind, sizeof shared_bind);
        memcpy(npad[p], nshared, sizeof nshared);
        own[p] = 0;
        pad_changed[p] = 0;
        snprintf(env, sizeof env, "GDL_PAD%d_BUTTONS", p + 1);
        parse_player(p, gdl_setting(env));
    }
    keys_changed = 0;
}

void gdl_bind_reload(void)
{
    loaded = 0;
}

/* Reading pads -------------------------------------------------------------- */

static int clamp_player(int p)
{
    return p < 0 || p >= PLAYERS ? 0 : p;
}

static void apply(GdlPadState *st, const Control *c, int v)
{
    int16_t *stick;

    if (v <= 0)
        return;
    switch (c->kind) {
    case C_BIT:
        if (v >= 128)
            st->buttons |= (uint16_t)c->target;
        break;
    case C_ANALOG:
        if (v > st->analog[c->target])
            st->analog[c->target] = (uint8_t)v;
        break;
    default:
        stick = c->target == 0 ? &st->lx : c->target == 1 ? &st->ly : c->target == 2 ? &st->rx : &st->ry;
        /* Both directions held cancel out. */
        if (*stick && (*stick > 0) != (c->dir > 0))
            *stick = 0;
        else
            *stick = (int16_t)(c->dir > 0 ? 32767 : -32768);
        break;
    }
}

static int phys_value(const GdlPhys *ph, const PadInput *in)
{
    if (in->axis)
        return in->id >= 0 && in->id < GDL_PHYS_AXES ? ph->axis[in->id] : 0;
    return in->id >= 0 && in->id < GDL_PHYS_BUTTONS ? ph->button[in->id] : 0;
}

void gdl_bind_pad(int player, const GdlPhys *ph, GdlPadState *st)
{
    int c, i, p = clamp_player(player);

    load();
    for (c = 0; c < NBUTTONS; c++) {
        int v = 0;
        for (i = 0; i < npad[p][c]; i++) {
            int x = phys_value(ph, &pad_bind[p][c][i]);
            if (x > v)
                v = x;
        }
        apply(st, &controls[c], v);
    }
}

void gdl_bind_keys(const uint8_t *k, int nk, int alt, GdlPadState *st)
{
    int c, i;

    load();
    for (c = 0; c < NCONTROLS; c++)
        for (i = 0; i < nkeys[c]; i++) {
            SDL_Scancode sc = key_bind[c][i];
            /* Alt+Enter toggles fullscreen (gdl_platform_poll), so that
             * Enter presses nothing. */
            if ((int)sc < nk && k[sc] && !(alt && (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER))) {
                apply(st, &controls[c], 255);
                break;
            }
        }
}

void gdl_bind_xbox_phys(const GdlPadState *st, GdlPhys *ph)
{
    int c;

    memset(ph, 0, sizeof(*ph));
    for (c = 0; c < NBUTTONS; c++) {
        const Control *k = &controls[c];
        int v = k->kind == C_BIT ? (st->buttons & k->target ? 255 : 0) : st->analog[k->target];
        if (k->def_axis)
            ph->axis[k->def_id] = (uint8_t)v;
        else
            ph->button[k->def_id] = (uint8_t)v;
    }
}

/* Names ---------------------------------------------------------------------- */

static int switch_names(void)
{
    return gdl_glyphs_switch();
}

/* SDL's buttons, by position, as each controller calls them. */
static const char *const xbox_buttons[] = {
    "A",        "B",          "X",         "Y",         "Back",      "Guide",    "Start",
    "L stick",  "R stick",    "White",     "Black",     "Dpad up",   "Dpad down", "Dpad left",
    "Dpad right", "Share",    "Paddle 1",  "Paddle 2",  "Paddle 3",  "Paddle 4", "Touchpad",
};
static const char *const switch_buttons[] = {
    "B",        "A",          "Y",         "X",         "Minus",     "Home",     "Plus",
    "L stick",  "R stick",    "L",         "R",         "Dpad up",   "Dpad down", "Dpad left",
    "Dpad right", "Capture",  "Paddle 1",  "Paddle 2",  "Paddle 3",  "Paddle 4", "Touchpad",
};
static const char *const xbox_axes[] = {"L stick", "L stick", "R stick", "R stick", "L trigger", "R trigger"};
static const char *const switch_axes[] = {"L stick", "L stick", "R stick", "R stick", "ZL", "ZR"};

static const char *input_name(const PadInput *in)
{
    int sw = switch_names();

    if (in->axis)
        return in->id >= 0 && in->id < 6 ? (sw ? switch_axes : xbox_axes)[in->id] : "Axis";
    if (in->id >= 0 && in->id < (int)(sizeof(xbox_buttons) / sizeof(xbox_buttons[0])))
        return (sw ? switch_buttons : xbox_buttons)[in->id];
    return "Button";
}

/* The game's font: letters, digits, spaces and a few marks. */
static int font_char(char c)
{
    return isalnum((unsigned char)c) || c == ' ' || c == '/' || c == '.' || c == ',' || c == '(' || c == ')';
}

static void key_name(SDL_Scancode sc, char *out, size_t n)
{
    const char *s = SDL_GetScancodeName(sc);
    const char *p;

    for (p = s; *p && font_char(*p); p++)
        ;
    if (!*s || *p)
        snprintf(out, n, "Key %d", (int)sc);
    else
        snprintf(out, n, "%s", s);
}

static const char *const stick_rows[] = {"L stick up", "L stick down", "L stick left", "L stick right",
                                         "R stick up", "R stick down", "R stick left", "R stick right"};

int gdl_buttons_has_keys(int player)
{
#ifdef __SWITCH__
    (void)player;
    return 0;
#else
    return player == 0;
#endif
}

int gdl_buttons_rows(int player)
{
    return gdl_buttons_has_keys(player) ? NCONTROLS : NBUTTONS;
}

const char *gdl_buttons_row_label(int row)
{
    PadInput in;

    if (row < 0 || row >= NCONTROLS)
        return "";
    if (row >= NBUTTONS)
        return stick_rows[row - NBUTTONS];
    in.axis = controls[row].def_axis;
    in.id = controls[row].def_id;
    return input_name(&in);
}

static int capture_on, capture_phase, capture_player, capture_control, capture_result;
static uint64_t capture_until;

void gdl_buttons_row_pad(int player, int row, char *out, size_t n)
{
    int p = clamp_player(player), i;
    size_t len = 0;

    load();
    if (n)
        out[0] = 0;
    if (capture_on && capture_player == p && capture_control == row) {
        snprintf(out, n, "...");
        return;
    }
    if (row < 0 || row >= NBUTTONS)
        return;
    for (i = 0; i < npad[p][row] && i < 2 && len + 1 < n; i++) {
        snprintf(out + len, n - len, "%s%s", i ? ", " : "", input_name(&pad_bind[p][row][i]));
        len = strlen(out);
    }
    if (!npad[p][row])
        snprintf(out, n, "None");
}

void gdl_buttons_row_keys(int player, int row, char *out, size_t n)
{
    int i;
    size_t len = 0;

    load();
    if (n)
        out[0] = 0;
    if (!gdl_buttons_has_keys(player) || row < 0 || row >= NCONTROLS)
        return;
    if (capture_on && capture_player == player && capture_control == row) {
        snprintf(out, n, "...");
        return;
    }
    /* The first key only, so the column fits the scroll. */
    if (nkeys[row])
        key_name(key_bind[row][0], out + len, n - len);
    if (!nkeys[row])
        snprintf(out, n, "None");
}

/* Rebinding ------------------------------------------------------------------ */

static int same(const PadInput *a, const PadInput *b)
{
    return a->axis == b->axis && a->id == b->id;
}

/* The control takes the input alone; whichever had it gets the control's
 * old first one when that leaves it with none. */
static void bind_pad_input(int p, int c, PadInput in)
{
    PadInput old = pad_bind[p][c][0];
    int had = npad[p][c] > 0, o, i, k;

    for (o = 0; o < NBUTTONS; o++) {
        if (o == c)
            continue;
        for (i = k = 0; i < npad[p][o]; i++)
            if (!same(&pad_bind[p][o][i], &in))
                pad_bind[p][o][k++] = pad_bind[p][o][i];
        if (k == 0 && npad[p][o] > 0 && had && !same(&old, &in))
            pad_bind[p][o][k++] = old;
        npad[p][o] = k;
    }
    pad_bind[p][c][0] = in;
    npad[p][c] = 1;
    own[p] = 1;
    pad_changed[p] = 1;
}

static void bind_key(int c, SDL_Scancode sc)
{
    SDL_Scancode old = key_bind[c][0];
    int had = nkeys[c] > 0, o, i, k;

    for (o = 0; o < NCONTROLS; o++) {
        if (o == c)
            continue;
        for (i = k = 0; i < nkeys[o]; i++)
            if (key_bind[o][i] != sc)
                key_bind[o][k++] = key_bind[o][i];
        if (k == 0 && nkeys[o] > 0 && had && old != sc)
            key_bind[o][k++] = old;
        nkeys[o] = k;
    }
    key_bind[c][0] = sc;
    nkeys[c] = 1;
    keys_changed = 1;
}

int gdl_buttons_capture(int player, int row)
{
    load();
    if (gdl_net_active() || player < 0 || player >= PLAYERS || row < 0 || row >= gdl_buttons_rows(player))
        return -1;
    capture_on = 1;
    capture_phase = 1;
    capture_player = player;
    capture_control = row;
    capture_result = GDL_CAPTURE_CANCELLED;
    capture_until = gdl_clock_frame() + CAPTURE_FRAMES;
    return 0;
}

int gdl_buttons_capture_row(void)
{
    return capture_on ? capture_control : -1;
}

void gdl_buttons_capture_stop(void)
{
    capture_on = 0;
}

int gdl_bind_holding(int port)
{
    return capture_on && capture_player == port;
}

/* The first pad button or trigger pressed, if any. */
static int pressed_input(const GdlPhys *ph, PadInput *in)
{
    int i;

    for (i = 0; i < GDL_PHYS_BUTTONS; i++)
        if (ph->button[i] >= 128 && i != SDL_CONTROLLER_BUTTON_GUIDE) {
            in->axis = 0;
            in->id = i;
            return 1;
        }
    for (i = SDL_CONTROLLER_AXIS_TRIGGERLEFT; i <= SDL_CONTROLLER_AXIS_TRIGGERRIGHT; i++)
        if (ph->axis[i] >= 128) {
            in->axis = 1;
            in->id = i;
            return 1;
        }
    return 0;
}

static int pressed_key(const uint8_t *k, int nk)
{
    int i;

    for (i = 1; k && i < nk; i++)
        if (k[i])
            return i;
    return 0;
}

int gdl_buttons_capture_poll(void)
{
    GdlPhys ph;
    PadInput in;
    const uint8_t *k = NULL;
    int nk = 0, have, any, key;

    if (!capture_on)
        return GDL_CAPTURE_IDLE;
    memset(&ph, 0, sizeof ph);
    have = gdl_pad_phys(capture_player, &ph);
    if (gdl_buttons_has_keys(capture_player))
        k = gdl_pad_keys(&nk);
    any = (have && pressed_input(&ph, &in)) || pressed_key(k, nk);
    switch (capture_phase) {
    case 1: /* the press that chose the row is let go */
        if (!any) {
            capture_phase = 2;
            capture_until = gdl_clock_frame() + CAPTURE_FRAMES;
        } else if (gdl_clock_frame() >= capture_until) {
            capture_on = 0; /* a button held down all along */
            return GDL_CAPTURE_CANCELLED;
        }
        break;
    case 2:
        if (have && capture_control < NBUTTONS && pressed_input(&ph, &in)) {
            bind_pad_input(capture_player, capture_control, in);
            capture_result = GDL_CAPTURE_BOUND;
        } else if ((key = pressed_key(k, nk)) != 0) {
            bind_key(capture_control, (SDL_Scancode)key);
            capture_result = GDL_CAPTURE_BOUND;
        } else if (gdl_clock_frame() >= capture_until) {
            capture_result = GDL_CAPTURE_CANCELLED;
        } else {
            break;
        }
        capture_phase = 3;
        capture_until = gdl_clock_frame() + CAPTURE_FRAMES;
        break;
    default: /* and that press is let go, so the menu never sees it */
        if (!any || gdl_clock_frame() >= capture_until) {
            capture_on = 0;
            return capture_result;
        }
        break;
    }
    return GDL_CAPTURE_WAITING;
}

void gdl_buttons_reset(int player)
{
    int p = clamp_player(player), c;

    load();
    memcpy(pad_bind[p], shared_bind, sizeof shared_bind);
    memcpy(npad[p], nshared, sizeof nshared);
    own[p] = 0;
    pad_changed[p] = 1;
    if (gdl_buttons_has_keys(p)) {
        for (c = 0; c < NCONTROLS; c++) {
            char env[64];
            snprintf(env, sizeof env, "GDL_KEY_%s", controls[c].name);
            parse_keys(c, gdl_setting_default(env));
        }
        keys_changed = 1;
    }
}

static void lower(char *s)
{
    for (; *s; s++)
        *s = (char)tolower((unsigned char)*s);
}

/* "a=b; b=a; ..." for every control, or "" when they are the shared ones. */
static void format_player(int p, char *out, size_t n)
{
    size_t len = 0;
    int c, i, differs = 0;

    out[0] = 0;
    for (c = 0; c < NBUTTONS; c++)
        differs |= npad[p][c] != nshared[c] || memcmp(pad_bind[p][c], shared_bind[c], sizeof(PadInput) * (size_t)npad[p][c]);
    if (!differs)
        return;
    for (c = 0; c < NBUTTONS && len + 1 < n; c++) {
        char key[32];
        snprintf(key, sizeof key, "%s", controls[c].name);
        lower(key);
        snprintf(out + len, n - len, "%s%s=", c ? "; " : "", key);
        len = strlen(out);
        for (i = 0; i < npad[p][c] && len + 1 < n; i++) {
            const PadInput *in = &pad_bind[p][c][i];
            const char *name = in->axis ? SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)in->id)
                                        : SDL_GameControllerGetStringForButton((SDL_GameControllerButton)in->id);
            snprintf(out + len, n - len, "%s%s", i ? ", " : "", name ? name : "");
            len = strlen(out);
        }
    }
}

int gdl_buttons_save(int player)
{
    static char pad_value[1024], key_values[NCONTROLS][96], key_envs[NCONTROLS][40];
    const char *envs[NCONTROLS + 1], *vals[NCONTROLS + 1];
    char pad_env[32];
    int p = clamp_player(player), n = 0, c, i;

    load();
    if (pad_changed[p]) {
        snprintf(pad_env, sizeof pad_env, "GDL_PAD%d_BUTTONS", p + 1);
        format_player(p, pad_value, sizeof pad_value);
        envs[n] = pad_env;
        vals[n++] = pad_value;
    }
    if (keys_changed && gdl_buttons_has_keys(p)) {
        for (c = 0; c < NCONTROLS; c++) {
            size_t len = 0;
            key_values[c][0] = 0;
            for (i = 0; i < nkeys[c]; i++) {
                snprintf(key_values[c] + len, sizeof key_values[c] - len, "%s%s", i ? ", " : "",
                         SDL_GetScancodeName(key_bind[c][i]));
                len = strlen(key_values[c]);
            }
            snprintf(key_envs[c], sizeof key_envs[c], "GDL_KEY_%s", controls[c].name);
            envs[n] = key_envs[c];
            vals[n++] = key_values[c];
        }
    }
    if (!n)
        return 0;
    pad_changed[p] = 0;
    if (gdl_buttons_has_keys(p))
        keys_changed = 0;
    return gdl_setting_save_many(envs, vals, n) == 0 ? 1 : -1;
}

/* Prompts --------------------------------------------------------------------- */

void gdl_buttons_set_prompt_player(int player)
{
    prompt_player = clamp_player(player);
}

int gdl_buttons_face_shows(int face, char label[4])
{
    const PadInput *in;
    int p = prompt_player, sw;

    label[0] = 0;
    if (face < 0 || face > 3)
        return -1;
    load();
    if (npad[p][face] <= 0)
        return -1;
    in = &pad_bind[p][face][0];
    if (in->axis == controls[face].def_axis && in->id == controls[face].def_id)
        return -1;
    /* SDL's A B X Y are 0-3, as the faces are. */
    if (!in->axis && in->id >= SDL_CONTROLLER_BUTTON_A && in->id <= SDL_CONTROLLER_BUTTON_Y)
        return in->id;
    sw = switch_names();
    if (in->axis && in->id == SDL_CONTROLLER_AXIS_TRIGGERLEFT)
        snprintf(label, 4, "%s", sw ? "ZL" : "L");
    else if (in->axis && in->id == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)
        snprintf(label, 4, "%s", sw ? "ZR" : "R");
    else if (sw && !in->axis && in->id == SDL_CONTROLLER_BUTTON_LEFTSHOULDER)
        snprintf(label, 4, "L");
    else if (sw && !in->axis && in->id == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)
        snprintf(label, 4, "R");
    else if (sw && !in->axis && in->id == SDL_CONTROLLER_BUTTON_START)
        snprintf(label, 4, "+");
    else if (sw && !in->axis && in->id == SDL_CONTROLLER_BUTTON_BACK)
        snprintf(label, 4, "-");
    else
        return -1;
    return 4;
}
