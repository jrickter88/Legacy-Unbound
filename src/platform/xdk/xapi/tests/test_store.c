/* store: a netplay session's saves in memory (savestore.c). Every player
 * has its own eight slots, its console's characters at the slot numbers
 * they have on its disk. Every console loads the set and the game finds,
 * loads and saves through it as from the disk, in the U:\ of the player it
 * is handling (gdl_store_view); only a save in this console's own player's
 * U:\ reaches its disk, into the same slot, and never over a save the
 * session didn't bring; a delete stays in the session; a set that isn't
 * whole, that gives this console a character it didn't bring, or that
 * leaves out one it did, is refused. */
#include "xdk/xapi.h"

#include "../savestore.h"

#include <stddef.h>

#include "check.h"
#include "testfs.h"

static void sign(const void *data, ULONG n, XCALCSIG_SIGNATURE *sig)
{
    HANDLE h = XCalculateSignatureBegin(0);
    XCalculateSignatureUpdate(h, data, n);
    XCalculateSignatureEnd(h, sig);
}

/* What _XBOX_SaveGauntletPlayer does for one slot. */
static void game_save(int slot, const unsigned char *data)
{
    WCHAR name[2] = {(WCHAR)('0' + slot), 0};
    char path[MAX_PATH], file[MAX_PATH];
    static const WCHAR meta[] = {0xFEFF, 'N', 'a', 'm', 'e', '=', 'X', '\r', '\n', 0};
    XCALCSIG_SIGNATURE sig;
    DWORD put;
    HANDLE h;

    XDeleteSaveGame("U:\\", name);
    CHECK_EQ(XCreateSaveGame("U:\\", name, CREATE_NEW, 0, path, MAX_PATH), ERROR_SUCCESS);
    sign(data, GDL_CHAR_SIZE, &sig);
    snprintf(file, sizeof(file), "%sSaveMeta.xbx", path);
    h = CreateFileA(file, GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_ALWAYS, 0x10000080, NULL);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(h, meta, (DWORD)lstrlenW(meta) * 2, &put, NULL));
    CloseHandle(h);
    snprintf(file, sizeof(file), "%sGame.xsv", path);
    h = CreateFileA(file, GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_ALWAYS, 0x10000080, NULL);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(h, &sig, 20, &put, NULL) && put == 20);
    CHECK(WriteFile(h, data, GDL_CHAR_SIZE, &put, NULL) && put == GDL_CHAR_SIZE);
    CloseHandle(h);
}

/* What _XBOX_LoadSaveGameList and _XBOX_LoadGauntletPlayer do: the slots
 * found (a mask), and slot's body if it is there and signed. */
static int game_list(void)
{
    XGAME_FIND_DATA fd;
    HANDLE find = XFindFirstSaveGame("U:\\", &fd);
    int mask = 0;

    if (find == INVALID_HANDLE_VALUE)
        return 0;
    do {
        size_t n = strlen(fd.szSaveGameDirectory);
        int slot = (fd.szSaveGameDirectory[n - 2] - '0') - 0; /* "...0030\" */
        if (fd.szSaveGameDirectory[n - 3] == '3' && slot >= 0 && slot < 8)
            mask |= 1 << slot;
    } while (XFindNextSaveGame(find, &fd));
    XFindClose(find);
    return mask;
}

