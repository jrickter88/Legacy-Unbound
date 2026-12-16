/* src/report's unit tests (ctest report_core): names, redaction, what a
 * collection takes and leaves, packing (read back with a small inflater
 * here, and by Python's gzip and json in report_bundle_py), the
 * description's limits, the issue link, the proof of work and the QR
 * code. No network. argv[1]: a scratch folder; sample.lur is left there. */
#include "gdl_report.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <sys/utime.h>
#define mkdir_one(p) _mkdir(p)
#else
#include <utime.h>
#define mkdir_one(p) mkdir(p, 0777)
#endif

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                         \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

/* ---- a fixed-code inflater, enough for gdl_report_gzip's output ---- */

typedef struct In {
    const unsigned char *p;
    size_t n, pos;
    int bit;
    int bad;
} In;

static unsigned bit1(In *in)
{
    unsigned v;
    if (in->pos >= in->n) {
        in->bad = 1;
        return 0;
    }
    v = in->p[in->pos] >> in->bit & 1;
    if (++in->bit == 8) {
        in->bit = 0;
        in->pos++;
    }
    return v;
}

static unsigned bits(In *in, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        v |= bit1(in) << i;
    return v;
}

static unsigned code(In *in, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        v = v << 1 | bit1(in);
    return v;
}

static int fixed_sym(In *in)
{
    unsigned v = code(in, 7);
    if (v <= 23)
        return 256 + (int)v;
    v = v << 1 | bit1(in);
    if (v >= 0x30 && v <= 0xBF)
        return (int)v - 0x30;
    if (v >= 0xC0 && v <= 0xC7)
        return 280 + (int)(v - 0xC0);
    v = v << 1 | bit1(in);
    return 144 + (int)(v - 0x190);
}

