/* Controllers' face-button layouts (src/platform/pad_layout.c): the table
 * knows the label-reporting pads and leaves the others alone, a mapping is
 * swapped once and never back, SDL takes the swapped mapping for the pad,
 * and [controller] glyphs = auto follows the letters on the pad in hand. */
#include "gdl_pad_layout.h"
#include "gdl_platform.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                           \
        }                                                                         \
    } while (0)

static void set_env(const char *name, const char *value)
{
#ifdef _WIN32
    char buf[256];
    snprintf(buf, sizeof buf, "%s=%s", name, value);
    _putenv(buf);
#else
    setenv(name, value, 1);
#endif
}

/* SDL's own mapping for an Android pad it doesn't know
 * (SDL_CreateMappingForAndroidController): A is BUTTON_A, and so on. */
static const char android_default[] =
    "05000000484b00000111000000000000,retrogame_joypad,a:b0,b:b1,x:b2,y:b3,back:b4,start:b6,"
    "leftshoulder:b9,rightshoulder:b10,leftx:a0,lefty:a1";
/* SDL_GameControllerDB's by-position row for an 8BitDo SN30 Pro. */
static const char by_position[] =
    "05000000c82d000001600000ffff3f00,8BitDo SN30 Pro,a:b1,b:b0,x:b3,y:b2,back:b4,start:b6";

static void table(void)
{
    int f;

    /* The RG552 reports A and B by letter, X and Y by position. */
    f = gdl_pad_layout(0x484b, 0x1101, "retrogame_joypad");
    CHECK(f & GDL_PAD_KNOWN);
    CHECK(f & GDL_PAD_SWAP_AB);
    CHECK(!(f & GDL_PAD_SWAP_XY));
    CHECK(f & GDL_PAD_NINTENDO_LABELS);
    /* Another device with the same driver name but other ids isn't it. */
    CHECK(gdl_pad_layout(0x1234, 0x1101, "retrogame_joypad") == 0);
    /* The first Odin, by name whatever its ids: both pairs. */
    f = gdl_pad_layout(0x2020, 0x3001, "Odin Controller");
    CHECK((f & (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY)) == (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY));
    /* Its Xbox style (2020:0112) goes by position: only the letters. */
    f = gdl_pad_layout(0x2020, 0x0112, "Odin Controller");
    CHECK(f == (GDL_PAD_KNOWN | GDL_PAD_NINTENDO_LABELS | GDL_PAD_LAYOUT_SETTING));
    /* A Retroid Pocket 5, and in its Xbox style. */
    f = gdl_pad_layout(0x2022, 0x3001, "Retroid Pocket Controller");
    CHECK((f & (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY)) == (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY));
    f = gdl_pad_layout(0x2022, 0x3002, "Xbox Wireless Controller");
    CHECK(f == (GDL_PAD_KNOWN | GDL_PAD_NINTENDO_LABELS | GDL_PAD_LAYOUT_SETTING));
    /* An 8BitDo Pro 2 by letter; an Ultimate has Xbox letters. */
    f = gdl_pad_layout(0x2dc8, 0x6006, "8BitDo Pro 2");
    CHECK((f & (GDL_PAD_SWAP_AB | GDL_PAD_NINTENDO_LABELS)) == (GDL_PAD_SWAP_AB | GDL_PAD_NINTENDO_LABELS));
    CHECK(gdl_pad_layout(0x2dc8, 0x3012, "8BitDo Ultimate wireless") == GDL_PAD_KNOWN);
    /* Xbox and PlayStation pads go by position already, with their own
     * letters: not in the table. */
    CHECK(gdl_pad_layout(0x045e, 0x0b13, "Xbox Wireless Controller") == 0);
    CHECK(gdl_pad_layout(0x054c, 0x0ce6, "DualSense Wireless Controller") == 0);
    CHECK(gdl_pad_layout(0, 0, NULL) == 0);
    /* An 8BitDo pad: Nintendo letters, and SDL's list maps it, so no swap. */
    f = gdl_pad_layout(0x2dc8, 0x6001, "8BitDo SN30 Pro");
    CHECK(f & GDL_PAD_NINTENDO_LABELS);
    CHECK(!(f & (GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY)));
}

