/* The session's saves, in memory (savestore.h, docs/netplay.md "Each
 * player's own characters"). */
#include "savestore.h"

#include "xdk/xapi.h"
#include "xapi_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ENTS 128 /* 4 players x 8 slots x (folder, meta, save), the options, room */
#define FILE_MAX (64u * 1024u)
#define PATH_LEN 48
#define XSV_SIZE (20u + GDL_CHAR_SIZE)

struct GdlMemFile {
    int used, dir;
    int ns; /* U:\ entries: the player (seat) whose U:\ it is; T:\ 0 */
    char path[PATH_LEN]; /* "U:\000000000030\GAME.XSV", upper case */
    unsigned char *data;
    uint32_t size;
};

static GdlMemFile ents[ENTS];
static int active;
static unsigned my_seat;
static int viewer = -1; /* whose U:\ the game sees (gdl_store_view) */
/* This console's slots it may write to its disk: those it brought, and
 * those whose disk slot was still free at their first save. */
static uint8_t owned_mask;
/* A verified seat reclaim replays historical U: writes in memory only. */
static int resume_replay;
static uint8_t resume_origin_mask;
static unsigned char resume_origin[GDL_CHAR_SLOTS][GDL_CHAR_SIZE];
/* Every body the replay wrote to each of this seat's slots, as hashes: the
 * seat's saves up to its drop, this console's last real write among them. */
#define RESUME_SEEN_MAX 256
static uint64_t resume_seen[GDL_CHAR_SLOTS][RESUME_SEEN_MAX];
static unsigned resume_seen_n[GDL_CHAR_SLOTS];
static char list_names[GDL_STORE_SEATS][GDL_CHAR_SLOTS][9];

/* What gdl_store_mine read: this console's own characters, by its save
 * slot, as checked records' bodies. */
static uint8_t mine_mask;
static unsigned mine_seat = 0xFFu; /* none read yet */
static unsigned char mine_body[GDL_CHAR_SLOTS][GDL_CHAR_SIZE];

/* Paths ---------------------------------------------------------------- */

/* "u:/000000000030//game.xsv" to "U:\000000000030\GAME.XSV"; a drive
 * root is "U:". -1 for anything else, "." and ".." among them. */
static int norm(const char *in, char out[PATH_LEN])
{
    size_t n = 2;

    if (!in || !isalpha((unsigned char)in[0]) || in[1] != ':')
        return -1;
    out[0] = (char)toupper((unsigned char)in[0]);
    out[1] = ':';
    in += 2;
    while (*in) {
        const char *s;
        size_t k;
        while (*in == '\\' || *in == '/')
            in++;
        if (!*in)
            break;
        s = in;
        while (*in && *in != '\\' && *in != '/')
            in++;
        k = (size_t)(in - s);
        if ((k == 1 && s[0] == '.') || (k == 2 && s[0] == '.' && s[1] == '.'))
            return -1;
        if (n + 1 + k >= PATH_LEN)
            return -1;
        out[n++] = '\\';
        for (size_t i = 0; i < k; i++) {
            unsigned char c = (unsigned char)s[i];
            if (c < 0x20 || c == ':')
                return -1;
            out[n++] = (char)toupper(c);
        }
    }
    out[n] = 0;
    return 0;
}

/* The namespace a normalized path is in: U:\ the viewer's, T:\ the one. */
static int ns_of(const char *path)
{
    return path[0] == 'U' && viewer > 0 ? viewer : 0;
}

static GdlMemFile *find_in(const char *path, int ns)
{
    for (int i = 0; i < ENTS; i++)
        if (ents[i].used && ents[i].ns == ns && strcmp(ents[i].path, path) == 0)
            return &ents[i];
    return NULL;
}

static GdlMemFile *find(const char *path)
{
    return find_in(path, ns_of(path));
}

static GdlMemFile *add_in(const char *path, int dir, int ns)
{
    for (int i = 0; i < ENTS; i++)
        if (!ents[i].used) {
            memset(&ents[i], 0, sizeof(ents[i]));
            ents[i].used = 1;
            ents[i].dir = dir;
            ents[i].ns = ns;
            snprintf(ents[i].path, PATH_LEN, "%s", path);
            return &ents[i];
        }
    return NULL;
}

static GdlMemFile *add(const char *path, int dir)
{
    return add_in(path, dir, ns_of(path));
}

