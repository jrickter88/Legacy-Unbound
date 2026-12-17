/* Controllers' face-button layouts: which known pads report their buttons
 * by printed letter instead of by position, and which have Nintendo-style
 * letters (src/platform/pad_layout.c, docs/android.md "Controllers").
 *
 * The game's face buttons go by position on every platform: the bottom one
 * is the Xbox's A, the right B, the left X, the top Y. A pad whose key
 * layout follows the letters has A and B (and on some X and Y) swapped in
 * SDL's mapping for it (pad.c, Android only), and the button pictures
 * ([controller] glyphs = auto) follow the letters printed on the pad. */
#ifndef GDL_PAD_LAYOUT_H
#define GDL_PAD_LAYOUT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    GDL_PAD_KNOWN = 1,           /* in the table */
    GDL_PAD_SWAP_AB = 2,         /* A and B come in by letter: swap them */
    GDL_PAD_SWAP_XY = 4,         /* X and Y come in by letter: swap them */
    GDL_PAD_NINTENDO_LABELS = 8, /* letters as a Switch's: A right, B bottom */
    GDL_PAD_LAYOUT_SETTING = 16, /* the device has a layout setting of its own */
};

/* The flags for a pad by its vendor and product ids (0 when unknown) and
 * its name as SDL's joystick gives it; 0 for a pad not in the table. */
int gdl_pad_layout(unsigned vendor, unsigned product, const char *name);

/* SDL mapping string in, with a: and b: (GDL_PAD_SWAP_AB) and x: and y:
 * (GDL_PAD_SWAP_XY) exchanged, written to out. Only a pair that is still
 * SDL's own Android default (a:b0,b:b1 and x:b2,y:b3) is swapped, so a
 * mapping that already goes by position (SDL's controller list, or this
 * swap done before) is left alone. 1 if anything changed, 0 if not, -1 if
 * out is too small. */
int gdl_pad_swap_mapping(const char *in, int flags, char *out, size_t size);

/* The flags of the first joystick SDL lists that the table knows (the
 * built-in pad on a handheld), skipping touch-screen mappers; 0 if none or
 * SDL's joysticks aren't open. */
int gdl_pad_layout_connected(void);

/* 1 if the game shows the Switch's buttons: [controller] glyphs = switch,
 * or auto and the pad in hand has Nintendo-style letters (always, on the
 * Switch). */
int gdl_glyphs_switch(void);

/* The glyphs choice in use, "auto", "xbox" or "switch", and a new one from
 * Options > Controls > Buttons: used for the rest of the run and saved to
 * gdl.ini. The callers then refresh what they show (buttons_menu.c). */
const char *gdl_glyphs_value(void);
void gdl_glyphs_choose(const char *value);

#ifdef __cplusplus
}
#endif

#endif
