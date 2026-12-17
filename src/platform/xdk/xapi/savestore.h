/* The session's saves, in memory (savestore.c, docs/netplay.md "Each
 * player's own characters").
 *
 * In a netplay session the game's T:\ and U:\ are served from here, not
 * from the disk: every console holds every player's eight save slots and
 * the same options, built from fixed-size records (include/gdl_charrec.h)
 * that each console checked itself. Each player (seat) has its own U:\,
 * its console's characters at the slot numbers they have on its disk; the
 * game's character select picks whose U:\ it sees (gdl_store_view) for
 * the player it is handling. Nothing another console sent is ever written
 * to this console's storage: a save to this console's own U:\ also goes
 * to its disk, into the same slot.
 *
 * The set every console loads (all little-endian):
 *   0  "GDLS"
 *   4  u16 version (GDL_STORE_VERSION)
 *   6  u8  records that follow (0 to 32)
 *   7  u8  1 if the options hold the host's, 0 for none (the game's defaults)
 *   8  8   zero
 *  16  32  the options (PREFS)
 *  48  records, GDL_CHAR_RECORD each, by seat then slot, each (seat, slot)
 *      once: the record's seat and slot are the player's and its save slot */
#ifndef GDL_XAPI_SAVESTORE_H
#define GDL_XAPI_SAVESTORE_H

#include <stddef.h>
#include <stdint.h>

#include "gdl_charrec.h"

#define GDL_STORE_VERSION 2u
#define GDL_STORE_SEATS 4
#define GDL_STORE_RECORDS (GDL_STORE_SEATS * GDL_CHAR_SLOTS)
#define GDL_STORE_HEAD (16u + GDL_PREFS_SIZE)
#define GDL_STORE_MAX (GDL_STORE_HEAD + GDL_STORE_RECORDS * GDL_CHAR_RECORD)

/* This console's own characters from its disk: up to 8 records, the most
 * recently saved first, each with this seat and the save slot it came
 * from. Kept for gdl_store_load's check. Returns how many. */
int gdl_store_mine(unsigned seat, unsigned char *recs);

/* The host's set for the seats in `seats` (a mask; the host, seat 0, is
 * always in): each seat's records (as gdl_store_mine gave them: recs[seat],
 * nrecs[seat]) in that seat's own slots, the ones they came from. Each
 * record is checked again; one with another seat, or a save slot twice,
 * is left out. prefs: the options, or NULL. Returns the set's length in
 * out (GDL_STORE_MAX bytes). */
size_t gdl_store_assign(unsigned char *out, const unsigned char *prefs, unsigned seats,
                        const unsigned char *const recs[4], const int nrecs[4]);

/* This console's options from its disk into prefs; 0 if it has none. */
int gdl_store_own_prefs(unsigned char prefs[GDL_PREFS_SIZE]);

/* Checks a set and serves it as T:\ and U:\ from now on. This seat's
 * records must be exactly the characters gdl_store_mine read, each in the
 * slot it came from: so a host can't have this console save anything but
 * its own character over its own save slot, nor hide one of its saves so
 * that a new character goes over it. 0, or -1 for a set that isn't whole
 * and well formed. */
int gdl_store_load(const unsigned char *set, size_t len, unsigned seat);
/* The same for a console joining mid-game (net.c, "Joining mid-game"):
 * the session's set from its start, where this seat may hold a player's
 * who has since left; nothing of this seat is its own until
 * gdl_store_seat_set gives it its characters. */
int gdl_store_load_late(const unsigned char *set, size_t len, unsigned seat);
/* A player arriving mid-game: seat's U:\ replaced by these n records (as
 * gdl_store_mine gave them, seat and slot each the player's). On the
 * console whose seat it is they must be exactly its own, as gdl_store_load
 * checks, and its slots are its own from then on. 0, or -1 with nothing
 * changed. */
int gdl_store_seat_set(unsigned seat, const unsigned char *recs, int n);