static void drop(GdlMemFile *e)
{
    free(e->data);
    memset(e, 0, sizeof(*e));
}

/* A path's folder exists: the drive root always does. */
static int parent_ok(const char *path)
{
    char p[PATH_LEN];
    char *slash;

    snprintf(p, sizeof(p), "%s", path);
    slash = strrchr(p, '\\');
    if (!slash)
        return 0;
    *slash = 0;
    if (strlen(p) == 2)
        return 1;
    {
        GdlMemFile *d = find(p);
        return d && d->dir;
    }
}

static int put_file_in(const char *path, const void *data, size_t n, int ns)
{
    GdlMemFile *e = find_in(path, ns);

    if (!e && !(e = add_in(path, 0, ns)))
        return -1;
    free(e->data);
    e->data = n ? (unsigned char *)malloc(n) : NULL;
    if (n && !e->data) {
        drop(e);
        return -1;
    }
    if (n)
        memcpy(e->data, data, n);
    e->size = (uint32_t)n;
    return 0;
}

static int put_file(const char *path, const void *data, size_t n)
{
    return put_file_in(path, data, n, ns_of(path));
}

static void slot_dir(int slot, char out[13])
{
    WCHAR name[2] = {(WCHAR)('0' + slot), 0};
    gdl_save_dir_name(name, out);
}

/* The slot whose folder this is, or -1. */
static int slot_of_dir(const char *dir)
{
    char d[13];
    for (int s = 0; s < GDL_CHAR_SLOTS; s++) {
        slot_dir(s, d);
        if (strcmp(d, dir) == 0)
            return s;
    }
    return -1;
}

/* This console's own saves ---------------------------------------------- */

static int read_host(const char *path, unsigned char *buf, size_t want)
{
    FILE *f = fopen(path, "rb");
    size_t got;

    if (!f)
        return -1;
    got = fread(buf, 1, want, f);
    fclose(f);
    return got == want ? 0 : -1;
}

/* Real slot s's body, if it has a save the game would load (its
 * signature matches); its folder's time in *mtime. */
static int read_real(int s, unsigned char body[GDL_CHAR_SIZE], int64_t *mtime)
{
    static unsigned char xsv[XSV_SIZE];
    char d[13], xbox[64], path[GDL_PATH_MAX + 8];
    unsigned char sig[20];
    GdlPath p;

    slot_dir(s, d);
    snprintf(xbox, sizeof(xbox), "U:\\%s", d);
    if (gdl_xapi_resolve(xbox, &p) != 0 || p.kind != GDL_PATH_HOST || !gdl_host_is_dir(p.host_path))
        return -1;
    *mtime = gdl_host_mtime(p.host_path);
    snprintf(path, sizeof(path), "%s/Game.xsv", p.host_path);
    gdl_host_join_ci(path, sizeof(path), p.host_path, "Game.xsv");
    if (read_host(path, xsv, sizeof(xsv)) != 0) {
        /* Between the two renames of a save (hostfs.c gdl_host_commit). */
        strcat(path, ".bak");
        if (read_host(path, xsv, sizeof(xsv)) != 0)
            return -1;
    }
    gdl_save_sign(xsv + 20, GDL_CHAR_SIZE, sig);
    if (memcmp(sig, xsv, 20) != 0)
        return -1;
    memcpy(body, xsv + 20, GDL_CHAR_SIZE);
    return 0;
}

int gdl_store_mine(unsigned seat, unsigned char *recs)
{
    static unsigned char body[GDL_CHAR_SIZE];
    int have[GDL_CHAR_SLOTS], n = 0;
    int64_t when[GDL_CHAR_SLOTS];

    mine_mask = 0;
    mine_seat = seat;
    for (int s = 0; s < GDL_CHAR_SLOTS; s++)
        if (read_real(s, body, &when[s]) == 0)
            have[n++] = s;
    /* The most recently saved first; the earlier slot first on a tie. */
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && when[have[j]] > when[have[j - 1]]; j--) {
            int t = have[j];
            have[j] = have[j - 1];
            have[j - 1] = t;
        }
    for (int i = 0; i < n; i++) {
        unsigned char *r = recs + (size_t)i * GDL_CHAR_RECORD;
        read_real(have[i], body, &when[have[i]]);
        gdl_char_pack(r, body, seat, (unsigned)have[i]);
        memcpy(mine_body[have[i]], r + GDL_CHAR_HEADER, GDL_CHAR_SIZE);
        mine_mask |= (uint8_t)(1u << have[i]);
    }
    return n;
}

