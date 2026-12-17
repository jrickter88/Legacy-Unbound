/* The word START in the game's text, as the Switch's + button: PLUS
 * (include/gdl_button_words.h). */
#include "gdl_button_words.h"
#include "gdl_pad_layout.h"
#include "gdl_platform.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int mode = -1; /* 1 = Switch words */

int gdl_button_words_on(void)
{
    if (mode < 0) {
        /* The same setting as the button pictures: one choice of controller. */
        mode = gdl_glyphs_switch();
    }
    return mode;
}

void gdl_button_words_set(int on)
{
    mode = on ? 1 : 0;
}

static const char word[] = "START";
/* The game's fonts have no + sign, so the button's name. */
static const char plus[] = "PLUS";
#define WORD_LEN (sizeof(word) - 1)
#define PLUS_LEN (sizeof(plus) - 1)

static int word_char(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

/* One string, s[0..len) with its NUL (or the block's end) after it. */
static int one_string(char *s, size_t len)
{
    size_t i, end = len;
    int changed = 0, spaced = 0;

    for (i = 0; i < len; i++)
        if (s[i] == ' ' || s[i] == '\n')
            spaced = 1;
    if (!spaced || len < WORD_LEN)
        return 0;
    for (i = 0; i + WORD_LEN <= end; i++) {
        if (memcmp(s + i, word, WORD_LEN) != 0)
            continue;
        if ((i > 0 && word_char(s[i - 1])) || (i + WORD_LEN < end && word_char(s[i + WORD_LEN])))
            continue;
        memcpy(s + i, plus, PLUS_LEN);
        memmove(s + i + PLUS_LEN, s + i + WORD_LEN, end - (i + WORD_LEN));
        end -= WORD_LEN - PLUS_LEN;
        memset(s + end, 0, len - end);
        i += PLUS_LEN - 1;
        changed++;
    }
    return changed;
}

int gdl_button_words_text(char *buf, size_t n)
{
    size_t start = 0, i;
    int changed = 0;

    for (i = 0; i <= n; i++) {
        if (i == n || buf[i] == '\0') {
            if (i > start)
                changed += one_string(buf + start, i - start);
            start = i + 1;
        }
    }
    return changed;
}

int gdl_button_words_is_text_file(const char *path)
{
    size_t n = path ? strlen(path) : 0;

    return n >= 4 && path[n - 4] == '.' && tolower((unsigned char)path[n - 3]) == 'r' &&
           tolower((unsigned char)path[n - 2]) == 'o' && tolower((unsigned char)path[n - 1]) == 'm';
}

/* The retail XBE's strings that name Start (its .data, by game address). */
static const struct {
    uint32_t va;
    const char *text;
} xbe_strings[] = {
    {0x00117468, "Press START"},  /* the title */
    {0x00117A10, "Press\nSTART"}, /* the player panels */
    {0x00118684, "Press START"},  /* the title, after the attract loop */
    {0x001265C4, "Press START"},  /* the save screen: "to Save/Load" follows */
};

int gdl_button_words_xbe(uint8_t *(*at)(void *ctx, uint32_t va, uint32_t n), void *ctx)
{
    size_t i;
    int changed = 0;

    for (i = 0; i < sizeof(xbe_strings) / sizeof(xbe_strings[0]); i++) {
        size_t len = strlen(xbe_strings[i].text);
        uint8_t *p = at(ctx, xbe_strings[i].va, (uint32_t)len + 1);

        if (!p || memcmp(p, xbe_strings[i].text, len + 1) != 0)
            continue;
        changed += one_string((char *)p, len);
    }
    if (changed)
        fprintf(stderr, "gdl: words: START shown as PLUS in %d of the game's own strings\n", changed);
    return changed;
}

/* The XBE's strings that name the Xbox, its hard disk or its console (the
 * save screens, by game address), as this machine. Each slot has room up
 * to the next string (NUL padding), checked before a longer word goes in. */
#ifdef __SWITCH__
#define HERE(sw, pc) sw
#else
#define HERE(sw, pc) pc
#endif
#ifdef __APPLE__
#define THIS_PC "Mac"
#else
#define THIS_PC "PC"
#endif
static const struct {
    uint32_t va, room;
    const char *text, *here;
} platform_strings[] = {
    {0x00117938, 0x44, "Your Xbox HardDisk doesn't have enough\nfree blocks to save games.\n",
     HERE("Your SD Card doesn't have enough\nfree blocks to save games.\n",
          "Your " THIS_PC " HardDisk doesn't have enough\nfree blocks to save games.\n")},
    {0x0012619C, 8, "Xbox", HERE("Switch", THIS_PC)},          /* The Xbox HardDisk */
    {0x001261A4, 12, "HardDisk", HERE("SD Card", NULL)},     /* will now be accessed. */
    {0x001261EC, 8, "Xbox", HERE("Switch", THIS_PC)},          /* Please do not turn off your */
    {0x001261F4, 12, "console.", HERE(NULL, "or quit.")},
    {0x0012621C, 12, "HardDisk", HERE("SD Card", NULL)},     /* No Gauntlet save data on */
    {0x00126274, 12, "HardDisk", HERE("SD Card", NULL)},     /* Unformatted */
    {0x0012631C, 12, "HardDisk", HERE("SD Card", NULL)},     /* Unformatted */
    {0x00126330, 12, "HardDisk", HERE("SD Card", NULL)},     /* Format */
    {0x0012637C, 8, "XBOX", HERE("SWITCH", THIS_PC)},          /* No Gauntlet save data on */
    {0x00126384, 12, "HardDisk.", HERE("SD Card.", NULL)},
    {0x0012640C, 8, "Xbox", HERE("Switch", THIS_PC)},          /* Please do not turn off your */
    {0x00126414, 12, "console.", HERE(NULL, "or quit.")},
    {0x001264AC, 8, "Xbox", HERE("Switch", THIS_PC)},          /* Loading from */
    {0x001264B4, 12, "HardDisk.", HERE("SD Card.", NULL)},
    {0x001264DC, 12, "your Xbox", HERE("your Switch", "your " THIS_PC)}, /* Please do not turn off */
    {0x001264E8, 12, "console.", HERE(NULL, "or quit.")},
};

int gdl_platform_words_xbe(uint8_t *(*at)(void *ctx, uint32_t va, uint32_t n), void *ctx)
{
    size_t i, j;
    int changed = 0;

    for (i = 0; i < sizeof(platform_strings) / sizeof(platform_strings[0]); i++) {
        const char *here = platform_strings[i].here;
        size_t len = strlen(platform_strings[i].text), room = platform_strings[i].room;
        uint8_t *p;

        if (!here || strlen(here) + 1 > room)
            continue;
        p = at(ctx, platform_strings[i].va, (uint32_t)room);
        if (!p || memcmp(p, platform_strings[i].text, len + 1) != 0)
            continue;
        for (j = len; j < room && p[j] == 0; j++)
            ;
        if (j < room)
            continue; /* not padding: another string starts in the room */
        memset(p, 0, room);
        memcpy(p, here, strlen(here));
        changed++;
    }
    if (changed)
        fprintf(stderr, "gdl: words: the Xbox named as this machine in %d of the game's own strings\n",
                changed);
    return changed;
}