static const unsigned short lb[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const unsigned char le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const unsigned short db[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                      33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                      1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const unsigned char de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

/* Inflates one gzip member; the data, malloc'd, or NULL. */
static unsigned char *gunzip(const unsigned char *gz, size_t n, size_t *outn)
{
    In in = {gz, n, 10, 0, 0};
    unsigned char *out = (unsigned char *)malloc(16 << 20);
    size_t k = 0;
    uint32_t crc, isize;

    if (n < 18 || gz[0] != 0x1F || gz[1] != 0x8B || gz[2] != 8 || !out) {
        free(out);
        return NULL;
    }
    if (bits(&in, 1) != 1 || bits(&in, 2) != 1) {
        free(out);
        return NULL;
    }
    for (;;) {
        int s = fixed_sym(&in);
        if (in.bad || s > 285) {
            free(out);
            return NULL;
        }
        if (s < 256) {
            out[k++] = (unsigned char)s;
        } else if (s == 256) {
            break;
        } else {
            int len = lb[s - 257] + (int)bits(&in, le[s - 257]);
            int d = (int)code(&in, 5);
            int dist = db[d] + (int)bits(&in, de[d]);
            if ((size_t)dist > k) {
                free(out);
                return NULL;
            }
            for (int i = 0; i < len; i++, k++)
                out[k] = out[k - (size_t)dist];
        }
    }
    if (in.bit)
        in.pos++;
    if (in.pos + 8 != n) {
        free(out);
        return NULL;
    }
    crc = (uint32_t)gz[in.pos] | (uint32_t)gz[in.pos + 1] << 8 | (uint32_t)gz[in.pos + 2] << 16 |
          (uint32_t)gz[in.pos + 3] << 24;
    isize = (uint32_t)gz[in.pos + 4] | (uint32_t)gz[in.pos + 5] << 8 | (uint32_t)gz[in.pos + 6] << 16 |
            (uint32_t)gz[in.pos + 7] << 24;
    if (crc != gdl_report_crc32(out, k) || isize != (uint32_t)k) {
        free(out);
        return NULL;
    }
    *outn = k;
    return out;
}

static int round_trip(const unsigned char *data, size_t n)
{
    unsigned char *gz = NULL, *back;
    size_t gzn = 0, bn = 0;
    int ok;

    if (gdl_report_gzip(data, n, &gz, &gzn) != 0)
        return 0;
    back = gunzip(gz, gzn, &bn);
    ok = back && bn == n && (n == 0 || memcmp(back, data, n) == 0);
    free(gz);
    free(back);
    return ok;
}

static void test_gzip(void)
{
    static unsigned char buf[300000];
    uint32_t x = 12345;
    size_t i;

    CHECK(gdl_report_crc32((const unsigned char *)"123456789", 9) == 0xCBF43926u);
    CHECK(round_trip((const unsigned char *)"", 0));
    CHECK(round_trip((const unsigned char *)"a", 1));
    for (i = 0; i < sizeof buf; i++)
        buf[i] = (unsigned char)("gdl: frame 1234 the log repeats itself\n"[i % 39]);
    CHECK(round_trip(buf, sizeof buf));
    for (i = 0; i < sizeof buf; i++) {
        x = x * 1103515245u + 12345u;
        buf[i] = (unsigned char)(x >> 16);
    }
    CHECK(round_trip(buf, sizeof buf));
    memset(buf, 'z', sizeof buf);
    CHECK(round_trip(buf, sizeof buf));
}

static void test_names(void)
{
    CHECK(gdl_report_name_allowed("gdl.log"));
    CHECK(gdl_report_name_allowed("previous-run.log"));
    CHECK(gdl_report_name_allowed("gdl.ini"));
    CHECK(gdl_report_name_allowed("crash-20261128-210000.txt"));
    CHECK(gdl_report_name_allowed("crash-tick123456.txt"));
    CHECK(gdl_report_name_allowed("desync-4521-host.txt"));
    CHECK(gdl_report_name_allowed("desync-4521-join.txt"));
    CHECK(!gdl_report_name_allowed("desync-x-host.txt"));
    CHECK(!gdl_report_name_allowed("crash-2026.txt"));
    CHECK(!gdl_report_name_allowed("../gdl.ini"));
    CHECK(!gdl_report_name_allowed("user/gdl.ini"));
    CHECK(!gdl_report_name_allowed("savegame.sav"));
    CHECK(!gdl_report_name_allowed("hd-textures.gtp"));
    CHECK(!gdl_report_name_allowed("default.xbe"));
    CHECK(!gdl_report_name_allowed("update-token.txt"));
    CHECK(!gdl_report_name_allowed(""));
}

static int redacts_to(const char *in, const char *home, const char *user, const char *want)
{
    size_t n = 0;
    char *out = gdl_report_redact(in, strlen(in), home, user, &n);
    int ok = out && strcmp(out, want) == 0 && n == strlen(want);
    if (!ok)
        printf("  redact: got \"%s\"\n", out ? out : "(null)");
    free(out);
    return ok;
}

static void test_redact(void)
{
    const char *home = "C:\\Users\\username";

    CHECK(redacts_to("saves in C:\\Users\\username\\AppData\\Roaming\\gdl-port\\gdl\\", home, "username",
                     "saves in <home>\\AppData\\Roaming\\gdl-port\\gdl\\"));
#if defined(_WIN32) || defined(__APPLE__)
    /* Case doesn't matter in these systems' paths. */
    CHECK(redacts_to("C:/Users/username/x and c:\\users\\USERNAME\\y", home, "username", "<home>/x and <home>\\y"));
#else
    CHECK(redacts_to("C:/Users/username/x and c:\\users\\USERNAME\\y", home, "username",
                     "<home>/x and c:\\users\\USERNAME\\y"));
#endif
    CHECK(redacts_to("/c/Users/username/repos", home, "username", "<home>/repos"));
    /* Whole words only. */
    CHECK(redacts_to("user username, usernames, myusername", "/home/username", "username", "user <home>, usernames, myusername"));
    CHECK(redacts_to("/home/username/.local and /opt/usernamex/", "/home/username", "username",
                     "<home>/.local and /opt/usernamex/"));
    /* A crash report: the module path's home goes; the version line, the
     * addresses and the offsets stay exactly. */
    CHECK(redacts_to("gdl: version 1.4.0\n"
                     "gdl: crash: pc 00007ff6a1b2c3d4 gdl.exe+0x1a2b3c GameLoop+0x44 "
                     "(C:\\Users\\username\\gdl\\src\\x.c:12)\n"
                     "gdl: crash:   #1 00007ff6a1b2c000 gdl.exe+0x1a2000\n",
                     home, "username",
                     "gdl: version 1.4.0\n"
                     "gdl: crash: pc 00007ff6a1b2c3d4 gdl.exe+0x1a2b3c GameLoop+0x44 "
                     "(<home>\\gdl\\src\\x.c:12)\n"
                     "gdl: crash:   #1 00007ff6a1b2c000 gdl.exe+0x1a2000\n"));
    /* A name that could be hex, a number or one of the game's own words
     * is never replaced, so addresses and the version line can't be. */
    CHECK(redacts_to("rax 00000000deadbeef dead", "/opt/dead", "dead", "rax 00000000deadbeef dead"));
    CHECK(redacts_to("gdl: version 1.4.0 at 1234", "/opt/1234", "1234", "gdl: version 1.4.0 at 1234"));
    CHECK(redacts_to("gdl: version 1.4.0", "/opt/gdl", "gdl", "gdl: version 1.4.0"));
    /* The crash body's version line and Linux offsets from
     * __executable_start (the release tooling's symbolize.py reads them). */
    CHECK(redacts_to("gdl: crash: version 1.4.0\ngdl: crash:   #0 gdl+0x1a2b3c /home/username/gdl\n"
                     "gdl: fatal: gdl+0x0004f00 (__executable_start+0x4f00)\n",
                     "/home/username", "username",
                     "gdl: crash: version 1.4.0\ngdl: crash:   #0 gdl+0x1a2b3c <home>/gdl\n"
                     "gdl: fatal: gdl+0x0004f00 (__executable_start+0x4f00)\n"));
    CHECK(redacts_to("gdl: crash: version 1.4.0", "/opt/version", "version", "gdl: crash: version 1.4.0"));
    CHECK(redacts_to("gdl: crash: version 1.4.0", "/opt/crash", "crash", "gdl: crash: version 1.4.0"));
    CHECK(redacts_to("/opt/gdl/x", "/opt/gdl", "gdl", "<home>/x"));
    CHECK(redacts_to("nothing here", NULL, NULL, "nothing here"));
}

static void write_file(const char *dir, const char *name, const char *text, time_t when)
{
    char path[1200];
    FILE *f;
    struct utimbuf ut;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "wb");
    if (!f)
        return;
    fputs(text, f);
    fclose(f);
    if (when) {
        ut.actime = ut.modtime = when;
        utime(path, &ut);
    }
}

static const GdlReportFile *find(const GdlReport *r, const char *name)
{
    for (int i = 0; i < r->nfiles; i++)
        if (strcmp(r->files[i].name, name) == 0)
            return &r->files[i];
    return NULL;
}

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* A number after "key": in the manifest, from p. */
static long num_after(const char *p, const char *key)
{
    const char *q = strstr(p, key);
    return q ? strtol(q + strlen(key), NULL, 10) : -1;
}

static void test_collect_pack(const char *scratch)
{
    char dir[1100], user[1200], path[1300];
    const char *dirs[3];
    GdlReport r;
    unsigned char *b = NULL;
    size_t n = 0;
    time_t now = time(NULL);
    static char big[3u << 20];

    snprintf(dir, sizeof dir, "%s/settings", scratch);
    mkdir_one(dir);
    snprintf(user, sizeof user, "%s/user", dir);
    mkdir_one(user);
    write_file(dir, "gdl.ini", "[video]\nfullscreen = 0\n; C:\\Users\\username\\x\n", 0);
    write_file(dir, "last-run.log", "gdl: start\n\x1b[31mred\x1b[0m \xff bad byte\n", 0);
    write_file(dir, "crash-20261101-000000.txt", "oldest crash\n", now - 300);
    write_file(dir, "crash-20261102-000000.txt", "middle crash\n", now - 200);
    write_file(dir, "crash-20261103-000000.txt", "newest crash\n", now - 100);
    write_file(dir, "desync-120-host.txt", "desync dump\n", now - 50);
    write_file(dir, "exit-state.txt", "clean\n", 0);
    /* Never taken: saves, packs, tokens, anything else. */
    write_file(dir, "hd-textures.gtp", "pack", 0);
    write_file(dir, "update-token.txt", "secret", 0);
    write_file(dir, "legacy-unbound-report-x.lur", "old", 0);
    write_file(user, "gdl.log", "a log in the saves folder", 0);
    write_file(user, "save.dat", "save", 0);

    dirs[0] = dir;
    dirs[1] = NULL;
    gdl_report_init(&r, "1.4.0", "Test GPU");
    snprintf(r.home, sizeof r.home, "C:\\Users\\username");
    snprintf(r.user, sizeof r.user, "username");
    CHECK(gdl_report_collect(&r, dirs) == 7);
    CHECK(find(&r, "report.txt") != NULL);
    CHECK(find(&r, "gdl.ini") != NULL);
    CHECK(find(&r, "last-run.log") != NULL);
    CHECK(find(&r, "exit-state.txt") != NULL);
    CHECK(find(&r, "desync-120-host.txt") != NULL);
    CHECK(find(&r, "crash-20261103-000000.txt") != NULL);
    CHECK(find(&r, "crash-20261102-000000.txt") != NULL);
    CHECK(find(&r, "crash-20261101-000000.txt") == NULL);
    CHECK(find(&r, "gdl.log") == NULL);
    CHECK(find(&r, "gdl.ini") && strstr(find(&r, "gdl.ini")->data, "<home>\\x") != NULL);
    CHECK(find(&r, "gdl.ini") && strstr(find(&r, "gdl.ini")->data, "username") == NULL);
    CHECK(find(&r, "last-run.log") && strcmp(find(&r, "last-run.log")->data, "gdl: start\n?[31mred?[0m ? bad byte\n") == 0);
    CHECK(find(&r, "report.txt") && strstr(find(&r, "report.txt")->data, "version: 1.4.0\nplatform: ") != NULL);
    for (int i = 0; i < r.nfiles; i++)
        CHECK(gdl_report_name_allowed(r.files[i].name));

    /* A long log keeps its newest lines. */
    for (size_t i = 0; i < sizeof big - 1; i++)
        big[i] = (char)(i % 64 == 63 ? '\n' : 'a' + (int)(i % 64 % 26));
    big[sizeof big - 1] = 0;
    memcpy(big + sizeof big - 12, "LAST LINE\n", 10);
    big[sizeof big - 2] = 0;
    CHECK(gdl_report_add(&r, "previous-run.log", big, strlen(big)) == 0);
    CHECK(find(&r, "previous-run.log") && find(&r, "previous-run.log")->size <= (1536u << 10) + 32);
    CHECK(find(&r, "previous-run.log") && strncmp(find(&r, "previous-run.log")->data, "[earlier lines cut]\n", 20) == 0);
    CHECK(find(&r, "previous-run.log") && strstr(find(&r, "previous-run.log")->data, "LAST LINE") != NULL);
    CHECK(gdl_report_add(&r, "save.dat", "x", 1) == -1);

    gdl_report_set_description(&r, "It crashed\x01 when I\topened the \"map\".\nTwice.");
    CHECK(strcmp(r.description, "It crashed when I\topened the \"map\".\nTwice.") == 0);
    CHECK(gdl_report_pack(&r, &b, &n) == 0);
    CHECK(n > 8 && memcmp(b, "LUR1", 4) == 0);
    if (b && n > 8) {
        uint32_t ml = le32(b + 4);
        char *man = (char *)malloc(ml + 1);
        size_t off = 8 + ml;
        const char *p;
        int k = 0;
        CHECK(ml < 65536 && 8 + ml <= n);
        memcpy(man, b + 8, ml);
        man[ml] = 0;
        CHECK(strstr(man, "\"format\":1") != NULL);
        CHECK(strstr(man, "\"version\":\"1.4.0\"") != NULL);
        CHECK(strstr(man, "\"description\":\"It crashed when I\\topened the \\\"map\\\".\\nTwice.\"") != NULL);
        /* Each file: its member, the size the manifest says. */
        for (p = strstr(man, "{\"name\":"); p; p = strstr(p + 1, "{\"name\":"), k++) {
            long size = num_after(p, "\"size\":"), gz = num_after(p, "\"gz\":");
            size_t bn = 0;
            unsigned char *back;
            CHECK(size >= 0 && gz > 0 && off + (size_t)gz <= n);
            if (gz <= 0 || off + (size_t)gz > n)
                break;
            back = gunzip(b + off, (size_t)gz, &bn);
            CHECK(back && bn == (size_t)size);
            CHECK(back && k < r.nfiles && memcmp(back, r.files[k].data, bn) == 0);
            free(back);
            off += (size_t)gz;
        }
        CHECK(k == r.nfiles);
        CHECK(off == n);
        free(man);
        snprintf(path, sizeof path, "%s/sample.lur", scratch);
        {
            FILE *f = fopen(path, "wb");
            CHECK(f != NULL);
            if (f) {
                fwrite(b, 1, n, f);
                fclose(f);
            }
        }
        {
            char saved[1400];
            CHECK(gdl_report_save(b, n, scratch, saved, sizeof saved) == 0);
            CHECK(strstr(saved, "legacy-unbound-report-") != NULL);
            remove(saved);
        }
    }
    free(b);
    gdl_report_free(&r);
}

/* The crash prompt: offered once per crash report, only recent ones. */
static void test_crash_prompt(const char *scratch)
{
    char dir[1100], key[160], key2[160];
    time_t now = time(NULL);

    snprintf(dir, sizeof dir, "%s/prompt", scratch);
    mkdir_one(dir);
    {
        /* A run before this one's files. */
        static const char *const left[] = {"crash-20261001-000000.txt", "crash-20261128-000000.txt", "fatal.txt",
                                           "report-seen.txt"};
        char path[1300];
        for (size_t i = 0; i < sizeof left / sizeof left[0]; i++) {
            snprintf(path, sizeof path, "%s/%s", dir, left[i]);
            remove(path);
        }
    }
    CHECK(!gdl_report_crash_pending(dir, key, sizeof key));
    write_file(dir, "crash-20261001-000000.txt", "old", now - 10 * 24 * 3600);
    CHECK(!gdl_report_crash_pending(dir, key, sizeof key));
    write_file(dir, "crash-20261128-000000.txt", "new", now - 60);
    CHECK(gdl_report_crash_pending(dir, key, sizeof key));
    CHECK(strstr(key, "crash-20261128-000000.txt") != NULL);
    gdl_report_crash_seen(dir, key);
    CHECK(!gdl_report_crash_pending(dir, key2, sizeof key2));
    /* A watchdog stop afterwards is a new one. */
    write_file(dir, "fatal.txt", "watchdog", now - 1);
    CHECK(gdl_report_crash_pending(dir, key2, sizeof key2));
    CHECK(strstr(key2, "fatal.txt") != NULL);
}

static void test_description(void)
{
    static GdlReport r;
    char text[10000];
    size_t k = 0;

    /* 2,500 characters of two bytes each: 2,000 kept, cut at a character. */
    for (int i = 0; i < 2500; i++) {
        text[k++] = (char)0xC3;
        text[k++] = (char)0xA9;
    }
    text[k] = 0;
    gdl_report_set_description(&r, text);
    CHECK(strlen(r.description) == 4000);
    gdl_report_set_description(&r, "bad \xc3 byte");
    CHECK(strcmp(r.description, "bad  byte") == 0);
}

static void test_issue_url(void)
{
    static char url[20000], what[9000];
    size_t n;

    n = gdl_report_issue_url(url, sizeof url, "LU-7K3FQ-9M2XA", "steamdeck", "1.4.0", "It froze on the map", 1);
    CHECK(n == strlen(url));
    CHECK(strncmp(url, "https://github.com/trailerparktycoon/Legacy-Unbound/issues/new?template=bug.yml", 79) == 0);
    CHECK(strstr(url, "&report=LU-7K3FQ-9M2XA") != NULL);
    CHECK(strstr(url, "&platform=Steam%20Deck") != NULL);
    CHECK(strstr(url, "&version=1.4.0") != NULL);
    CHECK(strstr(url, "&source=crash-prompt") != NULL);
    CHECK(strstr(url, "&what=It%20froze%20on%20the%20map") != NULL);
    CHECK(strstr(url, "&title=It%20froze%20on%20the%20map") != NULL);
    /* A long description is cut, and says so, under GitHub's limit. */
    memset(what, 'x', sizeof what - 1);
    what[sizeof what - 1] = 0;
    n = gdl_report_issue_url(url, sizeof url, "LU-7K3FQ-9M2XA", "windows", "1.4.0", what, 0);
    CHECK(n < GDL_REPORT_URL_MAX);
    CHECK(n > 7000);
    CHECK(strstr(url, "%20%28full%20text%20in%20the%20report%29") != NULL);
    CHECK(strstr(url, "source=") == NULL);
    /* The QR's short form. */
    n = gdl_report_issue_url(url, sizeof url, "LU-7K3FQ-9M2XA", "switch", "1.4.0", NULL, 0);
    CHECK(n < 200 && strstr(url, "what=") == NULL && strstr(url, "platform=Switch") != NULL);
    gdl_report_issue_url(url, sizeof url, "LU-7K3FQ-9M2XA", "android", "1.4.0", NULL, 0);
    CHECK(strstr(url, "platform=Android") != NULL);
}

static void test_pow(void)
{
    uint64_t nonce = 0;
    int ok = 0;

    CHECK(gdl_report_pow_ok("anything", 0, 0));
    CHECK(gdl_report_pow_solve("0123456789abcdef0123456789abcdef", 12, &nonce, NULL) == 0);
    CHECK(gdl_report_pow_ok("0123456789abcdef0123456789abcdef", nonce, 12));
    /* Another challenge needs its own work: the nonce hardly ever fits. */
    for (uint64_t k = 0; k < 8; k++)
        ok += gdl_report_pow_ok("fedcba9876543210fedcba9876543210", nonce + k, 16);
    CHECK(ok < 2);
    CHECK(!gdl_report_pow_ok("0123456789abcdef0123456789abcdef", nonce, 64));
}

static void test_qr(void)
{
    static unsigned char m[GDL_REPORT_QR_MAX * GDL_REPORT_QR_MAX];
    char url[400];
    int size;

    gdl_report_issue_url(url, sizeof url, "LU-7K3FQ-9M2XA", "windows", "1.4.0", NULL, 1);
    size = gdl_report_qr(url, m);
    CHECK(size >= 21 && size <= 69);
    /* The finder pattern's dark corner. */
    CHECK(size > 0 && m[0] == 1 && m[size - 1] == 1);
}

int main(int argc, char **argv)
{
    const char *scratch = argc > 1 ? argv[1] : ".";

    test_gzip();
    test_names();
    test_redact();
    test_collect_pack(scratch);
    test_crash_prompt(scratch);
    test_description();
    test_issue_url();
    test_pow();
    test_qr();
    printf("test_report: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