int gdl_store_own_prefs(unsigned char prefs[GDL_PREFS_SIZE])
{
    GdlPath p;

    if (gdl_xapi_resolve("T:\\GameOptions.opt", &p) != 0 || p.kind != GDL_PATH_HOST)
        return 0;
    if (read_host(p.host_path, prefs, GDL_PREFS_SIZE) != 0) {
        char bak[GDL_PATH_MAX + 8];
        snprintf(bak, sizeof(bak), "%s.bak", p.host_path);
        if (read_host(bak, prefs, GDL_PREFS_SIZE) != 0)
            return 0;
    }
    gdl_prefs_clamp(prefs);
    return 1;
}

/* The set ------------------------------------------------------------- */

size_t gdl_store_assign(unsigned char *out, const unsigned char *prefs, unsigned seats,
                        const unsigned char *const recs[4], const int nrecs[4])
{
    static unsigned char body[GDL_CHAR_SIZE];
    size_t at = GDL_STORE_HEAD;
    int count = 0;

    seats = (seats | 1u) & 0xFu;
    memset(out, 0, GDL_STORE_HEAD);
    memcpy(out, "GDLS", 4);
    out[4] = (unsigned char)GDL_STORE_VERSION;
    out[5] = (unsigned char)(GDL_STORE_VERSION >> 8);
    out[7] = prefs != NULL;
    if (prefs) {
        memcpy(out + 16, prefs, GDL_PREFS_SIZE);
        gdl_prefs_clamp(out + 16);
    }
    for (int seat = 0; seat < GDL_STORE_SEATS; seat++) {
        const unsigned char *slot_rec[GDL_CHAR_SLOTS] = {0};
        if (!(seats >> seat & 1))
            continue;
        for (int i = 0; recs[seat] && i < nrecs[seat] && i < GDL_CHAR_SLOTS; i++) {
            const unsigned char *r = recs[seat] + (size_t)i * GDL_CHAR_RECORD;
            unsigned rs, slot;
            /* Each record checked here too: its seat, a save slot once. */
            if (gdl_char_unpack(r, GDL_CHAR_RECORD, body, &rs, &slot) != 0 || rs != (unsigned)seat ||
                slot_rec[slot])
                continue;
            slot_rec[slot] = r;
        }
        /* In the player's own slots, the ones they came from. */
        for (int slot = 0; slot < GDL_CHAR_SLOTS; slot++)
            if (slot_rec[slot]) {
                unsigned rs, rslot;
                gdl_char_unpack(slot_rec[slot], GDL_CHAR_RECORD, body, &rs, &rslot);
                gdl_char_pack(out + at, body, rs, rslot);
                at += GDL_CHAR_RECORD;
                count++;
            }
    }
    out[6] = (unsigned char)count;
    return at;
}

/* The game's SaveMeta.xbx text, "Name=<name>", UTF-16LE with its mark. */
static size_t meta_text(const unsigned char *body, unsigned char out[64])
{
    char name[9], text[24];
    size_t n, k = 0;

    gdl_char_name(body, name);
    n = (size_t)snprintf(text, sizeof(text), "Name=%s\r\n", name);
    out[k++] = 0xFF;
    out[k++] = 0xFE;
    for (size_t i = 0; i < n; i++) {
        out[k++] = (unsigned char)text[i];
        out[k++] = 0;
    }
    return k;
}

static int load_late; /* gdl_store_load_late: this seat's records aren't checked */

