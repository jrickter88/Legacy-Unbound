/* Options > Controls > Buttons: the player's button remapping
 * (gdl_buttons.h, src/platform/xdk/xapi/bindings.c) as a page of the
 * game's own option menus.
 *
 * The Controls menu gets a Buttons entry after its last one. The page is
 * made like the Graphics one (src/game/gfx_menu.c): the Audio page's
 * scroll, fonts, colours and button prompts. A faded first line names the
 * columns; then one line per control, "Button   Controller   Keys",
 * the button named as the game shows it and then what gives it now, a
 * Pictures line (the [controller] glyphs choice: Auto, Xbox or Switch,
 * for every player, shown at once) and a Reset line. The list is longer than the scroll, so it moves a line at a
 * time when the cursor goes past either end. A on a line waits for the
 * next button (or key) pressed, which takes that control; the control that
 * had it gets the old one. Each one set, and Reset, is saved to gdl.ini at
 * once (Back saves anything left).
 *
 * The Controls menu is the player's own (its pidx), so are the bindings it
 * changes: up to four players each have theirs. In a LAN game the lines
 * only show the buttons: the waiting for a press happens on one console,
 * which the others can't follow.
 *
 * The game's DoOptions calls in here through src/game/patches.txt; the
 * decomp itself is unchanged. GDL_BTN_ARG and GDL_BTN_MODE are the same
 * numbers there: an entry arg and a menu mode the game doesn't use. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "game/fontmsg.h"
#include "game/options.h"
#include "gdl_buttons.h"
#include "gdl_net.h"
#include "gdl_pad_layout.h"
#include "menu_fit.h"

#define GDL_BTN_ARG 80  /* the Buttons entry; its lines are 81 on */
#define GDL_BTN_MODE 41 /* the Buttons page's mode */
#define VISIBLE 7       /* lines in the scroll, under the column names */
#define MAX_ROWS 32
#define NOTE_FRAMES 60

extern OPTMENU controls_options;
extern OPTMENU audio_options;
extern int OPTMENU_FONT;
extern int optmenu_rgb_text[3];
int FontHeight(int font, float scale);
int FontStringWidth(char *s, int font, float scale);
void AudioCursorH(void);
void AudioBuzzer(void);
void gdl_button_glyphs_set(int on);
void gdl_button_words_set(int on);

OPTMENU gdl_btn_options;

static char btn_title[] = "Buttons";
static char btn_entry[] = "Buttons";
static char reset_text[] = "Reset";
static char pictures_text[] = "Pictures";
static char note_press[] = "Press the new button";
static char note_press_key[] = "Press the new button or key";
static char note_unchanged[] = "Nothing pressed, unchanged";
static char note_lan[] = "Buttons change outside LAN games";
static char head_button[] = "Button";
static char head_pad[] = "Controller";
static char head_keys[] = "Keys";

static OPTMENU_ENTRY controls_entries[16];
static OPTMENU_ENTRY btn_entries[VISIBLE + 2];
static char btn_text[VISIBLE + 1][128];
static int player, top, last_choice, note, note_frames;
static int cut[VISIBLE + 1]; /* line i had to be cut to fit the scroll */

/* Every line of the list: the controls, then Pictures and Reset. */
static int total_lines(void)
{
    int n = gdl_buttons_rows(player);
    return (n > MAX_ROWS ? MAX_ROWS : n) + 2;
}

/* The Pictures line's choices, in the order A steps through them. */
static const char *const pictures_values[] = {"auto", "xbox", "switch"};
static const char *const pictures_words[] = {"Auto", "Xbox", "Switch"};

static int pictures_index(void)
{
    const char *v = gdl_glyphs_value();
    int i;

    for (i = 0; i < 3; i++)
        if (strcmp(v, pictures_values[i]) == 0)
            return i;
    return 0;
}

/* The next choice, shown at once: the button pictures, the button names
 * here, and PLUS for START in text the game loads from now on. */
static void pictures_step(void)
{
    int on;

    gdl_glyphs_choose(pictures_values[(pictures_index() + 1) % 3]);
    on = gdl_glyphs_switch();
    gdl_button_glyphs_set(on);
    gdl_button_words_set(on);
}

static int visible_lines(void)
{
    int t = total_lines();
    return t < VISIBLE ? t : VISIBLE;
}