static void swaps(void)
{
    char out[512], again[512];

    CHECK(gdl_pad_swap_mapping(android_default, GDL_PAD_SWAP_AB, out, sizeof out) == 1);
    CHECK(strstr(out, ",a:b1,b:b0,x:b2,y:b3,") != NULL);
    CHECK(strncmp(out, "05000000484b00000111000000000000,retrogame_joypad,", 50) == 0);
    CHECK(strstr(out, "leftx:a0,lefty:a1") != NULL);
    CHECK(strlen(out) == strlen(android_default));
    /* Once: a mapping swapped already isn't swapped back (a pad opened
     * again, or by_position called twice for it). */
    CHECK(gdl_pad_swap_mapping(out, GDL_PAD_SWAP_AB, again, sizeof again) == 0);
    /* Both pairs. */
    CHECK(gdl_pad_swap_mapping(android_default, GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY, out, sizeof out) == 1);
    CHECK(strstr(out, ",a:b1,b:b0,x:b3,y:b2,") != NULL);
    /* A mapping that goes by position already (SDL's list) stays. */
    CHECK(gdl_pad_swap_mapping(by_position, GDL_PAD_SWAP_AB | GDL_PAD_SWAP_XY, out, sizeof out) == 0);
    /* No flags, nothing to do. */
    CHECK(gdl_pad_swap_mapping(android_default, 0, out, sizeof out) == 0);
    /* Too small for the result. */
    CHECK(gdl_pad_swap_mapping(android_default, GDL_PAD_SWAP_AB, out, 20) == -1);
}

/* A virtual RG552 pad: SDL takes the swapped mapping for it, and auto
 * glyphs find its Nintendo letters. */
static void with_sdl(void)
{
    SDL_VirtualJoystickDesc d;
    SDL_GameController *gc;
    char *m, out[1024];
    int index;

    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "pad_layout: no SDL controllers here (%s); SDL part skipped\n", SDL_GetError());
        return;
    }
    /* No pads yet: auto is the Xbox's. */
    CHECK(gdl_pad_layout_connected() == 0);
    SDL_zero(d);
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    d.naxes = 6;
    d.nbuttons = 15;
    d.vendor_id = 0x484b;
    d.product_id = 0x1101;
    d.name = "retrogame_joypad";
    index = SDL_JoystickAttachVirtualEx(&d);
    CHECK(index >= 0);
    if (index < 0)
        return;
    CHECK(gdl_pad_layout_connected() & GDL_PAD_NINTENDO_LABELS);
    gc = SDL_GameControllerOpen(index);
    CHECK(gc != NULL);
    if (!gc)
        return;
    CHECK(SDL_GameControllerGetBindForButton(gc, SDL_CONTROLLER_BUTTON_A).value.button == 0);
    m = SDL_GameControllerMapping(gc);
    CHECK(m != NULL);
    if (m && gdl_pad_swap_mapping(m, GDL_PAD_SWAP_AB, out, sizeof out) == 1) {
        CHECK(SDL_GameControllerAddMapping(out) >= 0);
        CHECK(SDL_GameControllerGetBindForButton(gc, SDL_CONTROLLER_BUTTON_A).value.button == 1);
        CHECK(SDL_GameControllerGetBindForButton(gc, SDL_CONTROLLER_BUTTON_B).value.button == 0);
        CHECK(SDL_GameControllerGetBindForButton(gc, SDL_CONTROLLER_BUTTON_X).value.button == 2);
        SDL_free(m);
        /* The RG552 ends up swapped exactly once: its new mapping isn't
         * swapped again. */
        m = SDL_GameControllerMapping(gc);
        CHECK(m && gdl_pad_swap_mapping(m, GDL_PAD_SWAP_AB, out, sizeof out) == 0);
    } else {
        CHECK(!"SDL's mapping for the virtual pad wasn't SDL's default");
    }
    SDL_free(m);
    /* auto: the Switch's buttons for this pad; xbox and switch as set. */
    set_env("GDL_GLYPHS", "auto");
    CHECK(gdl_glyphs_switch() == 1);
    set_env("GDL_GLYPHS", "xbox");
    CHECK(gdl_glyphs_switch() == 0);
    set_env("GDL_GLYPHS", "switch");
    CHECK(gdl_glyphs_switch() == 1);
    /* The Buttons page's Pictures line: its choice wins for the run. */
    gdl_glyphs_choose("xbox");
    CHECK(strcmp(gdl_glyphs_value(), "xbox") == 0 && gdl_glyphs_switch() == 0);
    gdl_glyphs_choose("auto");
    CHECK(strcmp(gdl_glyphs_value(), "auto") == 0 && gdl_glyphs_switch() == 1);
    gdl_glyphs_choose("switch");
    CHECK(strcmp(gdl_glyphs_value(), "switch") == 0 && gdl_glyphs_switch() == 1);
    SDL_GameControllerClose(gc);
    SDL_JoystickDetachVirtual(index);
    SDL_Quit();
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    table();
    swaps();
    with_sdl();
    if (failures) {
        fprintf(stderr, "pad_layout: %d failed\n", failures);
        return 1;
    }
    printf("pad_layout: ok\n");
    return 0;
}