int gdl_store_load(const unsigned char *set, size_t len, unsigned seat)
{
    static unsigned char bodies[GDL_STORE_RECORDS][GDL_CHAR_SIZE];
    unsigned rseat[GDL_STORE_RECORDS], rslot[GDL_STORE_RECORDS];
    const unsigned char *rec;
    unsigned char prefs[GDL_PREFS_SIZE];
    unsigned ours = 0;
    int count, last = -1;

    if (!set || len < GDL_STORE_HEAD || memcmp(set, "GDLS", 4) != 0 ||
        (unsigned)(set[4] | set[5] << 8) != GDL_STORE_VERSION || set[6] > GDL_STORE_RECORDS || set[7] > 1 ||
        seat >= GDL_STORE_SEATS)
        return -1;
    for (int i = 8; i < 16; i++)
        if (set[i])
            return -1;
    count = set[6];
    if (len != GDL_STORE_HEAD + (size_t)count * GDL_CHAR_RECORD)
        return -1;
    rec = set + GDL_STORE_HEAD;
    for (int i = 0; i < count; i++, rec += GDL_CHAR_RECORD) {
        int key;
        if (gdl_char_unpack(rec, GDL_CHAR_RECORD, bodies[i], &rseat[i], &rslot[i]) != 0)
            return -1;
        /* By seat then slot, each once. */
        key = (int)(rseat[i] * GDL_CHAR_SLOTS + rslot[i]);
        if (key <= last)
            return -1;
        last = key;
        /* Ours: one of our own characters, exactly as we sent it, in the
         * save slot it came from. */
        if (rseat[i] == seat && !load_late) {
            if (mine_seat != seat || !(mine_mask >> rslot[i] & 1) ||
                memcmp(mine_body[rslot[i]], bodies[i], GDL_CHAR_SIZE) != 0)
                return -1;
            ours |= 1u << rslot[i];
        }
    }
    /* And every one of them: a slot shown empty here gets a new character,
     * which this console saves over that slot on its disk. */
    if (!load_late && ours != (mine_seat == seat ? mine_mask : 0u))
        return -1;

    for (int i = 0; i < ENTS; i++)
        if (ents[i].used)
            drop(&ents[i]);
    for (int i = 0; i < count; i++) {
        char d[13], path[PATH_LEN];
        static unsigned char xsv[XSV_SIZE];
        unsigned char meta[64];
        int ns = (int)rseat[i];
        slot_dir((int)rslot[i], d);
        snprintf(path, sizeof(path), "U:\\%s", d);
        add_in(path, 1, ns);
        snprintf(path, sizeof(path), "U:\\%s\\SAVEMETA.XBX", d);
        put_file_in(path, meta, meta_text(bodies[i], meta), ns);
        gdl_save_sign(bodies[i], GDL_CHAR_SIZE, xsv);
        memcpy(xsv + 20, bodies[i], GDL_CHAR_SIZE);
        snprintf(path, sizeof(path), "U:\\%s\\GAME.XSV", d);
        put_file_in(path, xsv, sizeof(xsv), ns);
    }
    if (set[7]) {
        memcpy(prefs, set + 16, GDL_PREFS_SIZE);
        gdl_prefs_clamp(prefs);
        put_file_in("T:\\GAMEOPTIONS.OPT", prefs, sizeof(prefs), 0);
    }
    my_seat = seat;
    resume_replay = 0;
    owned_mask = (uint8_t)ours;
    viewer = -1;
    active = 1;
    return 0;
}

int gdl_store_load_late(const unsigned char *set, size_t len, unsigned seat)
{
    int r;
    load_late = 1;
    r = gdl_store_load(set, len, seat);
    load_late = 0;
    if (r == 0)
        owned_mask = 0; /* the seat's own characters come with gdl_store_seat_set */
    return r;
}