/* s padded with spaces to width w at the page's scale. */
static void pad_to(char *s, size_t cap, int w)
{
    size_t n = strlen(s);
    float scale = gdl_btn_options.scale;

    while (n + 1 < cap && FontStringWidth(s, OPTMENU_FONT, scale) < w) {
        s[n++] = ' ';
        s[n] = 0;
    }
}

static int width(const char *s)
{
    return FontStringWidth((char *)s, OPTMENU_FONT, gdl_btn_options.scale);
}

/* The columns line up: each is as wide as its longest entry, plus two
 * spaces. Returns the widest line. */
static int columns(int *col1, int *col2)
{
    char pad[64], keys[64];
    int rows = total_lines() - 2, keyed = gdl_buttons_has_keys(player), space = width(" "), i, wkeys, wpics = 0;

    if (space < 1)
        space = 1;
    *col1 = width(head_button);
    *col2 = width(head_pad);
    wkeys = width(head_keys);
    for (i = 0; i < rows; i++) {
        int w = width(gdl_buttons_row_label(i));
        if (w > *col1)
            *col1 = w;
        gdl_buttons_row_pad(player, i, pad, sizeof pad);
        w = width(pad);
        if (w > *col2)
            *col2 = w;
        if (keyed) {
            gdl_buttons_row_keys(player, i, keys, sizeof keys);
            w = width(keys);
            if (w > wkeys)
                wkeys = w;
        }
    }
    if (width(pictures_text) > *col1)
        *col1 = width(pictures_text);
    for (i = 0; i < 3; i++)
        if (width(pictures_words[i]) > wpics)
            wpics = width(pictures_words[i]);
    *col1 += space * 2;
    *col2 += *col1 + space * 2;
    wkeys = keyed ? *col2 + wkeys : *col2 - space * 2;
    return *col1 + wpics > wkeys ? *col1 + wpics : wkeys;
}

static void compose(void)
{
    char pad[64], keys[64];
    int rows = total_lines() - 2, keyed = gdl_buttons_has_keys(player);
    int col1, col2, i, v = visible_lines();

    columns(&col1, &col2);
    /* The column names, faded, never chosen. */
    snprintf(btn_text[0], sizeof btn_text[0], "%s", head_button);
    pad_to(btn_text[0], sizeof btn_text[0], col1);
    snprintf(btn_text[0] + strlen(btn_text[0]), sizeof btn_text[0] - strlen(btn_text[0]), "%s", head_pad);
    if (keyed) {
        pad_to(btn_text[0], sizeof btn_text[0], col2);
        snprintf(btn_text[0] + strlen(btn_text[0]), sizeof btn_text[0] - strlen(btn_text[0]), "%s", head_keys);
    }
    for (i = 0; i < v; i++) {
        char *t = btn_text[i + 1];
        int line = top + i;
        size_t cap = sizeof btn_text[i + 1];
        if (line == rows) {
            snprintf(t, cap, "%s", pictures_text);
            pad_to(t, cap, col1);
            snprintf(t + strlen(t), cap - strlen(t), "%s", pictures_words[pictures_index()]);
            continue;
        }
        if (line > rows) {
            snprintf(t, cap, "%s", reset_text);
            continue;
        }
        snprintf(t, cap, "%s", gdl_buttons_row_label(line));
        pad_to(t, cap, col1);
        gdl_buttons_row_pad(player, line, pad, sizeof pad);
        snprintf(t + strlen(t), cap - strlen(t), "%s", pad);
        if (keyed) {
            pad_to(t, cap, col2);
            gdl_buttons_row_keys(player, line, keys, sizeof keys);
            snprintf(t + strlen(t), cap - strlen(t), "%s", keys);
        }
    }
    for (i = 0; i <= v; i++)
        cut[i] = gdl_menu_fit_cut(btn_text[i], gdl_menu_fit_right(&gdl_btn_options) - gdl_btn_options.x,
                                  gdl_btn_options.scale);
}

/* A copy of the Controls menu's entries with Buttons after the last; the
 * menu lays itself out again from them. */
