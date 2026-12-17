/* GDL_GAMECHECK=<file>: the game's rules as observable facts, for CI's
 * real-rules check (tools/ci.py, gamecheck_checks; docs/statehash.md).
 * Off unless set. Read from the game's own state after every frame, no
 * hooks in the decomp's code:
 *
 *   attacks   enemy attacks started: an enemy taking an attack action
 *             (0xc or 0x10, RequestEnemyAction in enemy.7.c and
 *             enemy.32b.c) or its attack_index going from -1 to a player
 *             (set as the swing starts; enemy_attack_control clears it
 *             when it lands), once a frame an enemy
 *   hits      enemy hits landed: increases of an enemy's attack_count
 *             (enemy_attack_control counts each damage_player)
 *   struck    frames an enemy's health fell: the players' blows landing
 *   damage    frames a playing player's health fell
 *   pickups   frames a playing player's gold, keys, potions or crystals
 *             (the gems, save.stuff's crystals) rose, or health rose (food)
 *   deaths    a playing player's health reaching 0 (a level's load,
 *             which takes players out of play too, isn't one)
 *   back      a player who died put back in play (state 1 again: the
 *             game's continue, which a lone player gets with no input)
 *
 * A line every 30 frames (about a second) and one at each death and game
 * over (game_mode 0x4014, init_over):
 *
 *   frame 600 mode 0x... hp 500.0,0.0,0.0,0.0 attacks 3 hits 2 struck 5 damage 2 pickups 0 deaths 0 back 0
 *       over 0 gold 0 keys 0 potions 0 gems 0
 *
 * The counters only grow, so the last line holds the run's totals.
 *
 * GDL_GAMECHECK_ITEMS=<frame> also lists, at that frame, every powerup in
 * the level (item type 1: gold, keys, food, potions...) with its subtype
 * (GrabPowerup's switch: 1 gold, 2 keys, 3 food, 4 potions), value,
 * active flags, position and name, to plan a pad route to one:
 *
 *   item 284 subtype 1 value 50 active 0x10 at 7.7,-2.4,7.1 Gold
 *
 * Saves (gamecheck.py's save run): GDL_GAMECHECK_SAVE=<frame>:<slot>
 * has the game write player 1 to that save slot at that frame with its
 * own PlayerWriteSaveFile (as the select screen's Save does), and
 * GDL_GAMECHECK_LOAD=<slot>[,<slot>...] reads each back at frame 30 with its own
 * XBOX_LoadGauntletPlayer, each with a line of the save's facts:
 *
 *   save slot 3 rc 1 name A class 0 leveltot 1 exp 0 gold_found 0 gems 1 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shared/enemy.h"
#include "shared/gamedefs.h"
#include "shared/item.h"
#include "shared/player.h"
#include "game/items.h"

int PlayerWriteSaveFile(int plyr, int slot);                /* player.13c.c */
int XBOX_LoadGauntletPlayer(struct P_SAVE *save, int slot); /* memcard.5.c */

/* A save's facts, the same line for the one written and the one read. */
static void save_line(FILE *out, const char *what, int slot, int rc, const struct P_SAVE *sv)
{
    int alt = sv->last_alttype, gems = 0, k;
    if (alt < 0 || alt > 15)
        alt = 0;
    for (k = 0; k < 8; k++)
        gems += sv->stuff[alt].crystals[k];
    fprintf(out, "%s slot %d rc %d name %.8s class %d leveltot %d exp %d gold_found %d gems %d\n", what, slot, rc,
            sv->name, sv->last_alttype, sv->leveltot, sv->atts[alt].exp, sv->stats[alt].gold_found, gems);
    fflush(out);
}

#define NE 25 /* enemies[] has 25 slots (common/enemies.c) */
#define GAME_OVER 0x4014 /* init_over's game_mode */