static uint64_t body_hash(const unsigned char *b)
{
    uint64_t h = 1469598103934665603ull; /* FNV-1a */
    for (unsigned i = 0; i < GDL_CHAR_SIZE; i++)
        h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

static int resume_was_seen(unsigned s, const unsigned char *b)
{
    uint64_t h = body_hash(b);
    for (unsigned i = 0; i < resume_seen_n[s]; i++)
        if (resume_seen[s][i] == h)
            return 1;
    return 0;
}

static void resume_see(unsigned s, const unsigned char *b)
{
    if (resume_was_seen(s, b))
        return;
    if (resume_seen_n[s] == RESUME_SEEN_MAX) { /* the oldest go first */
        memmove(resume_seen[s], resume_seen[s] + 1, sizeof(resume_seen[s][0]) * (RESUME_SEEN_MAX - 1));
        resume_seen_n[s]--;
    }
    resume_seen[s][resume_seen_n[s]++] = body_hash(b);
}

static void remember_resume_origin(void)
{
    resume_origin_mask = 0;
    for (unsigned s = 0; s < GDL_CHAR_SLOTS; s++) {
        char dir[13], path[PATH_LEN];
        GdlMemFile *f;
        slot_dir((int)s, dir);
        snprintf(path, sizeof(path), "U:\\%s\\GAME.XSV", dir);
        f = find_in(path, (int)my_seat);
        if (f && f->size == XSV_SIZE) {
            resume_origin_mask |= (uint8_t)(1u << s);
            memcpy(resume_origin[s], f->data + 20, GDL_CHAR_SIZE);
        }
    }
}

int gdl_store_load_resume(const unsigned char *set, size_t len, unsigned seat)
{
    int r = gdl_store_load_late(set, len, seat);
    if (r == 0) {
        resume_replay = 1;
        memset(resume_seen_n, 0, sizeof(resume_seen_n));
        remember_resume_origin();
    }
    return r;
}

static int seat_set(unsigned seat, const unsigned char *recs, int n, int historical)
{
    static unsigned char bodies[GDL_CHAR_SLOTS][GDL_CHAR_SIZE];
    unsigned have = 0;

    if (!active || seat == 0 || seat >= GDL_STORE_SEATS || n < 0 || n > GDL_CHAR_SLOTS || (n && !recs))
        return -1;
    for (int i = 0; i < n; i++) {
        unsigned rs, sl;
        if (gdl_char_unpack(recs + (size_t)i * GDL_CHAR_RECORD, GDL_CHAR_RECORD, bodies[i], &rs, &sl) != 0 ||
            rs != seat || sl >= GDL_CHAR_SLOTS || (have >> sl & 1))
            return -1;
        have |= 1u << sl;
        /* This console's own: exactly what gdl_store_mine read, each in its slot. */
        if (!historical && seat == my_seat &&
            (mine_seat != seat || !(mine_mask >> sl & 1) || memcmp(mine_body[sl], bodies[i], GDL_CHAR_SIZE) != 0))
            return -1;
    }
    if (!historical && seat == my_seat && have != (mine_seat == seat ? mine_mask : 0u))
        return -1;
    for (int i = 0; i < ENTS; i++)
        if (ents[i].used && ents[i].ns == (int)seat && ents[i].path[0] == 'U')
            drop(&ents[i]);
    for (int i = 0; i < n; i++) {
        char d[13], path[PATH_LEN];
        static unsigned char xsv[XSV_SIZE];
        unsigned char meta[64];
        unsigned rs, sl;
        gdl_char_unpack(recs + (size_t)i * GDL_CHAR_RECORD, GDL_CHAR_RECORD, bodies[0], &rs, &sl);
        slot_dir((int)sl, d);
        snprintf(path, sizeof(path), "U:\\%s", d);
        add_in(path, 1, (int)seat);
        snprintf(path, sizeof(path), "U:\\%s\\SAVEMETA.XBX", d);
        put_file_in(path, meta, meta_text(bodies[0], meta), (int)seat);
        gdl_save_sign(bodies[0], GDL_CHAR_SIZE, xsv);
        memcpy(xsv + 20, bodies[0], GDL_CHAR_SIZE);
        snprintf(path, sizeof(path), "U:\\%s\\GAME.XSV", d);
        put_file_in(path, xsv, sizeof(xsv), (int)seat);
    }
    if (seat == my_seat && !historical)
        owned_mask = (uint8_t)have;
    return 0;
}

int gdl_store_seat_set(unsigned seat, const unsigned char *recs, int n)
{
    return seat_set(seat, recs, n, 0);
}

int gdl_store_seat_restore(unsigned seat, const unsigned char *recs, int n)
{
    int r;
    if (!resume_replay || seat != my_seat)
        return -1;
    r = seat_set(seat, recs, n, 1);
    if (r == 0)
        remember_resume_origin();
    return r;
}

void gdl_store_resume_live(void)
{
    if (!resume_replay)
        return;
    /* A slot may have changed since the match began. Let normal saves
     * update it only when disk holds one of its bodies from this session:
     * the match-start one or any the replay wrote, which takes in this
     * console's last real write before the drop. A disk save the session
     * never had stays as it is. Never flush the catch-up writes themselves. */
    owned_mask = 0;
    for (unsigned s = 0; s < GDL_CHAR_SLOTS; s++) {
        unsigned char disk[GDL_CHAR_SIZE];
        char dir[13], path[PATH_LEN];
        GdlMemFile *f;
        int64_t mtime;
        if (read_real((int)s, disk, &mtime) != 0)
            continue;
        slot_dir((int)s, dir);
        snprintf(path, sizeof(path), "U:\\%s\\GAME.XSV", dir);
        f = find_in(path, (int)my_seat);
        if (f && f->size == XSV_SIZE &&
            (memcmp(disk, f->data + 20, sizeof(disk)) == 0 ||
             ((resume_origin_mask & (1u << s)) && memcmp(disk, resume_origin[s], sizeof(disk)) == 0) ||
             resume_was_seen(s, disk)))
            owned_mask |= (uint8_t)(1u << s);
    }
    resume_replay = 0;
}

int gdl_store_active(void)
{
    return active;
}

void gdl_store_view(int plyr)
{
    viewer = active && plyr >= 0 && plyr < GDL_STORE_SEATS ? plyr : -1;
}

int gdl_store_viewer(void)
{
    return viewer;
}

int gdl_store_slot_ok(int plyr, int slot)
{
    /* A player's console is its seat: the host player 1, the joiners
     * players 2 to 4 (docs/netplay.md). Each has its own eight. */
    return !active || (plyr >= 0 && plyr < GDL_STORE_SEATS && slot >= 0 && slot < GDL_CHAR_SLOTS);
}

const char *gdl_store_list_name(int plyr, int i, const char *name)
{
    char *out;

    if (!active || plyr < 0 || plyr >= GDL_STORE_SEATS || i < 0 || i >= GDL_CHAR_SLOTS || !name)
        return name;
    out = list_names[plyr][i];
    /* The game's name field is 8 characters, not always ended. */
    memcpy(out, name, 8);
    out[8] = 0;
    return out;
}

int gdl_store_slot_level(int plyr, int slot, int level)
{
    char d[13], path[PATH_LEN];

    if (!active)
        return level;
    if (plyr < 0 || plyr >= GDL_STORE_SEATS || slot < 0 || slot >= GDL_CHAR_SLOTS)
        return -1;
    slot_dir(slot, d);
    snprintf(path, sizeof(path), "U:\\%s\\GAME.XSV", d);
    return find_in(path, plyr) ? 0 : -1;
}

/* Files ---------------------------------------------------------------- */

int gdl_store_claims(const char *xbox_path)
{
    char c;

    if (!active || !xbox_path || !xbox_path[0] || xbox_path[1] != ':')
        return 0;
    c = (char)toupper((unsigned char)xbox_path[0]);
    return c == 'T' || c == 'U';
}

GdlMemFile *gdl_store_open(const char *xbox_path, int write, unsigned disposition, unsigned *err)
{
    char path[PATH_LEN];
    GdlMemFile *e;
    int exists;

    *err = ERROR_SUCCESS;
    if (norm(xbox_path, path) != 0 || strlen(path) <= 2) {
        *err = ERROR_PATH_NOT_FOUND;
        return NULL;
    }
    e = find(path);
    if (e && e->dir) {
        *err = ERROR_ACCESS_DENIED;
        return NULL;
    }
    exists = e != NULL;
    switch (disposition) {
    case CREATE_NEW:
        if (exists) {
            *err = ERROR_FILE_EXISTS;
            return NULL;
        }
        break;
    case CREATE_ALWAYS:
        if (exists)
            *err = ERROR_ALREADY_EXISTS;
        break;
    case OPEN_EXISTING:
    case TRUNCATE_EXISTING:
        if (!exists) {
            *err = ERROR_FILE_NOT_FOUND;
            return NULL;
        }
        break;
    case OPEN_ALWAYS:
        if (exists)
            *err = ERROR_ALREADY_EXISTS;
        break;
    default:
        *err = ERROR_INVALID_PARAMETER;
        return NULL;
    }
    if (!exists) {
        if (!write && disposition != CREATE_NEW && disposition != CREATE_ALWAYS && disposition != OPEN_ALWAYS) {
            *err = ERROR_FILE_NOT_FOUND;
            return NULL;
        }
        if (!parent_ok(path)) {
            *err = ERROR_PATH_NOT_FOUND;
            return NULL;
        }
        if (!(e = add(path, 0))) {
            *err = ERROR_NOT_ENOUGH_MEMORY;
            return NULL;
        }
    }
    if (disposition == CREATE_ALWAYS || disposition == TRUNCATE_EXISTING || (!exists && disposition == CREATE_NEW)) {
        free(e->data);
        e->data = NULL;
        e->size = 0;
    }
    return e;
}

uint64_t gdl_store_size(GdlMemFile *f)
{
    return f && f->used ? f->size : 0;
}

size_t gdl_store_read(GdlMemFile *f, uint64_t pos, void *buf, size_t n)
{
    if (!f || !f->used || pos >= f->size)
        return 0;
    if (n > f->size - pos)
        n = (size_t)(f->size - pos);
    memcpy(buf, f->data + pos, n);
    return n;
}

size_t gdl_store_write(GdlMemFile *f, uint64_t pos, const void *buf, size_t n)
{
    uint64_t end = pos + n;

    if (!f || !f->used || end > FILE_MAX)
        return 0;
    if (end > f->size) {
        unsigned char *nd = (unsigned char *)realloc(f->data, (size_t)end);
        if (!nd)
            return 0;
        memset(nd + f->size, 0, (size_t)(end - f->size));
        f->data = nd;
        f->size = (uint32_t)end;
    }
    memcpy(f->data + pos, buf, n);
    return n;
}

/* This console's disk has a save in slot s. */
static int disk_slot_taken(int s)
{
    char d[13], xbox[64];
    GdlPath p;

    slot_dir(s, d);
    snprintf(xbox, sizeof(xbox), "U:\\%s", d);
    return gdl_xapi_resolve(xbox, &p) != 0 || p.kind != GDL_PATH_HOST || gdl_host_is_dir(p.host_path);
}

static void persist(GdlMemFile *f)
{
    char dir[PATH_LEN], meta_path[PATH_LEN];
    const char *name;
    GdlMemFile *meta;
    int s;

    if (strcmp(f->path, "T:\\GAMEOPTIONS.OPT") == 0) {
        /* The options are the host's; a joiner's stay in the session. */
        if (my_seat == 0 && gdl_save_put_real_file("T:\\GameOptions.opt", f->data, f->size) != 0)
            fprintf(stderr, "gdl: store: the options weren't saved\n");
        return;
    }
    if (strncmp(f->path, "U:\\", 3) != 0)
        return;
    snprintf(dir, sizeof(dir), "%s", f->path + 3);
    if (!(name = strchr(dir, '\\')) || strcmp(name, "\\GAME.XSV") != 0)
        return;
    dir[name - dir] = 0;
    s = slot_of_dir(dir);
    if (s < 0 || f->ns != (int)my_seat)
        return; /* another player's character: its console saves its own */
    if (f->size != XSV_SIZE) {
        fprintf(stderr, "gdl: store: slot %d's save is %u bytes; not saved\n", s, (unsigned)f->size);
        return;
    }
    if (!(owned_mask >> s & 1)) {
        /* A slot that came empty: this console's disk slot must still be. */
        if (disk_slot_taken(s)) {
            fprintf(stderr, "gdl: store: save slot %d on this console holds a save the session didn't bring; "
                            "kept for this session only\n", s);
            return;
        }
        owned_mask |= (uint8_t)(1u << s);
    }
    snprintf(meta_path, sizeof(meta_path), "U:\\%s\\SAVEMETA.XBX", dir);
    meta = find_in(meta_path, f->ns);
    if (gdl_save_put_real(s, meta ? meta->data : NULL, meta ? meta->size : 0, f->data, f->size) != 0)
        fprintf(stderr, "gdl: store: save slot %d not saved\n", s);
    else
        printf("gdl: store: save slot %d saved to this console's disk\n", s);
}

/* This seat's slot that f is the save of, or -1. */
static int own_xsv_slot(const GdlMemFile *f)
{
    char dir[PATH_LEN];
    const char *name;

    if (strncmp(f->path, "U:\\", 3) != 0 || f->ns != (int)my_seat || f->size != XSV_SIZE)
        return -1;
    snprintf(dir, sizeof(dir), "%s", f->path + 3);
    if (!(name = strchr(dir, '\\')) || strcmp(name, "\\GAME.XSV") != 0)
        return -1;
    dir[name - dir] = 0;
    return slot_of_dir(dir);
}

void gdl_store_close(GdlMemFile *f, int wrote)
{
    int s;

    if (!f || !f->used || !wrote)
        return;
    if (!resume_replay)
        persist(f);
    else if ((s = own_xsv_slot(f)) >= 0)
        resume_see((unsigned)s, f->data + 20);
}

/* Save folders ---------------------------------------------------------- */

static int folder(char drive, const char *dir, char out[PATH_LEN])
{
    char x[PATH_LEN];
    snprintf(x, sizeof(x), "%c:\\%s", drive, dir);
    return norm(x, out) == 0 && strchr(out + 3, '\\') == NULL ? 0 : -1;
}

int gdl_store_save_exists(char drive, const char *dir)
{
    char p[PATH_LEN];
    GdlMemFile *e;
    return folder(drive, dir, p) == 0 && (e = find(p)) != NULL && e->dir;
}

int gdl_store_save_create(char drive, const char *dir, const uint16_t *name)
{
    char p[PATH_LEN], meta[PATH_LEN];
    unsigned char text[2 + 2 * (MAX_GAMENAME + 8)];
    size_t k = 0;
    static const char key[] = "Name=";

    if (folder(drive, dir, p) != 0)
        return -1;
    if (find(p))
        return 0;
    if (!add(p, 1))
        return -1;
    /* SaveMeta.xbx as save.c writes it on the disk. */
    text[k++] = 0xFF;
    text[k++] = 0xFE;
    for (int i = 0; key[i]; i++) {
        text[k++] = (unsigned char)key[i];
        text[k++] = 0;
    }
    for (int i = 0; name && name[i] && i < MAX_GAMENAME - 1; i++) {
        text[k++] = (unsigned char)name[i];
        text[k++] = (unsigned char)(name[i] >> 8);
    }
    text[k++] = '\r';
    text[k++] = 0;
    text[k++] = '\n';
    text[k++] = 0;
    snprintf(meta, sizeof(meta), "%s\\SAVEMETA.XBX", p);
    return put_file(meta, text, k);
}

int gdl_store_save_delete(char drive, const char *dir)
{
    char p[PATH_LEN];
    size_t n;
    GdlMemFile *d;

    /* Only in the session: a delete never reaches the disk. */
    if (folder(drive, dir, p) != 0 || !(d = find(p)) || !d->dir)
        return -1;
    n = strlen(p);
    for (int i = 0; i < ENTS; i++)
        if (ents[i].used && ents[i].ns == d->ns && strncmp(ents[i].path, p, n) == 0 && ents[i].path[n] == '\\')
            drop(&ents[i]);
    drop(d);
    return 0;
}

void gdl_store_save_list(char drive, void (*fn)(const char *dir, void *ctx), void *ctx)
{
    const char *names[ENTS];
    int n = 0;
    char root[3] = {(char)toupper((unsigned char)drive), ':', 0};
    int ns = ns_of(root);

    for (int i = 0; i < ENTS; i++)
        if (ents[i].used && ents[i].dir && ents[i].ns == ns && strncmp(ents[i].path, root, 2) == 0 &&
            ents[i].path[2] == '\\' &&
            !strchr(ents[i].path + 3, '\\'))
            names[n++] = ents[i].path + 3;
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcmp(names[j], names[j - 1]) < 0; j--) {
            const char *t = names[j];
            names[j] = names[j - 1];
            names[j - 1] = t;
        }
    for (int i = 0; i < n; i++)
        fn(names[i], ctx);
}

static int file_in(const char *xbox_path, int plyr, unsigned char *buf, size_t max)
{
    char p[PATH_LEN];
    GdlMemFile *e;

    if (norm(xbox_path, p) != 0 || !(e = plyr < 0 ? find(p) : find_in(p, p[0] == 'U' ? plyr : 0)) || e->dir)
        return -1;
    if (max > e->size)
        max = e->size;
    if (max)
        memcpy(buf, e->data, max);
    return (int)max;
}

int gdl_store_file(const char *xbox_path, unsigned char *buf, size_t max)
{
    return file_in(xbox_path, -1, buf, max);
}

int gdl_store_file_of(int plyr, const char *xbox_path, unsigned char *buf, size_t max)
{
    return plyr >= 0 && plyr < GDL_STORE_SEATS ? file_in(xbox_path, plyr, buf, max) : -1;
}
