/* Controllers' face-button layouts (include/gdl_pad_layout.h). */
#include "gdl_pad_layout.h"
#include "gdl_platform.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>

#define SWAP_AB GDL_PAD_SWAP_AB
#define SWAP_XY GDL_PAD_SWAP_XY
#define NINTENDO GDL_PAD_NINTENDO_LABELS
#define SETTING GDL_PAD_LAYOUT_SETTING

/* Known pads (docs/android.md, "Controllers", has each one's source). A
 * row matches by vendor (and product, when not 0) when it gives them, and
 * by name when it gives one; the first row that matches counts, so a
 * device's other modes come before its name. Pads that go by position and
 * have Xbox (or PlayStation) letters need no row: Xbox, PlayStation and
 * Switch Pro pads over Bluetooth (AOSP's key layouts put BUTTON_A at the
 * bottom), Razer Kishi, Backbone, GameSir, Logitech G Cloud. Rows without
 * a swap only give the letters. */
static const struct {
    unsigned short vendor, product;
    const char *name;
    int flags;
} pads[] = {
    /* Anbernic RG552 (Android 9): its retrogame_joypad.kl gives the right
     * button (A) BUTTON_A and the bottom one (B) BUTTON_B, while the top
     * (X) and left (Y) already land as the Xbox's Y and X. Checked on the
     * device. */
    {0x484b, 0x1101, "retrogame_joypad", SWAP_AB | NINTENDO},
    /* AYN Odin: "Odin Controller", 2020:0111, by letter; its Xbox style
     * (Odin Settings) is 2020:0112 and goes by position. The Odin 2s keep
     * the name (unchecked). */
    {0x2020, 0x0112, NULL, NINTENDO | SETTING},
    {0, 0, "Odin Controller", SWAP_AB | SWAP_XY | NINTENDO | SETTING},
    /* Retroid Pockets: "Retroid Pocket Controller" (2S, 4, 4 Pro, 5, Mini,
     * Flip 2; 2022:3001 on the 5), the 2+ and 3 under their own names, by
     * letter. The Xbox controller style (Settings > Input) is "Xbox
     * Wireless Controller", 2022:3002, by position. */
    {0x2022, 0x3002, NULL, NINTENDO | SETTING},
    {0, 0, "Retroid Pocket Controller", SWAP_AB | SWAP_XY | NINTENDO | SETTING},
    {0, 0, "Retroid Pocket 2 Plus Controller", SWAP_AB | SWAP_XY | NINTENDO | SETTING},
    {0, 0, "Retro Station Controller", SWAP_AB | SWAP_XY | NINTENDO | SETTING},
    /* Nintendo: the Switch Pro Controller (and 8BitDo pads in Switch mode),
     * Joy-Cons. */
    {0x057e, 0x2009, NULL, NINTENDO},
    {0x057e, 0x2006, NULL, NINTENDO},
    {0x057e, 0x2007, NULL, NINTENDO},
    {0x057e, 0x200e, NULL, NINTENDO},
    /* 8BitDo in D-input (Android) mode: Pro 2 and Lite 2 by letter, not in
     * SDL's list; the SN30 Pro's 2dc8:6101 has an AOSP key layout that goes
     * by position; the Ultimate has Xbox letters; the rest are in SDL's
     * list, which maps them by position. In X-input mode they are an Xbox
     * pad (045e:028e or 02e0) and need nothing. */
    {0x2dc8, 0x6006, NULL, SWAP_AB | SWAP_XY | NINTENDO},
    {0x2dc8, 0x5111, NULL, SWAP_AB | SWAP_XY | NINTENDO},
    {0x2dc8, 0x3012, NULL, 0},
    {0x2dc8, 0, NULL, NINTENDO},
};

int gdl_pad_layout(unsigned vendor, unsigned product, const char *name)
{
    size_t i;

    for (i = 0; i < sizeof pads / sizeof pads[0]; i++) {
        if (pads[i].vendor && (vendor != pads[i].vendor || (pads[i].product && product != pads[i].product)))
            continue;
        if (pads[i].name) {
            size_t n = strlen(pads[i].name);
            if (!name)
                continue;
            if (n && pads[i].name[n - 1] == '*' ? strncmp(name, pads[i].name, n - 1) != 0
                                                : strcmp(name, pads[i].name) != 0)
                continue;
        }
        return GDL_PAD_KNOWN | pads[i].flags;
    }
    return 0;
}