void gdl_gamecheck_frame(unsigned long long frame)
{
    static FILE *out;
    static int started;
    static int ok[4];
    static float hp[4];
    static int gold[4], keys[4], pots[4], gems[4], died[4];
    static int ehit[NE], eidx[NE], eact[NE];
    static float ehp[NE];
    static unsigned backs, attacks, hits, struck, damage, pickups, deaths, overs;
    static int mode;
    int i, event = 0;

    if (!started) {
        const char *path = getenv("GDL_GAMECHECK");
        started = 1;
        if (!path || !*path)
            return;
        out = fopen(path, "w");
        if (!out) {
            printf("gdl: GDL_GAMECHECK: can't write %s\n", path);
            return;
        }
        printf("gdl: gamecheck: the game's rules to %s every 30 frames\n", path);
        for (i = 0; i < NE; i++)
            eidx[i] = -1;
    }
    if (!out)
        return;

    for (i = 0; i < 4; i++) {
        const struct player *pp = &players[i];
        int now = pp->state == 1;
        int g = 0, k;
        if (pp->alttype >= 0 && pp->alttype < 16)
            for (k = 0; k < 8; k++)
                g += pp->save.stuff[pp->alttype].crystals[k];
        if (now && ok[i]) {
            if (pp->health < hp[i])
                damage++;
            if (pp->health > hp[i] || pp->gold > gold[i] || pp->keys > keys[i] || pp->numpotions > pots[i] ||
                g > gems[i])
                pickups++;
        }
        if (ok[i] && hp[i] > 0 && pp->health <= 0) {
            deaths++;
            died[i] = 1;
            event = 1;
        }
        if (now && !ok[i] && died[i]) {
            backs++; /* the game put a player who died back in play */
            died[i] = 0;
            event = 1;
        }
        ok[i] = now;
        hp[i] = pp->health;
        gold[i] = pp->gold;
        keys[i] = pp->keys;
        pots[i] = pp->numpotions;
        gems[i] = g;
    }
    for (i = 0; i < NE; i++) {
        const struct enemy *e = &enemies[i];
        int idx = e->state ? e->attack_index : -1;
        int n = e->state ? e->attack_count : 0;
        int act = e->state ? e->action : -1;
        int swing = (act == 0xc || act == 0x10) && act != eact[i];
        if (swing || (idx >= 0 && eidx[i] < 0))
            attacks++;
        if (n > ehit[i])
            hits += n - ehit[i];
        if (e->state && eact[i] >= 0 && e->health < ehp[i])
            struck++;
        ehp[i] = e->health;
        eidx[i] = idx;
        eact[i] = act;
        ehit[i] = n;
    }
    if (game_mode == GAME_OVER && mode != GAME_OVER) {
        overs++;
        event = 1;
    }
    mode = game_mode;

    {
        static long save_at = -2, save_slot;
        static int loads[8], nloads;
        if (save_at == -2) {
            const char *e = getenv("GDL_GAMECHECK_SAVE");
            char *end;
            save_at = e && *e ? strtol(e, &end, 0) : -1;
            save_slot = save_at >= 0 && *end == ':' ? strtol(end + 1, NULL, 0) : 0;
            e = getenv("GDL_GAMECHECK_LOAD");
            while (e && *e && nloads < 8) {
                loads[nloads++] = (int)strtol(e, &end, 0);
                e = *end == ',' ? end + 1 : NULL;
            }
        }
        if (save_at >= 0 && frame == (unsigned long long)save_at && players[0].state == 1) {
            int rc = PlayerWriteSaveFile(0, (int)save_slot);
            save_line(out, "save", (int)save_slot, rc, &players[0].save);
        }
        for (i = 0; frame == 30 && i < nloads; i++) {
            static struct P_SAVE sv;
            int rc;
            memset(&sv, 0, sizeof sv);
            rc = XBOX_LoadGauntletPlayer(&sv, loads[i]);
            save_line(out, "load", loads[i], rc, &sv);
        }
    }
    {
        static long items_at = -2;
        if (items_at == -2) {
            const char *e = getenv("GDL_GAMECHECK_ITEMS");
            items_at = e && *e ? strtol(e, NULL, 0) : -1;
        }
        if (items_at >= 0 && frame == (unsigned long long)items_at && Items) {
            for (i = 0; i < NumItems; i++) {
                const struct item *it = &Items[i];
                const struct iteminfo_row *info = it->info ? ITEMINFO(it) : NULL;
                if (!info || info->type != 1)
                    continue;
                fprintf(out, "item %d subtype %d value %d active 0x%x at %.1f,%.1f,%.1f %.16s\n", i,
                        info->subtype, (int)it->data.powerup.value, (unsigned)it->active,
                        it->objgrp.worldmat[3][0], it->objgrp.worldmat[3][1], it->objgrp.worldmat[3][2],
                        info->desc);
            }
        }
    }
    if (frame % 30 == 0 || event) {
        fprintf(out,
                "frame %llu mode 0x%x hp %.1f,%.1f,%.1f,%.1f attacks %u hits %u struck %u damage %u pickups %u "
                "deaths %u back %u over %u gold %d keys %d potions %d gems %d\n",
                frame, (unsigned)game_mode, players[0].health, players[1].health, players[2].health,
                players[3].health, attacks, hits, struck, damage, pickups, deaths, backs, overs, gold[0], keys[0], pots[0],
                gems[0]);
        fflush(out);
    }
}