static void add_entry(OPTMENU *menu, OPTMENU_ENTRY *copy, int cap)
{
    int n = 0;

    if (!menu->entries)
        return;
    while (menu->entries[n].desc && n < cap - 2) {
        copy[n] = menu->entries[n];
        n++;
    }
    memset(&copy[n], 0, sizeof(copy[n]) * 2);
    copy[n].desc = btn_entry;
    copy[n].arg = GDL_BTN_ARG;
    menu->entries = copy;
    menu->nentries = 0;
    menu->y = -1;
    menu->width = -1;
    menu->height = -1;
}

/* Once, before the game starts its first options menu (DoOptions). */
void gdl_btn_menu_install(void)
{
    static int done;
    int i;

    if (done)
        return;
    done = 1;
    add_entry(&controls_options, controls_entries, (int)(sizeof controls_entries / sizeof controls_entries[0]));

    /* The Audio page's look, with no sliders. */
    gdl_btn_options = audio_options;
    memset((char *)&gdl_btn_options + offsetof(OPTMENU, active), 0,
           sizeof(OPTMENU) - offsetof(OPTMENU, active));
    gdl_btn_options.mode = GDL_BTN_MODE;
    gdl_btn_options.title = btn_title;
    gdl_btn_options.y = -1;
    gdl_btn_options.width = -1;
    gdl_btn_options.height = -1;
    gdl_btn_options.scale = 0.7f;
    /* Back and Select under the scroll; no left/right Change. */
    gdl_btn_options.flags = (audio_options.flags & ~4) | 2;
    gdl_btn_options.entries = btn_entries;
    memset(btn_entries, 0, sizeof btn_entries);
    btn_entries[0].desc = btn_text[0];
    btn_entries[0].arg = GDL_BTN_ARG;
    btn_entries[0].sel = -1;
    for (i = 1; i <= VISIBLE; i++) {
        btn_entries[i].desc = btn_text[i];
        btn_entries[i].arg = GDL_BTN_ARG + i;
    }
}

/* DoOptions, before it starts the page for the player whose Controls menu
 * it came from: a keyboard column needs the page a little smaller and
 * further left to fit the scroll, and long key names smaller again. */
void gdl_btn_menu_prepare(int pidx)
{
    int col1, col2, room, i;

    player = pidx >= 0 && pidx < GDL_BUTTONS_PLAYERS ? pidx : 0;
    gdl_btn_options.x = gdl_buttons_has_keys(player) ? 88 : audio_options.x;
    gdl_btn_options.scale = gdl_buttons_has_keys(player) ? 0.62f : 0.7f;
    /* Smaller still if the player's own keys need it (down to 0.5), as
     * the page starts: its lines are laid out at this scale. Padding a
     * column with spaces can run a space past it. */
    room = gdl_menu_fit_right(&gdl_btn_options) - gdl_btn_options.x;
    for (i = 0; i < 12 && columns(&col1, &col2) + 2 * width(" ") > room; i++)
        gdl_btn_options.scale *= 0.98f;
}

/* And once it has started it. */
void gdl_btn_menu_open(OPTMENU *menu)
{
    int v, i;

    player = menu->pidx >= 0 && menu->pidx < GDL_BUTTONS_PLAYERS ? menu->pidx : 0;
    top = 0;
    note = 0;
    v = visible_lines();
    for (i = 1; i <= VISIBLE; i++)
        btn_entries[i].desc = i <= v ? btn_text[i] : NULL;
    btn_entries[v + 1].desc = NULL;
    menu->nentries = 0;
    compose();
    menu->choice = 1;
    last_choice = 1;
}

/* The cursor went past an end: the list moves under it instead, and at
 * its very end goes round to the other one. do_optmenu has already moved
 * the cursor round the visible lines (1 to v; 0 is the column names). */
static void scroll(OPTMENU *menu)
{
    int v = visible_lines(), t = total_lines(), c = menu->choice;

    if (t > v) {
        if (last_choice == v && c == 1) {
            if (top + v < t) {
                top++;
                c = v;
            } else {
                top = 0;
            }
        } else if (last_choice == 1 && c == v) {
            if (top > 0) {
                top--;
                c = 1;
            } else {
                top = t - v;
            }
        }
    }
    menu->choice = c;
}

/* DoOptions each frame the page is up, after it is drawn and read: res is
 * do_optmenu's answer (1 the cursor moved, an entry's arg for A, -1 and -2
 * leaving). */
