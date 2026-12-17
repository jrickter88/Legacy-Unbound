/* The game's own options (GamePrefs: music and effects volume, stereo,
 * screen position, difficulty, compass, multiplayer) saved as they change.
 *
 * The game writes T:\GameOptions.opt only when a character's save is made
 * (MemCardCreateGaunt), so a change in Options was lost unless one was.
 * DoOptions calls gdl_game_prefs_poll each frame (src/game/patches.txt);
 * when GamePrefs differs from what was last written it goes to the file
 * through the store's crash-safe write, as the netplay store's host does.
 * A slider held down writes at most every WRITE_US. Not in a LAN or online
 * game: there the options are the session's (savestore.c). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "gdl_charrec.h"
#include "gdl_net.h"
#include "gdl_platform.h"

struct PREFS;
extern struct PREFS GamePrefs;
int gdl_save_put_real_file(const char *xbox_path, const unsigned char *data, size_t n); /* save.c */
int gdl_store_active(void);                                                              /* savestore.c */

#define WRITE_US 250000u
/* Longer than this since the last poll: the menu was closed meanwhile, so
 * what GamePrefs holds now is taken as written (the game loads it). */
#define AWAY_US 500000u

static unsigned char written[GDL_PREFS_SIZE];
static uint64_t last_poll, last_write;

void gdl_game_prefs_poll(void)
{
    const unsigned char *now = (const unsigned char *)&GamePrefs;
    uint64_t t = gdl_clock_us();
    int away = !last_poll || t - last_poll > AWAY_US;

    last_poll = t;
    if (away || gdl_net_active() || gdl_store_active()) {
        memcpy(written, now, sizeof written);
        return;
    }
    if (memcmp(written, now, sizeof written) == 0 || t - last_write < WRITE_US)
        return;
    last_write = t;
    if (gdl_save_put_real_file("T:\\GameOptions.opt", now, sizeof written) != 0) {
        fprintf(stderr, "gdl: options: the game's options weren't saved\n");
        return;
    }
    memcpy(written, now, sizeof written);
}