static int game_load(int slot, unsigned char *data)
{
    char file[64];
    XCALCSIG_SIGNATURE stored, sig;
    DWORD got;
    HANDLE h;
    int ok = 0;

    snprintf(file, sizeof(file), "U:\\0000000000%X\\Game.xsv", slot + '0');
    h = CreateFileA(file, GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_EXISTING, 0x10000080, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    if (ReadFile(h, &stored, 20, &got, NULL) && ReadFile(h, data, GDL_CHAR_SIZE, &got, NULL) &&
        got == GDL_CHAR_SIZE) {
        sign(data, GDL_CHAR_SIZE, &sig);
        ok = memcmp(&sig, &stored, 20) == 0;
    }
    CloseHandle(h);
    return ok;
}

/* A real slot's Game.xsv body from a console's disk (its user folder
 * under the test root), read as a file. */
static int disk_body(const char *user, int slot, unsigned char *data)
{
    char path[GDL_PATH_MAX];
    unsigned char xsv[20 + GDL_CHAR_SIZE];
    FILE *f;
    size_t got;

    snprintf(path, sizeof(path), "%s/%s/U/0000000000%X/Game.xsv", test_root, user, slot + '0');
    if (!(f = fopen(path, "rb")))
        return 0;
    got = fread(xsv, 1, sizeof(xsv), f);
    fclose(f);
    if (got != sizeof(xsv))
        return 0;
    memcpy(data, xsv + 20, GDL_CHAR_SIZE);
    return 1;
}

/* A save put on a console's disk behind the session's back. */
static void disk_put(const char *user, int slot, const unsigned char *data)
{
    char path[GDL_PATH_MAX];
    XCALCSIG_SIGNATURE sig;
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s/U/0000000000%X", test_root, user, slot + '0');
    CHECK_EQ(gdl_host_mkdirs(path), 0);
    snprintf(path, sizeof(path), "%s/%s/U/0000000000%X/Game.xsv", test_root, user, slot + '0');
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f)
        return;
    sign(data, GDL_CHAR_SIZE, &sig);
    fwrite(&sig, 1, 20, f);
    fwrite(data, 1, GDL_CHAR_SIZE, f);
    fclose(f);
}

static void use_disk(const char *user)
{
    char p[GDL_PATH_MAX];
    void gdl_xapi_user_dir_reset(void);

    snprintf(p, sizeof(p), "%s/%s", test_root, user);
    test_setenv("GDL_USER_DIR", p);
    gdl_xapi_user_dir_reset();
}

static void character(unsigned char *s, const char *name, int gold)
{
    memset(s, 0, GDL_CHAR_SIZE);
    memcpy(s, name, strlen(name));
    s[0x350 + 0x30] = (unsigned char)gold; /* class 0's gold */
    s[0x350 + 0x31] = (unsigned char)(gold >> 8);
}

static int gold(const unsigned char *s)
{
    return s[0x350 + 0x30] | s[0x350 + 0x31] << 8;
}

/* Record i of a set: its seat and slot. */
static int rec_seat(const unsigned char *set, int i)
{
    return set[GDL_STORE_HEAD + (size_t)i * GDL_CHAR_RECORD + 6];
}

static int rec_slot(const unsigned char *set, int i)
{
    return set[GDL_STORE_HEAD + (size_t)i * GDL_CHAR_RECORD + 7];
}

/* Rewrites record i of a set with another body, seat or slot. */
static void rec_redo(unsigned char *set, int i, int gold_xor, int seat, int slot)
{
    static unsigned char body[GDL_CHAR_SIZE];
    unsigned char *rec = set + GDL_STORE_HEAD + (size_t)i * GDL_CHAR_RECORD;
    unsigned s, t;

    CHECK_EQ(gdl_char_unpack(rec, GDL_CHAR_RECORD, body, &s, &t), 0);
    body[0x350 + 0x30] ^= (unsigned char)gold_xor;
    gdl_char_pack(rec, body, seat < 0 ? s : (unsigned)seat, slot < 0 ? t : (unsigned)slot);
}

/* The write barrier (file.c gdl_xapi_write_barrier) sees the default
 * viewer: a frame it sends back starts as the first run did. */
static int barriers, barrier_viewer = 99;

static void barrier_hook(void)
{
    barriers++;
    barrier_viewer = gdl_store_viewer();
}