/* The value of field key ("a:") in a mapping, up to its comma. */
static const char *field(const char *m, const char *key, size_t *len)
{
    size_t k = strlen(key);
    const char *p = m;

    for (;;) {
        if (!strncmp(p, key, k)) {
            *len = strcspn(p + k, ",");
            return p + k;
        }
        p = strchr(p, ',');
        if (!p)
            return NULL;
        p++;
    }
}

static int is(const char *m, const char *key, const char *value)
{
    size_t len;
    const char *v = field(m, key, &len);

    return v && len == strlen(value) && !strncmp(v, value, len);
}

int gdl_pad_swap_mapping(const char *in, int flags, char *out, size_t size)
{
    int ab = (flags & GDL_PAD_SWAP_AB) && is(in, "a:", "b0") && is(in, "b:", "b1");
    int xy = (flags & GDL_PAD_SWAP_XY) && is(in, "x:", "b2") && is(in, "y:", "b3");
    size_t n = 0;
    const char *p = in;

    if (!ab && !xy)
        return 0;
    while (*p) {
        size_t len = strcspn(p, ",");
        const char *v = p;
        char swapped[8];

        if (ab && (!strncmp(p, "a:", 2) || !strncmp(p, "b:", 2)))
            snprintf(swapped, sizeof swapped, "%c:%s", p[0], p[0] == 'a' ? "b1" : "b0"), v = swapped;
        else if (xy && (!strncmp(p, "x:", 2) || !strncmp(p, "y:", 2)))
            snprintf(swapped, sizeof swapped, "%c:%s", p[0], p[0] == 'x' ? "b3" : "b2"), v = swapped;
        if (v == swapped)
            len = strlen(swapped);
        if (n + len + 2 > size)
            return -1;
        if (n)
            out[n++] = ',';
        memcpy(out + n, v, len);
        n += len;
        p += strcspn(p, ",");
        if (*p == ',')
            p++;
    }
    out[n] = 0;
    return 1;
}

int gdl_pad_layout_connected(void)
{
    int d, f;

    if (!SDL_WasInit(SDL_INIT_JOYSTICK))
        return 0;
    for (d = 0; d < SDL_NumJoysticks(); d++) {
        const char *name = SDL_JoystickNameForIndex(d);
        if (name && strstr(name, "joy2touch"))
            continue;
        f = gdl_pad_layout(SDL_JoystickGetDeviceVendor(d), SDL_JoystickGetDeviceProduct(d), name);
        if (f)
            return f;
    }
    return 0;
}

static char chosen[8]; /* from the Buttons page, this run */

const char *gdl_glyphs_value(void)
{
    const char *v = chosen[0] ? chosen : gdl_setting_or_default("GDL_GLYPHS");

    if (v && (v[0] == 's' || v[0] == 'S'))
        return "switch";
    if (v && SDL_strcasecmp(v, "auto") == 0)
        return "auto";
    return "xbox";
}

void gdl_glyphs_choose(const char *value)
{
    snprintf(chosen, sizeof chosen, "%s", value);
    if (gdl_config_path()[0] && gdl_setting_save("GDL_GLYPHS", chosen) == 0)
        fprintf(stderr, "gdl: glyphs = %s saved to %s\n", chosen, gdl_config_path());
}

int gdl_glyphs_switch(void)
{
    static int from_pad = -1;
    const char *v = gdl_glyphs_value();

    if (v[0] == 's')
        return 1;
    if (v[0] != 'a')
        return 0;
#ifdef __SWITCH__
    from_pad = 1; /* the Switch's own pads */
#endif
    /* Once, from the pads SDL lists when the controllers start (the
     * built-in one on a handheld), so the pictures, the words and the
     * Buttons page agree for the whole run. */
    if (from_pad < 0) {
        if (!SDL_WasInit(SDL_INIT_JOYSTICK))
            return 0;
        from_pad = (gdl_pad_layout_connected() & GDL_PAD_NINTENDO_LABELS) != 0;
        printf("gdl: glyphs: auto: the %s buttons, from the controller in hand\n", from_pad ? "Switch's" : "Xbox's");
        fflush(stdout);
    }
    return from_pad;
}