/* An authenticated reconnect plays its historical save set in memory.
 * The second call is for a seat that originally arrived mid-game. They
 * never grant disk writes; resume_live rechecks those after catch-up. */
int gdl_store_load_resume(const unsigned char *set, size_t len, unsigned seat);
int gdl_store_seat_restore(unsigned seat, const unsigned char *recs, int n);
void gdl_store_resume_live(void);

int gdl_store_active(void);
/* Whose U:\ the game sees: player `plyr` (0 to 3, the player's seat), or
 * -1 for the default (the host's). The game's character select sets it
 * around each player's list, load and save (src/game/patches.txt) and puts
 * it back to -1; a rollback barrier that goes back puts it back too (file.c
 * gdl_xapi_write_barrier). Nothing outside a session. */
void gdl_store_view(int plyr);
int gdl_store_viewer(void);
/* The game's character select (src/game/patches.txt, PlayerLoadSaveFile
 * and PlayerWriteSaveFile): player `plyr` may load or save slot `slot`;
 * in a session any of the eight in its own U:\. Always 1 outside one. */
int gdl_store_slot_ok(int plyr, int slot);
/* The character select's save lists, one per player in a session (the
 * game keeps one, all_dirs): entry i's name for player plyr's list, kept
 * here, or `name` itself outside a session. */
const char *gdl_store_list_name(int plyr, int i, const char *name);
/* The game's level for player plyr's slot: in a session 0 if the slot
 * holds a save in that player's U:\, else -1; outside one, `level`. */
int gdl_store_slot_level(int plyr, int slot, int level);

/* Files on T:\ and U:\ while the store is active (file.c, save.c). Paths
 * are Xbox paths; the store keeps at most 128 entries of up to 64 KB. */
typedef struct GdlMemFile GdlMemFile;
int gdl_store_claims(const char *xbox_path);
/* disposition as CreateFile's; *err gets the Win32 error (or 0, or
 * ERROR_ALREADY_EXISTS as CreateFile reports it). NULL when it fails. */
GdlMemFile *gdl_store_open(const char *xbox_path, int write, unsigned disposition, unsigned *err);
uint64_t gdl_store_size(GdlMemFile *f);
size_t gdl_store_read(GdlMemFile *f, uint64_t pos, void *buf, size_t n);
size_t gdl_store_write(GdlMemFile *f, uint64_t pos, const void *buf, size_t n);
/* Closes; a save slot's Game.xsv or the options written by this
 * console's own slot are put on its disk then. */
void gdl_store_close(GdlMemFile *f, int wrote);

/* Save folders (save.c). dir is a folder name (gdl_save_dir_name). */
int gdl_store_save_exists(char drive, const char *dir);
int gdl_store_save_create(char drive, const char *dir, const uint16_t *name); /* 0 or -1 */
int gdl_store_save_delete(char drive, const char *dir);                       /* 0 or -1 if none */
/* Calls fn for each save folder on the drive, in name order. */
void gdl_store_save_list(char drive, void (*fn)(const char *dir, void *ctx), void *ctx);
/* A file's bytes, up to max; how many, or -1 if there is none. */
int gdl_store_file(const char *xbox_path, unsigned char *buf, size_t max);
/* The same in player plyr's U:\ (T:\ is everyone's), whoever the game sees. */
int gdl_store_file_of(int plyr, const char *xbox_path, unsigned char *buf, size_t max);

/* save.c: SHA-1 as the game's signatures, and a save written to this
 * console's own disk, into real slot `slot` (its Game.xsv and, if meta,
 * its SaveMeta.xbx), crash-safe. */
void gdl_save_sign(const void *data, size_t n, unsigned char out[20]);
int gdl_save_put_real(int slot, const unsigned char *meta, size_t meta_n, const unsigned char *xsv,
                      size_t xsv_n);
int gdl_save_put_real_file(const char *xbox_path, const unsigned char *data, size_t n);

#endif
