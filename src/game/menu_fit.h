/* Text that has to fit the option menus' scroll (src/game/menu_fit.c):
 * the port's own pages (gfx_menu.c, buttons_menu.c) measure their lines
 * against it, and GDL_MENU_FIT measures every menu's. */
#ifndef GDL_MENU_FIT_H
#define GDL_MENU_FIT_H

#include "game/options.h"

/* The left and right ends of the text inside menu's scroll, in the
 * menus' 512-wide screen (the menus always draw in its 4:3 middle, so
 * this is the same at every aspect). */
int gdl_menu_fit_left(const OPTMENU *menu);
int gdl_menu_fit_right(const OPTMENU *menu);
/* The width of s in the menus' font at scale. */
int gdl_menu_fit_width(const char *s, float scale);
/* s cut to at most w wide, ending "..." (the last resort: the check
 * counts each cut as an overflow). Returns 1 if it cut. */
int gdl_menu_fit_cut(char *s, int w, float scale);
/* The scale at most `scale` that draws s at most w wide (a note centred
 * on the scroll). */
float gdl_menu_fit_scale(const char *s, float scale, int w);

/* The rows between menu's title and its button prompts (Back, Change):
 * lines go from top to bottom. */
int gdl_menu_fit_top(const OPTMENU *menu);
int gdl_menu_fit_bottom(const OPTMENU *menu);
/* Where menu's first line goes, as start_optmenu lays it out with n
 * lines, and each line's height. */
int gdl_menu_fit_list_y(const OPTMENU *menu, int n);
int gdl_menu_fit_line_height(const OPTMENU *menu);

/* GDL_MENU_FIT: one line of text the check measured, from left to right
 * on page; anything past the scroll's text is an overflow. cut says the
 * page had to cut or shrink it to fit, which counts as one too. */
void gdl_menu_fit_line(const char *page, const char *text, int left, int right, const OPTMENU *menu,
                       int cut);
/* GDL_MENU_FIT: what on page reaches from y top to bottom; past the
 * title or into the button prompts is an overlap. */
void gdl_menu_fit_rows(const char *page, const char *what, int top, int bottom, const OPTMENU *menu);
/* Every menu's text, at each aspect; 0 if it all fits. */
int gdl_menu_fit_check(void);
/* The port's pages' parts of it (gfx_menu.c, buttons_menu.c). */
void gdl_gfx_menu_fit_check(void);
void gdl_btn_menu_fit_check(void);

#endif /* GDL_MENU_FIT_H */
