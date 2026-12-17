/* Options > Graphics: a page of the game's own option menus for the port's
 * [video] settings (gdl_video_options.h, docs/pc-settings.md).
 *
 * The three Options menus (the title screen's, the Tower's and the one in
 * a level) get a Graphics entry after their last one. Choosing it opens a
 * menu made like the Audio page (the same scroll, fonts, colours and
 * button prompts: Back, and the left/right Change prompt), one line per
 * setting, its value in a column after the names (the font has no
 * ':'). Left and right, or A, step the highlighted
 * setting, which is saved to gdl.ini at once. A line under the list
 * says when the highlighted setting takes a restart.
 *
 * The game's DoOptions and OptionsStart call in here through
 * src/game/patches.txt; the decomp itself is unchanged, and the matching
 * build never sees any of it. GDL_GFX_ARG and GDL_GFX_MODE are the same
 * numbers there: an entry arg and a menu mode the game doesn't use. */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "game/fontmsg.h"
#include "game/options.h"
#include "gdl_video_options.h"
#include "menu_fit.h"

#define GDL_GFX_ARG 60  /* the Graphics entry; its settings are 61 on */
#define GDL_GFX_MODE 40 /* the Graphics menu's mode */
#define MAX_ENTRIES 16
/* The furthest left the page moves to fit its longest value (as far as
 * the Buttons page's keyboard columns go). */
#define X_MIN 88

extern OPTMENU title_options;
extern OPTMENU tower_options;
extern OPTMENU game_options;
extern OPTMENU audio_options;
extern int OPTMENU_FONT;
extern int optmenu_rgb_text[3];
int FontHeight(int font, float scale);
int FontStringWidth(char *s, int font, float scale);
void AudioCursorH(void);

OPTMENU gdl_gfx_options;

static char gfx_title[] = "Graphics";
static char gfx_entry[] = "Graphics";
/* On Android home and back keep the same game running: only closing the
 * app (in Recents) starts it again. */
static char note_restart_desktop[] = "Applies when the game restarts";
static char note_restart_android[] = "Close the app in Recents to apply";
#ifdef __ANDROID__
#define note_restart note_restart_android
#else
#define note_restart note_restart_desktop
#endif
static OPTMENU_ENTRY gfx_entries[MAX_ENTRIES];
static char gfx_text[MAX_ENTRIES][96];
static char gfx_shown[MAX_ENTRIES][32]; /* each line's value as composed */
static int gfx_count;
static OPTMENU_ENTRY options_entries[3][MAX_ENTRIES];

/* A copy of menu's entries with Graphics after the last; the menu lays
 * itself out again from them (its first start sets y, width and height
 * from the entries when they are -1, as these three have them). */
static void add_entry(OPTMENU *menu, OPTMENU_ENTRY *copy)
{
    int n = 0;

    if (!menu->entries)
        return;
    while (menu->entries[n].desc && n < MAX_ENTRIES - 2) {
        copy[n] = menu->entries[n];
        n++;
    }
    memset(&copy[n], 0, sizeof(copy[n]) * 2);
    copy[n].desc = gfx_entry;
    copy[n].arg = GDL_GFX_ARG;
    menu->entries = copy;
    menu->nentries = 0;
    menu->y = -1;
    menu->width = -1;
    menu->height = -1;
}

/* Where the values' column starts: past the longest label and two
 * spaces. */
static int value_column(void)
{
    float scale = gdl_gfx_options.scale;
    int i, col = 0, space;
    char sp[] = " ";

    space = FontStringWidth(sp, OPTMENU_FONT, scale);
    if (space < 1)
        space = 1;
    for (i = 0; i < gfx_count; i++) {
        int w = FontStringWidth((char *)gdl_video_option_label(i), OPTMENU_FONT, scale);
        if (w > col)
            col = w;
    }
    return col + space * 2;
}

/* "Label   Value" in t, the label padded with spaces to col, and fitted
 * to the scroll from the page's x: a value too long loses a part in
 * brackets ("Auto (1440p)" is "Auto"), then is cut. 1 if it was. */
