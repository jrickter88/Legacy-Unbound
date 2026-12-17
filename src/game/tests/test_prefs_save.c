/* prefs_save.c: the game's own options written as they change, at most
 * every 250 ms, never in a netplay session, and not for what the menu
 * found when it opened. The clock, the session and the write are stubs. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void gdl_game_prefs_poll(void);

unsigned char GamePrefs[32];
static uint64_t now_us;
static int net, store, writes;
static unsigned char file[32];

uint64_t gdl_clock_us(void)
{
    return now_us;
}
int gdl_net_active(void)
{
    return net;
}
int gdl_store_active(void)
{
    return store;
}
int gdl_save_put_real_file(const char *xbox_path, const unsigned char *data, size_t n)
{
    if (strcmp(xbox_path, "T:\\GameOptions.opt") != 0 || n != sizeof file)
        return -1;
    memcpy(file, data, n);
    writes++;
    return 0;
}

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                        \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

/* The menu's frames: a poll every 33 ms for ms milliseconds. */
static void frames(int ms)
{
    for (int t = 0; t < ms; t += 33) {
        now_us += 33000;
        gdl_game_prefs_poll();
    }
}

int main(void)
{
    now_us = 1000000;
    GamePrefs[8] = 128; /* what the game loaded */
    frames(100);
    CHECK(writes == 0); /* the menu opening writes nothing */

    GamePrefs[8] = 120; /* a volume step */
    frames(33);
    CHECK(writes == 1 && file[8] == 120);
    for (int v = 119; v > 100; v--) { /* held down: a step a frame */
        GamePrefs[8] = (unsigned char)v;
        frames(33);
    }
    CHECK(writes > 1 && writes <= 4); /* at most every 250 ms */
    frames(300);
    CHECK(file[8] == 101); /* the last one lands */
    {
        int w = writes;
        frames(1000);
        CHECK(writes == w); /* nothing changed: nothing written */
    }

    net = 1; /* a LAN or online game: the session's options */
    GamePrefs[8] = 50;
    frames(500);
    CHECK(file[8] == 101);
    net = 0;
    frames(500);
    CHECK(file[8] == 101); /* taken as the session left them */

    now_us += 5000000; /* the menu closed, then the game loaded a save's options */
    GamePrefs[8] = 90;
    frames(500);
    CHECK(file[8] == 101);

    if (fails)
        return 1;
    printf("prefs_save: PASS\n");
    return 0;
}