int main(void)
{
    static unsigned char a[GDL_CHAR_SIZE], b[GDL_CHAR_SIZE], c[GDL_CHAR_SIZE], d[GDL_CHAR_SIZE];
    static unsigned char back[GDL_CHAR_SIZE];
    static unsigned char own[GDL_CHAR_SLOTS * GDL_CHAR_RECORD], set[GDL_STORE_MAX], bad[GDL_STORE_MAX];
    static unsigned char jown[GDL_CHAR_SLOTS * GDL_CHAR_RECORD], two[GDL_STORE_MAX];
    const unsigned char *recs[4] = {0};
    int nrecs[4] = {0};
    unsigned char prefs[GDL_PREFS_SIZE];
    size_t len;
    int n;

    test_make_root("xapi-store");
    use_disk("user");

    /* The host's own disk: characters in slots 0 and 2, and its options. */
    character(a, "ALICE", 100);
    character(b, "BOB", 200);
    b[0x350 + 0x0] = 50; /* 50 potions: the set holds 9 */
    game_save(0, a);
    game_save(2, b);
    {
        HANDLE h = CreateFileA("T:\\GameOptions.opt", GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_ALWAYS, 0, NULL);
        int opts[8] = {128, 128, 1, 0, 0, 7, 0, 0}; /* difficulty 7: the set holds 2 */
        DWORD put;
        WriteFile(h, opts, sizeof(opts), &put, NULL);
        CloseHandle(h);
    }
    CHECK_EQ(gdl_store_active(), 0);
    /* Outside a session the character select's lists are the game's. */
    {
        static const char name[] = "ALICE";
        CHECK(gdl_store_list_name(1, 0, name) == name);
        CHECK_EQ(gdl_store_slot_level(1, 0, 7), 7);
        CHECK(gdl_store_slot_ok(3, 7));
        gdl_store_view(2);
        CHECK_EQ(gdl_store_viewer(), -1);
    }

    /* The host alone: its characters in its own slots, as on its disk. */
    n = gdl_store_mine(0, own);
    CHECK_EQ(n, 2);
    CHECK(gdl_store_own_prefs(prefs));
    recs[0] = own;
    nrecs[0] = n;
    len = gdl_store_assign(set, prefs, 1, recs, nrecs);
    CHECK_EQ(len, GDL_STORE_HEAD + 2 * GDL_CHAR_RECORD);
    CHECK_EQ(set[4] | set[5] << 8, 2);
    CHECK_EQ(set[6], 2);
    CHECK_EQ(rec_seat(set, 0), 0);
    CHECK_EQ(rec_slot(set, 0), 0);
    CHECK_EQ(rec_seat(set, 1), 0);
    CHECK_EQ(rec_slot(set, 1), 2);

    /* Damaged or foreign sets are refused before anything changes. */
    memcpy(bad, set, len);
    CHECK_EQ(gdl_store_load(bad, len - 1, 0), -1);
    bad[GDL_STORE_HEAD + 100] ^= 1;
    CHECK_EQ(gdl_store_load(bad, len, 0), -1);
    memcpy(bad, set, len);
    bad[4] = 1; /* version 1: a peer from before every player had eight */
    CHECK_EQ(gdl_store_load(bad, len, 0), -1);
    memcpy(bad, set, len);
    bad[9] = 1; /* not zero */
    CHECK_EQ(gdl_store_load(bad, len, 0), -1);
    memcpy(bad, set, len);
    memcpy(bad + GDL_STORE_HEAD, set + GDL_STORE_HEAD + GDL_CHAR_RECORD, GDL_CHAR_RECORD);
    memcpy(bad + GDL_STORE_HEAD + GDL_CHAR_RECORD, set + GDL_STORE_HEAD, GDL_CHAR_RECORD);
    CHECK_EQ(gdl_store_load(bad, len, 0), -1); /* out of order */
    memcpy(bad, set, len);
    rec_redo(bad, 1, 0, -1, 0);
    CHECK_EQ(gdl_store_load(bad, len, 0), -1); /* slot 0 twice */
    memcpy(bad, set, len);
    rec_redo(bad, 1, 0, -1, 4);
    CHECK_EQ(gdl_store_load(bad, len, 0), -1); /* Bob moved to our slot 4 */
    /* The host's own Bob left out: its slot 2 would look empty, and a new
     * character saved there would go over Bob on the disk. */
    memcpy(bad, set, len);
    bad[6] = 1;
    CHECK_EQ(gdl_store_load(bad, len - GDL_CHAR_RECORD, 0), -1);
    /* A joiner given a character it didn't bring, to save as its own. */
    memcpy(bad, set, len);
    rec_redo(bad, 1, 0, 1, -1);
    CHECK_EQ(gdl_store_load(bad, len, 1), -1);
    CHECK_EQ(gdl_store_active(), 0);

    /* The host plays from the set. */
    CHECK_EQ(gdl_store_load(set, len, 0), 0);
    CHECK(gdl_store_active());
    CHECK_EQ(gdl_store_viewer(), -1);
    CHECK_EQ(game_list(), 1 << 0 | 1 << 2);
    CHECK(game_load(0, back));
    CHECK(memcmp(back, a, GDL_CHAR_SIZE) == 0);
    CHECK(game_load(2, back));
    CHECK_EQ(back[0x350], 9);
    CHECK(!game_load(1, back));
    {
        int opts[8];
        DWORD got;
        HANDLE h = CreateFileA("T:\\GameOptions.opt", GENERIC_READ | GENERIC_WRITE, 3, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(h != INVALID_HANDLE_VALUE);
        CHECK(ReadFile(h, opts, sizeof(opts), &got, NULL) && got == sizeof(opts));
        CloseHandle(h);
        CHECK_EQ(opts[5], 2);
    }
    /* Paths that leave the drive go nowhere. */
    CHECK(CreateFileA("U:\\..\\x", GENERIC_READ, 3, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE);

    /* Its saves go to its disk, into the same slot: 2 over its own, a new
     * one in 5. */
    character(b, "BOB", 900);
    game_save(2, b);
    CHECK(disk_body("user", 2, back));
    CHECK_EQ(gold(back), 900);
    character(c, "CARL", 5);
    game_save(5, c);
    CHECK(disk_body("user", 5, back));
    CHECK(memcmp(back, c, GDL_CHAR_SIZE) == 0);
    CHECK(game_load(5, back));
    /* A save that appeared on the disk after the session began isn't
     * saved over: the new character stays in the session. */
    character(d, "DORA", 7);
    disk_put("user", 6, d);
    game_save(6, c);
    CHECK(game_load(6, back));
    CHECK(memcmp(back, c, GDL_CHAR_SIZE) == 0);
    CHECK(disk_body("user", 6, back));
    CHECK(memcmp(back, d, GDL_CHAR_SIZE) == 0);
    /* A delete stays in the session. */
    {
        WCHAR zero[2] = {'0', 0};
        CHECK_EQ(XDeleteSaveGame("U:\\", zero), ERROR_SUCCESS);
        CHECK(!game_load(0, back));
        CHECK(disk_body("user", 0, back));
    }

    /* Player 2's U:\ is its own: empty here (it brought nothing), saved in
     * the session only (it isn't this console's player), and player 1's
     * is as it was. */
    gdl_store_view(1);
    CHECK_EQ(gdl_store_viewer(), 1);
    CHECK_EQ(game_list(), 0);
    CHECK(!game_load(2, back));
    CHECK_EQ(gdl_store_slot_level(1, 2, 0), -1);
    CHECK_EQ(gdl_store_slot_level(0, 2, -1), 0);
    {
        extern void (*gdl_file_write_barrier_hook)(void);
        gdl_file_write_barrier_hook = barrier_hook;
        game_save(3, a);
        gdl_file_write_barrier_hook = NULL;
        CHECK(barriers > 0);
        CHECK_EQ(barrier_viewer, -1);
        CHECK_EQ(gdl_store_viewer(), 1);
    }
    CHECK_EQ(game_list(), 1 << 3);
    CHECK_EQ(gdl_store_slot_level(1, 3, -1), 0);
    gdl_store_view(-1);
    CHECK_EQ(game_list(), 1 << 2 | 1 << 5 | 1 << 6);
    CHECK(!disk_body("user", 3, back));
    /* Each player's list names, kept apart. */
    {
        const char *n0 = gdl_store_list_name(0, 2, "BOB\0\0\0\0\0");
        const char *n1 = gdl_store_list_name(1, 2, "Empty\0\0\0");
        CHECK(strcmp(n0, "BOB") == 0);
        CHECK(strcmp(n1, "Empty") == 0);
        CHECK(strcmp(gdl_store_list_name(1, 3, "12345678"), "12345678") == 0);
    }
    CHECK(gdl_store_slot_ok(1, 0));
    CHECK(gdl_store_slot_ok(3, 7));
    CHECK(!gdl_store_slot_ok(1, 8));
    CHECK(!gdl_store_slot_ok(4, 0));
    CHECK(!gdl_store_slot_ok(0, -1));

    /* A joiner with no saves: the same set, nothing of its own; its first
     * character goes to its own slot 0 on its own disk, and the host's
     * characters stay the host's. */
    use_disk("joiner");
    memcpy(bad, set, len);
    CHECK_EQ(gdl_store_load(bad, len, 1), 0);
    CHECK_EQ(game_list(), 1 << 0 | 1 << 2);
    CHECK(game_load(0, back));
    CHECK(memcmp(back, a, GDL_CHAR_SIZE) == 0);
    gdl_store_view(0);
    game_save(2, c); /* the host's player saving: not on this disk */
    gdl_store_view(1);
    CHECK_EQ(game_list(), 0);
    character(d, "JOE", 300);
    game_save(0, d);
    gdl_store_view(-1);
    CHECK(disk_body("joiner", 0, back));
    CHECK(memcmp(back, d, GDL_CHAR_SIZE) == 0);
    CHECK(!disk_body("joiner", 2, back));
    {
        char jp[GDL_PATH_MAX];
        snprintf(jp, sizeof(jp), "%s/joiner/T", test_root);
        CHECK(!gdl_host_is_dir(jp));
    }
    CHECK(disk_body("user", 0, back));
    CHECK(memcmp(back, a, GDL_CHAR_SIZE) == 0);

    /* Two players: each brings its own characters, each at its own slot
     * numbers, both with a slot 0. */
    {
        int jn, hn;
        unsigned char *r;

        use_disk("user");
        hn = gdl_store_mine(0, own);
        CHECK_EQ(hn, 4); /* slots 0, 2, 5 and 6 (Dora) */
        use_disk("joiner");
        jn = gdl_store_mine(1, jown);
        CHECK_EQ(jn, 1);
        CHECK_EQ(jown[6], 1);
        CHECK_EQ(jown[7], 0);
        recs[0] = own;
        nrecs[0] = hn;
        recs[1] = jown;
        nrecs[1] = jn;
        /* A record of the host's claiming the joiner's seat is left out. */
        r = own + 3 * (size_t)GDL_CHAR_RECORD;
        r[6] = 1;
        len = gdl_store_assign(two, prefs, 3, recs, nrecs);
        r[6] = 0;
        CHECK_EQ(two[6], 3 + 1);
        CHECK_EQ(len, GDL_STORE_HEAD + 4 * (size_t)GDL_CHAR_RECORD);
        for (int i = 0; i < 3; i++)
            CHECK_EQ(rec_seat(two, i), 0);
        CHECK_EQ(rec_seat(two, 3), 1);
        CHECK_EQ(rec_slot(two, 3), 0);
        len = gdl_store_assign(two, prefs, 3, recs, nrecs);
        CHECK_EQ(two[6], 4 + 1);
        /* The joiner loads it. */
        CHECK_EQ(gdl_store_load(two, len, 1), 0);
        CHECK_EQ(game_list(), 1 << 0 | 1 << 2 | 1 << 5 | 1 << 6);
        gdl_store_view(1);
        CHECK_EQ(game_list(), 1 << 0);
        CHECK(game_load(0, back));
        CHECK(memcmp(back, d, GDL_CHAR_SIZE) == 0);
        /* Both players save a slot 1: each in its own. */
        character(c, "JOEY", 11);
        game_save(1, c);
        gdl_store_view(0);
        character(b, "HOSTY", 22);
        game_save(1, b);
        CHECK(game_load(1, back));
        CHECK_EQ(gold(back), 22);
        gdl_store_view(1);
        CHECK(game_load(1, back));
        CHECK_EQ(gold(back), 11);
        gdl_store_view(-1);
        CHECK(disk_body("joiner", 1, back));
        CHECK_EQ(gold(back), 11);
        CHECK(!disk_body("user", 1, back));
        /* A host that changed the joiner's character on the way. */
        memcpy(bad, two, len);
        rec_redo(bad, 4, 1, -1, -1);
        CHECK_EQ(gdl_store_load(bad, len, 1), -1);
        /* Or left it out (its slot 0 would look empty). */
        memcpy(bad, two, len);
        bad[6] = 4;
        CHECK_EQ(gdl_store_load(bad, len - GDL_CHAR_RECORD, 1), -1);
        /* Or moved it. */
        memcpy(bad, two, len);
        rec_redo(bad, 4, 0, -1, 3);
        CHECK_EQ(gdl_store_load(bad, len, 1), -1);
        /* The set is the right size for four players with eight each. */
        CHECK(GDL_STORE_MAX >= GDL_STORE_HEAD + 32 * (size_t)GDL_CHAR_RECORD);
    }

    /* Four players with all eight slots full each: 32 records. Each
     * player's U:\ holds its own eight (here read from one folder as each
     * seat in turn, with the gold telling them apart), every console loads
     * the same set, and a save of player 4's lands in its slot 7 only. */
    {
        static unsigned char full[4][GDL_CHAR_SLOTS * GDL_CHAR_RECORD], four[GDL_STORE_MAX];
        static unsigned char four_bad[GDL_STORE_MAX];

        use_disk("full");
        for (int s = 0; s < GDL_CHAR_SLOTS; s++) {
            character(c, "FULL", 1000 + s);
            disk_put("full", s, c); /* the store is up: straight to the disk */
        }
        for (int seat = 0; seat < 4; seat++) {
            CHECK_EQ(gdl_store_mine((unsigned)seat, full[seat]), 8);
            recs[seat] = full[seat];
            nrecs[seat] = 8;
        }
        len = gdl_store_assign(four, prefs, 0xF, recs, nrecs);
        CHECK_EQ(four[6], 32);
        CHECK_EQ(len, GDL_STORE_HEAD + 32 * (size_t)GDL_CHAR_RECORD);
        CHECK(len <= GDL_STORE_MAX);
        for (int i = 0; i < 32; i++) {
            CHECK_EQ(rec_seat(four, i), i / 8);
            CHECK_EQ(rec_slot(four, i), i % 8);
        }
        /* Player 4's console (it read its characters last). */
        CHECK_EQ(gdl_store_load(four, len, 3), 0);
        for (int seat = 0; seat < 4; seat++) {
            gdl_store_view(seat);
            CHECK_EQ(game_list(), 0xFF);
            CHECK(game_load(5, back));
            CHECK_EQ(gold(back), 1005);
        }
        /* Player 1's console with a set where player 4 has one fewer: its
         * own eight check out, so it plays (it doesn't know player 4's
         * disk); player 4's own console would refuse it. */
        memcpy(four_bad, four, len);
        four_bad[6] = 31;
        CHECK_EQ(gdl_store_mine(3, full[3]), 8);
        CHECK_EQ(gdl_store_load(four_bad, len - GDL_CHAR_RECORD, 3), -1);
        CHECK_EQ(gdl_store_mine(0, full[0]), 8);
        CHECK_EQ(gdl_store_load(four_bad, len - GDL_CHAR_RECORD, 0), 0);
        /* A 33rd record is refused. */
        memcpy(four_bad, four, len);
        four_bad[6] = 33;
        CHECK_EQ(gdl_store_load(four_bad, len, 0), -1);
        /* Player 4 saves over its slot 7. */
        CHECK_EQ(gdl_store_mine(3, full[3]), 8);
        CHECK_EQ(gdl_store_load(four, len, 3), 0);
        gdl_store_view(3);
        character(c, "FOURTH", 4444);
        game_save(7, c);
        gdl_store_view(2);
        CHECK(game_load(7, back));
        CHECK_EQ(gold(back), 1007);
        gdl_store_view(-1);
        CHECK(disk_body("full", 7, back));
        CHECK_EQ(gold(back), 4444);

        /* Joining mid-game: a three-player session's set, then player 4
         * arrives with its eight. Its own console takes the set as it was
         * at the start and its own characters on top; a record changed on
         * the way is refused there. Player 1's console takes them too. */
        {
            static unsigned char three[GDL_STORE_MAX], four_mine[GDL_CHAR_SLOTS * GDL_CHAR_RECORD];
            size_t len3;
            /* Each seat's disk as it is now (player 4 saved over slot 7). */
            for (int seat = 0; seat < 3; seat++)
                CHECK_EQ(gdl_store_mine((unsigned)seat, full[seat]), 8);
            nrecs[3] = 0;
            len3 = gdl_store_assign(three, prefs, 0x7, recs, nrecs);
            CHECK_EQ(three[6], 24);
            CHECK_EQ(gdl_store_mine(3, four_mine), 8);
            CHECK_EQ(gdl_store_load_late(three, len3, 3), 0);
            gdl_store_view(3);
            CHECK_EQ(game_list(), 0);
            four_mine[GDL_CHAR_RECORD + 40] ^= 1;
            CHECK_EQ(gdl_store_seat_set(3, four_mine, 8), -1);
            four_mine[GDL_CHAR_RECORD + 40] ^= 1;
            CHECK_EQ(gdl_store_seat_set(3, four_mine, 8), 0);
            CHECK_EQ(game_list(), 0xFF);
            CHECK(game_load(2, back));
            CHECK_EQ(gold(back), 1002);
            gdl_store_view(0);
            CHECK_EQ(game_list(), 0xFF);
            gdl_store_view(-1);
            /* Player 1's console. */
            CHECK_EQ(gdl_store_mine(0, full[0]), 8);
            CHECK_EQ(gdl_store_load(three, len3, 0), 0);
            gdl_store_view(3);
            CHECK_EQ(game_list(), 0);
            CHECK_EQ(gdl_store_seat_set(3, four_mine, 8), 0);
            CHECK_EQ(game_list(), 0xFF);
            CHECK_EQ(gdl_store_seat_set(0, four_mine, 8), -1); /* not seat 0's records */
            gdl_store_view(-1);

            /* Returning player 4: replay the original match, not the
             * current contents of a slot. Replayed saves stay in memory.
             * After activation an unchanged disk slot may be written, but
             * an occupied slot with unrelated data may not. */
            CHECK_EQ(gdl_store_load_resume(four, len, 3), 0);
            gdl_store_view(3);
            CHECK(game_load(7, back));
            CHECK_EQ(gold(back), 1007);
            character(c, "REPLAY", 7007);
            game_save(7, c);
            game_save(6, c);
            CHECK(game_load(7, back));
            CHECK_EQ(gold(back), 7007);
            CHECK(disk_body("full", 7, back));
            CHECK_EQ(gold(back), 4444);
            CHECK(disk_body("full", 6, back));
            CHECK_EQ(gold(back), 1006);
            gdl_store_resume_live();
            character(c, "LIVE", 6006);
            game_save(6, c);
            game_save(7, c);
            CHECK(disk_body("full", 6, back));
            CHECK_EQ(gold(back), 6006);
            CHECK(disk_body("full", 7, back));
            CHECK_EQ(gold(back), 4444);
            CHECK_EQ(gdl_store_seat_restore(3, full[3], 8), -1);
            /* The same protection when the returning player originally
             * joined late: their original records are in the suffix. */
            CHECK_EQ(gdl_store_load_resume(three, len3, 3), 0);
            CHECK_EQ(gdl_store_seat_restore(3, full[3], 8), 0);
            gdl_store_view(3);
            CHECK(game_load(7, back));
            CHECK_EQ(gold(back), 1007);
            gdl_store_view(-1);

            /* Player 4's own last real write before its drop (4444, on
             * disk) is among the saves the replay goes through, followed by
             * a later version it never persisted: the slot is still this
             * console's, so its saves after the return reach the disk. */
            CHECK_EQ(gdl_store_load_resume(four, len, 3), 0);
            gdl_store_view(3);
            character(c, "FOURTH", 4444);
            game_save(7, c);
            character(c, "LATER", 7107);
            game_save(7, c);
            CHECK(disk_body("full", 7, back));
            CHECK_EQ(gold(back), 4444);
            gdl_store_resume_live();
            character(c, "LIVE", 7207);
            game_save(7, c);
            CHECK(disk_body("full", 7, back));
            CHECK_EQ(gold(back), 7207);
            /* Something else wrote the slot during the catch-up: a body the
             * session never had is kept, the session's save stays in memory. */
            CHECK_EQ(gdl_store_load_resume(four, len, 3), 0);
            character(c, "LIVE", 7207);
            game_save(7, c);
            character(c, "ELSE", 9999);
            disk_put("full", 7, c);
            gdl_store_resume_live();
            character(c, "AFTER", 7307);
            game_save(7, c);
            CHECK(disk_body("full", 7, back));
            CHECK_EQ(gold(back), 9999);
            gdl_store_view(-1);
        }
    }

    gdl_host_remove_tree(test_root);
    return check_result("xapi_store");
}