static int compose_line(char *t, size_t cap, int i, const char *value, int col)
{
    float scale = gdl_gfx_options.scale;
    int room = gdl_menu_fit_right(&gdl_gfx_options) - gdl_gfx_options.x;
    char sp[] = " ";
    const char *bracket;
    size_t n;
    int space = FontStringWidth(sp, OPTMENU_FONT, scale);

    if (space < 1)
        space = 1;
    snprintf(t, cap, "%s", gdl_video_option_label(i));
    n = strlen(t);
    while (n + 1 < cap - 16 && FontStringWidth(t, OPTMENU_FONT, scale) + space <= col) {
        t[n++] = ' ';
        t[n] = 0;
    }
    snprintf(t + n, cap - n, "%s", value);
    if (FontStringWidth(t, OPTMENU_FONT, scale) <= room)
        return 0;
    bracket = strstr(value, " (");
    if (bracket && bracket > value)
        t[n + (size_t)(bracket - value)] = 0;
    gdl_menu_fit_cut(t, room, scale);
    return 1;
}

/* Each entry's "Label   Value", the values lined up in one column. */
static void compose(void)
{
    int i, col = value_column();

    for (i = 0; i < gfx_count; i++) {
        compose_line(gfx_text[i], sizeof gfx_text[i], i, gdl_video_option_value(i), col);
        snprintf(gfx_shown[i], sizeof gfx_shown[i], "%s", gdl_video_option_value(i));
    }
}

/* The page as far right as the Audio page's lines, or further left as
 * far as X_MIN if its longest value (any option's, on any platform) needs
 * the room. */
static int widest_value;
static void widest(const char *word, void *ctx)
{
    int w = FontStringWidth((char *)word, OPTMENU_FONT, gdl_gfx_options.scale);
    (void)ctx;
    if (w > widest_value)
        widest_value = w;
}
static void place(void)
{
    int i, x;

    widest_value = 0;
    for (i = 0; i < gfx_count; i++)
        gdl_video_option_each_word(i, widest, NULL);
    x = gdl_menu_fit_right(&gdl_gfx_options) - value_column() - widest_value;
    gdl_gfx_options.x = x > audio_options.x ? audio_options.x : x < X_MIN ? X_MIN : x;
}

/* A value that changed as the game ran (Resolution's pixels follow the
 * renderer a frame after a step). */
static void recompose_changed(void)
{
    int i;

    for (i = 0; i < gfx_count; i++)
        if (strncmp(gfx_shown[i], gdl_video_option_value(i), sizeof gfx_shown[i] - 1) != 0) {
            compose();
            return;
        }
}

/* Once, before the game starts its first options menu (DoOptions). */
void gdl_gfx_menu_install(void)
{
    static int done;
    int i, n;

    if (done)
        return;
    done = 1;
    add_entry(&title_options, options_entries[0]);
    add_entry(&tower_options, options_entries[1]);
    add_entry(&game_options, options_entries[2]);

    /* The Audio page's look, with no sliders: its entries' extra space
     * is theirs, so these get none. */
    gdl_gfx_options = audio_options;
    memset((char *)&gdl_gfx_options + offsetof(OPTMENU, active), 0,
           sizeof(OPTMENU) - offsetof(OPTMENU, active));
    gdl_gfx_options.mode = GDL_GFX_MODE;
    gdl_gfx_options.title = gfx_title;
    gdl_gfx_options.y = -1;
    gdl_gfx_options.width = -1;
    gdl_gfx_options.height = -1;
    gdl_gfx_options.entries = gfx_entries;
    n = gdl_video_option_count();
    if (n > MAX_ENTRIES - 1)
        n = MAX_ENTRIES - 1;
    gfx_count = n;
    for (i = 0; i < n; i++) {
        gfx_entries[i].desc = gfx_text[i];
        gfx_entries[i].arg = GDL_GFX_ARG + 1 + i;
    }
    /* Smaller than Audio's, and smaller again until the lines and the
     * restart note under them fit between the title and the button
     * prompts (nine lines on the desktop), centred there. */
    {
        int top = gdl_menu_fit_top(&gdl_gfx_options), room = gdl_menu_fit_bottom(&gdl_gfx_options) - top, h;
        gdl_gfx_options.scale = 0.7f;
        for (i = 0; i < 20; i++) {
            h = n * FontHeight(OPTMENU_FONT, gdl_gfx_options.scale) + 2 +
                FontHeight(OPTMENU_FONT, gdl_gfx_options.scale * 0.8f);
            if (h <= room)
                break;
            gdl_gfx_options.scale *= 0.98f;
        }
        gdl_gfx_options.y = top + (room - h) / 2;
    }
}