void gdl_btn_menu_do(OPTMENU *menu, int res)
{
    int line = top + menu->choice - 1, rows = total_lines() - 2;
    char *msg = NULL;

    if (gdl_buttons_capture_row() >= 0) {
        int r = gdl_buttons_capture_poll();
        if (r == GDL_CAPTURE_BOUND) {
            /* Saved now, not when the page closes: a game closed on the
             * page (Android's Recents) keeps it. */
            gdl_buttons_save(player);
            AudioCursorH();
        } else if (r == GDL_CAPTURE_CANCELLED) {
            AudioBuzzer();
            note = 2;
            note_frames = NOTE_FRAMES;
        }
        compose();
    } else if (res == 1) {
        scroll(menu);
        compose();
    } else if (res > GDL_BTN_ARG && res <= GDL_BTN_ARG + VISIBLE && line == rows) {
        /* Only what this console shows: fine in a LAN game too. */
        pictures_step();
        AudioCursorH();
        compose();
    } else if (res > GDL_BTN_ARG && res <= GDL_BTN_ARG + VISIBLE) {
        if (gdl_net_active()) {
            note = 3;
            note_frames = NOTE_FRAMES;
        } else if (line >= rows) {
            gdl_buttons_reset(player);
            gdl_buttons_save(player);
            AudioCursorH();
        } else if (gdl_buttons_capture(player, line) != 0) {
            AudioBuzzer();
        }
        compose();
    } else if (res == -1 || res == -2) {
        gdl_buttons_capture_stop();
        gdl_buttons_save(player);
        return;
    }
    last_choice = menu->choice;
    if (gdl_buttons_capture_row() >= 0)
        msg = gdl_buttons_has_keys(player) ? note_press_key : note_press;
    else if (note && note_frames > 0) {
        note_frames--;
        msg = note == 2 ? note_unchanged : note_lan;
    }
    if (!msg || menu->finish || menu->nentries <= 0)
        return;
    {
        /* Under the last line, centred on the scroll. */
        int dh = FontHeight(OPTMENU_FONT, menu->scale);
        int y = menu->entries[menu->nentries - 1].y + dh + 2;
        int color = (optmenu_rgb_text[0] & 0xff) << 16 | (optmenu_rgb_text[1] & 0xff) << 8 |
                    (optmenu_rgb_text[2] & 0xff);
        int room = gdl_menu_fit_right(menu) - gdl_menu_fit_left(menu);
        DrawTextScaled(-256, y, OPTMENU_FONT, color, gdl_menu_fit_scale(msg, menu->scale * 0.8f, room), msg);
    }
}

/* GDL_MENU_FIT (menu_fit.c): each player's page, every line of it as the
 * list scrolls, and the notes. */
void gdl_btn_menu_fit_check(void)
{
    char *notes[] = {note_press, note_press_key, note_unchanged, note_lan};
    char page[32];
    int p, i;

    for (p = 0; p < GDL_BUTTONS_PLAYERS; p++) {
        int v;
        gdl_btn_menu_prepare(p);
        v = visible_lines();
        snprintf(page, sizeof page, "Buttons (player %d)", p + 1);
        for (top = 0; top + v <= total_lines(); top++) {
            compose();
            for (i = top ? v : 0; i <= v; i++)
                gdl_menu_fit_line(page, btn_text[i], gdl_btn_options.x, gdl_btn_options.x + width(btn_text[i]),
                                  &gdl_btn_options, cut[i]);
        }
        for (i = 0; i < 4; i++) {
            int w = FontStringWidth(notes[i], OPTMENU_FONT, gdl_btn_options.scale * 0.8f);
            gdl_menu_fit_line("Buttons (note)", notes[i], 256 - w / 2, 256 + w / 2, &gdl_btn_options, 0);
        }
        {
            int y = gdl_menu_fit_list_y(&gdl_btn_options, v + 1), dh = gdl_menu_fit_line_height(&gdl_btn_options);
            gdl_menu_fit_rows(page, "its lines", y, y + (v + 1) * dh, &gdl_btn_options);
            y += (v + 1) * dh + 2;
            gdl_menu_fit_rows(page, "the note", y,
                              y + FontHeight(OPTMENU_FONT, gdl_btn_options.scale * 0.8f), &gdl_btn_options);
        }
    }
    top = 0;
    player = 0;
}