/* DoOptions, as it starts the page. */
void gdl_gfx_menu_open(OPTMENU *menu)
{
    gdl_video_options_open();
    place();
    compose();
    menu->choice = 0;
}

/* DoOptions each frame the page is up, after it is drawn and read: res is
 * do_optmenu's answer (3 and 4 left and right, an entry's arg for A, -1
 * and -2 leaving). */
void gdl_gfx_menu_do(OPTMENU *menu, int res)
{
    int n = gdl_video_option_count();
    int i = menu->choice;

    if (res == 3 || res == 4) {
        gdl_video_option_step(i, res == 3 ? -1 : 1);
        compose();
        AudioCursorH();
    } else if (res > GDL_GFX_ARG && res <= GDL_GFX_ARG + n) {
        gdl_video_option_step(res - GDL_GFX_ARG - 1, 1);
        compose();
        AudioCursorH();
    } else if (res == -1 || res == -2) {
        gdl_video_options_close();
        return;
    } else {
        recompose_changed();
    }
    if (menu->finish || !gdl_video_option_restart(menu->choice) || menu->nentries <= 0)
        return;
    {
        /* Under the last line, centred on the scroll. */
        int dh = FontHeight(OPTMENU_FONT, menu->scale);
        int y = menu->entries[menu->nentries - 1].y + dh + 2;
        int color = (optmenu_rgb_text[0] & 0xff) << 16 | (optmenu_rgb_text[1] & 0xff) << 8 |
                    (optmenu_rgb_text[2] & 0xff);
        int room = gdl_menu_fit_right(menu) - gdl_menu_fit_left(menu);
        DrawTextScaled(-256, y, OPTMENU_FONT, color, gdl_menu_fit_scale(note_restart, menu->scale * 0.8f, room),
                       note_restart);
    }
}

/* GDL_MENU_FIT (menu_fit.c): every line the page can show, with each
 * option's every word, at each aspect's view (4:3, 3:2, 16:10, 5:3,
 * 16:9, 20:9 and 21:9, 480 lines) and Auto's every scale, and both restart
 * notes. */
static int fit_i, fit_col;
static void fit_word(const char *word, void *ctx)
{
    char t[sizeof gfx_text[0]];
    int cut = compose_line(t, sizeof t, fit_i, word, fit_col);
    int x = gdl_gfx_options.x;

    (void)ctx;
    gdl_menu_fit_line("Graphics", t, x, x + FontStringWidth(t, OPTMENU_FONT, gdl_gfx_options.scale),
                      &gdl_gfx_options, cut);
}
void gdl_gfx_menu_fit_check(void)
{
    static const int views[] = {640, 720, 768, 800, 853, 1067, 1120};
    char *notes[] = {note_restart_desktop, note_restart_android};
    float note_scale = gdl_gfx_options.scale * 0.8f;
    int v, k, i, was_w = gdl_video_view_w, was_scale = gdl_video_view_scale;

    for (v = 0; v < (int)(sizeof views / sizeof views[0]); v++)
        for (k = 1; k <= 8; k++) {
            gdl_video_view_w = views[v];
            gdl_video_view_scale = k;
            place();
            fit_col = value_column();
            for (fit_i = 0; fit_i < gfx_count; fit_i++)
                gdl_video_option_each_word(fit_i, fit_word, NULL);
        }
    for (i = 0; i < 2; i++) {
        int w = FontStringWidth(notes[i], OPTMENU_FONT, note_scale);
        gdl_menu_fit_line("Graphics (note)", notes[i], 256 - w / 2, 256 + w / 2, &gdl_gfx_options, 0);
    }
    {
        int y = gdl_menu_fit_list_y(&gdl_gfx_options, gfx_count), dh = gdl_menu_fit_line_height(&gdl_gfx_options);
        gdl_menu_fit_rows("Graphics", "its lines", y, y + gfx_count * dh, &gdl_gfx_options);
        y += gfx_count * dh + 2;
        gdl_menu_fit_rows("Graphics", "the restart note", y, y + FontHeight(OPTMENU_FONT, note_scale),
                          &gdl_gfx_options);
    }
    gdl_video_view_w = was_w;
    gdl_video_view_scale = was_scale;
    place();
}
