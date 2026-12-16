/* Problem reports (gdl_report.h, docs/report.md): what goes in, the
 * redaction, the .lur bundle, the saved copy and the issue form's link. */
#include "gdl_report.h"
#include "gdl_update.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__SWITCH__)
#include <dirent.h>
#include <switch.h>
#else
#include <dirent.h>
#include <sys/utsname.h>
#endif

/* Each file's limit in a report, and the whole report's, before gzip. The
 * service refuses more than 8 MB unpacked and 2 MB packed. */
#define LOG_MAX (1536u << 10)
#define FILE_MAX (512u << 10)
#define TOTAL_MAX (6u << 20)
#define PACKED_MAX ((2u << 20) - (64u << 10))

/* ---- the header ---- */

const char *gdl_report_platform(void)
{
#if defined(__SWITCH__)
    return "switch";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "mac";
#elif defined(__ANDROID__)
    return "android";
#else
    const char *deck = getenv("SteamDeck");
    FILE *f;
    char line[256];

    if (deck && strcmp(deck, "1") == 0)
        return "steamdeck";
    /* SteamOS is the Deck's own system. */
    if ((f = fopen("/etc/os-release", "r")) != NULL) {
        int steamos = 0;
        while (fgets(line, sizeof line, f))
            if (strncmp(line, "ID=steamos", 10) == 0 || strncmp(line, "ID=\"steamos\"", 12) == 0)
                steamos = 1;
        fclose(f);
        if (steamos)
            return "steamdeck";
    }
    return "linux";
#endif
}

void gdl_report_os(char *out, size_t n)
{
#if defined(__SWITCH__)
    u32 v = hosversionGet();
    snprintf(out, n, "Horizon %u.%u.%u", (unsigned)HOSVER_MAJOR(v), (unsigned)HOSVER_MINOR(v),
             (unsigned)HOSVER_MICRO(v));
#elif defined(_WIN32)
    /* GetVersionEx reports 6.2 to programs without a manifest that names
     * Windows 10; ntdll's RtlGetVersion tells the truth. */
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    OSVERSIONINFOW vi;
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    RtlGetVersionFn get = nt ? (RtlGetVersionFn)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;

    memset(&vi, 0, sizeof vi);
    vi.dwOSVersionInfoSize = sizeof vi;
    if (get && get(&vi) == 0)
        snprintf(out, n, "Windows %lu.%lu.%lu", (unsigned long)vi.dwMajorVersion, (unsigned long)vi.dwMinorVersion,
                 (unsigned long)vi.dwBuildNumber);
    else
        snprintf(out, n, "Windows");
#else
    struct utsname u;
    if (uname(&u) == 0)
        snprintf(out, n, "%s %s %s", u.sysname, u.release, u.machine);
    else
        snprintf(out, n, "unknown");
#endif
}

/* Printable ASCII and UTF-8 only, at most n - 1 bytes, for one line of the
 * header (the GPU string comes from the driver). */
static void copy_line(char *dst, size_t n, const char *src)
{
    size_t k = 0;

    for (; src && *src && k + 1 < n; src++)
        dst[k++] = (unsigned char)*src < 0x20 ? ' ' : *src;
    dst[k] = 0;
}

void gdl_report_init(GdlReport *r, const char *version, const char *gpu)
{
    const char *home, *user;
    char os[128];

    memset(r, 0, sizeof *r);
    copy_line(r->version, sizeof r->version, version ? version : gdl_version());
    copy_line(r->platform, sizeof r->platform, gdl_report_platform());
    gdl_report_os(os, sizeof os);
    copy_line(r->os, sizeof r->os, os);
    copy_line(r->gpu, sizeof r->gpu, gpu ? gpu : "");
#ifdef _WIN32
    home = getenv("USERPROFILE");
    user = getenv("USERNAME");
#else
    home = getenv("HOME");
    user = getenv("USER");
    if (!user || !*user)
        user = getenv("LOGNAME");
#endif
    /* A home of "/" or a short one would match everywhere. */
    if (home && strlen(home) >= 4 && strlen(home) < sizeof r->home)
        snprintf(r->home, sizeof r->home, "%s", home);
    if (user && strlen(user) < sizeof r->user)
        snprintf(r->user, sizeof r->user, "%s", user);
}

void gdl_report_free(GdlReport *r)
{
    for (int i = 0; i < r->nfiles; i++)
        free(r->files[i].data);
    r->nfiles = 0;
}

/* ---- names ---- */

static int digits(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!isdigit((unsigned char)s[i]))
            return 0;
    return n > 0;
}

int gdl_report_name_allowed(const char *name)
{
    static const char *const fixed[] = {"report.txt",      "gdl.log",           "last-run.log",
                                        "previous-run.log", "gdl.ini",          "netplay-stats.txt",
                                        "exit-state.txt",   "missing.txt",      "fatal.txt"};
    size_t n = name ? strlen(name) : 0;

    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        if (strcmp(name ? name : "", fixed[i]) == 0)
            return 1;
    if (n < 5 || strcmp(name + n - 4, ".txt") != 0)
        return 0;
    /* crash-YYYYMMDD-HHMMSS.txt */
    if (n == 25 && strncmp(name, "crash-", 6) == 0 && digits(name + 6, 8) && name[14] == '-' &&
        digits(name + 15, 6))
        return 1;
    /* crash-tick<n>.txt (the Switch before its clock is known) */
    if (strncmp(name, "crash-tick", 10) == 0 && n > 14 && n <= 34 && digits(name + 10, n - 14))
        return 1;
    /* desync-<frame>-host.txt, desync-<frame>-join.txt */
    if (strncmp(name, "desync-", 7) == 0 && n >= 17) {
        const char *dash = strchr(name + 7, '-');
        size_t fl = dash ? (size_t)(dash - (name + 7)) : 0;
        if (dash && fl <= 10 && digits(name + 7, fl) && (strcmp(dash, "-host.txt") == 0 || strcmp(dash, "-join.txt") == 0))
            return 1;
    }
    return 0;
}

/* ---- redaction ---- */

static int word_char(unsigned char c)
{
    return isalnum(c) || c == '_' || c >= 0x80;
}

static int all_hex(const char *s)
{
    for (; *s; s++)
        if (!isxdigit((unsigned char)*s))
            return 0;
    return 1;
}

#if defined(_WIN32) || defined(__APPLE__)
#define FOLD(c) tolower((unsigned char)(c))
#else
#define FOLD(c) ((unsigned char)(c))
#endif

/* How long home is at s (either slash matching either), or 0. */
static size_t home_at(const char *s, size_t left, const char *home, size_t hn)
{
    size_t i;

    if (hn == 0 || left < hn)
        return 0;
    for (i = 0; i < hn; i++) {
        char a = s[i], b = home[i];
        if ((a == '/' || a == '\\') && (b == '/' || b == '\\'))
            continue;
        if (FOLD(a) != FOLD(b))
            return 0;
    }
    /* The whole folder, not the start of a longer name. */
    if (i < left && word_char((unsigned char)s[i]))
        return 0;
    return hn;
}

char *gdl_report_redact(const char *s, size_t n, const char *home, const char *user, size_t *out_n)
{
    static const char rep[] = "<home>";
    size_t hn = home ? strlen(home) : 0, un = user ? strlen(user) : 0, cap = n + 64, k = 0, i = 0;
    char *out = (char *)malloc(cap + 1);
    char msys[600];
    size_t mn = 0;

    if (!out)
        return NULL;
    /* A user name that could be part of a number is left alone, as are
     * one- and two-letter ones: addresses and offsets stay as they are. */
    if (un < 3 || all_hex(user) || strspn(user, "0123456789") == un)
        un = 0;
    /* Nor one that is a word the game's own lines start with ("gdl:
     * crash:", "gdl: version"), which a crash report's reader matches. */
    if (un) {
        static const char *const words[] = {"gdl", "crash", "version", "frame", "base", "stub", "watchdog", "net"};
        for (size_t w = 0; w < sizeof words / sizeof words[0]; w++) {
            size_t j = 0;
            while (j < un && words[w][j] && tolower((unsigned char)user[j]) == words[w][j])
                j++;
            if (j == un && !words[w][j])
                un = 0;
        }
    }
    while (hn > 1 && (home[hn - 1] == '/' || home[hn - 1] == '\\'))
        hn--;
    /* C:\Users\name is also /c/Users/name in a Git Bash or MSYS path. */
    if (hn > 3 && home[1] == ':' && hn + 2 < sizeof msys) {
        msys[0] = '/';
        msys[1] = (char)tolower((unsigned char)home[0]);
        memcpy(msys + 2, home + 2, hn - 2);
        mn = hn;
        msys[mn] = 0;
    }
    while (i < n) {
        size_t m = home_at(s + i, n - i, home, hn);
        if (!m && mn)
            m = home_at(s + i, n - i, msys, mn);
        if (!m && un && n - i >= un && (i == 0 || !word_char((unsigned char)s[i - 1]))) {
            size_t j;
            for (j = 0; j < un && FOLD(s[i + j]) == FOLD(user[j]); j++)
                ;
            if (j == un && (i + un == n || !word_char((unsigned char)s[i + un])))
                m = un;
        }
        if (k + sizeof rep > cap) {
            char *nb;
            cap = cap * 2 + sizeof rep;
            nb = (char *)realloc(out, cap + 1);
            if (!nb) {
                free(out);
                return NULL;
            }
            out = nb;
        }
        if (m) {
            memcpy(out + k, rep, sizeof rep - 1);
            k += sizeof rep - 1;
            i += m;
        } else {
            out[k++] = s[i++];
        }
    }
    out[k] = 0;
    if (out_n)
        *out_n = k;
    return out;
}

/* ---- files ---- */

/* The length of a valid UTF-8 sequence at s (at most left bytes), or 0. */
static size_t utf8_len(const unsigned char *s, size_t left)
{
    size_t need;
    uint32_t cp;

    if (s[0] < 0x80)
        return 1;
    if ((s[0] & 0xE0) == 0xC0)
        need = 2, cp = s[0] & 0x1F;
    else if ((s[0] & 0xF0) == 0xE0)
        need = 3, cp = s[0] & 0x0F;
    else if ((s[0] & 0xF8) == 0xF0)
        need = 4, cp = s[0] & 0x07;
    else
        return 0;
    if (left < need)
        return 0;
    for (size_t i = 1; i < need; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        cp = cp << 6 | (s[i] & 0x3F);
    }
    if ((need == 2 && cp < 0x80) || (need == 3 && cp < 0x800) || (need == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
        (cp >= 0xD800 && cp <= 0xDFFF))
        return 0;
    return need;
}

/* Plain text as the service takes it, in place: valid UTF-8, no NUL and
 * no control characters but tab, CR and LF (others become '?'). */
static void plain_text(char *s, size_t *n)
{
    size_t i = 0, k = 0;

    while (i < *n) {
        unsigned char c = (unsigned char)s[i];
        size_t l = utf8_len((const unsigned char *)s + i, *n - i);
        if (l == 1 && c < 0x20 && c != '\t' && c != '\r' && c != '\n')
            l = 0;
        if (l == 1 && c == 0x7F)
            l = 0;
        if (l == 0) {
            s[k++] = '?';
            i++;
            continue;
        }
        memmove(s + k, s + i, l);
        k += l;
        i += l;
    }
    *n = k;
    s[k] = 0;
}

static int is_log(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && strcmp(name + n - 4, ".log") == 0;
}

int gdl_report_add(GdlReport *r, const char *name, const char *data, size_t n)
{
    static const char cut_head[] = "[earlier lines cut]\n", cut_tail[] = "\n[later lines cut]\n";
    size_t lim = is_log(name) ? LOG_MAX : FILE_MAX, rn = 0;
    char *red, *text;
    int slot;

    if (!gdl_report_name_allowed(name))
        return -1;
    for (slot = 0; slot < r->nfiles && strcmp(r->files[slot].name, name) != 0; slot++)
        ;
    if (slot == GDL_REPORT_MAX_FILES)
        return -1;
    red = gdl_report_redact(data, n, r->home, r->user, &rn);
    if (!red)
        return -1;
    text = (char *)malloc(rn + sizeof cut_head + sizeof cut_tail + 1);
    if (!text) {
        free(red);
        return -1;
    }
    if (rn > lim && is_log(name)) {
        /* A log keeps its newest lines, from a line's start. */
        const char *p = red + (rn - lim), *nl = memchr(p, '\n', lim);
        size_t keep;
        if (nl)
            p = nl + 1;
        keep = (size_t)(red + rn - p);
        memcpy(text, cut_head, sizeof cut_head - 1);
        memcpy(text + sizeof cut_head - 1, p, keep);
        rn = sizeof cut_head - 1 + keep;
    } else if (rn > lim) {
        /* A report keeps its start, where the reason is. */
        memcpy(text, red, lim);
        memcpy(text + lim, cut_tail, sizeof cut_tail - 1);
        rn = lim + sizeof cut_tail - 1;
    } else {
        memcpy(text, red, rn);
    }
    free(red);
    plain_text(text, &rn);
    if (slot == r->nfiles) {
        r->nfiles++;
    } else {
        free(r->files[slot].data);
    }
    snprintf(r->files[slot].name, sizeof r->files[slot].name, "%s", name);
    r->files[slot].data = text;
    r->files[slot].size = rn;
    return 0;
}

static char *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    char *buf = NULL;
    size_t cap = 0, len = 0;

    *n = 0;
    if (!f)
        return NULL;
    for (;;) {
        size_t got;
        if (len + 65536 + 1 > cap) {
            char *nb;
            cap = cap ? cap * 2 : 65536 * 2;
            /* Past 64 MB only the last part would be kept anyway. */
            if (cap > (64u << 20)) {
                free(buf);
                fclose(f);
                return NULL;
            }
            nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = nb;
        }
        got = fread(buf + len, 1, 65536, f);
        len += got;
        if (got < 65536)
            break;
    }
    fclose(f);
    buf[len] = 0;
    *n = len;
    return buf;
}

/* A folder's files whose names start with prefix: the newest `keep` of
 * them by time, newest first, into names (each 64 bytes). */
typedef struct Found {
    char name[64];
    char dir[1024];
    time_t t;
} Found;

static void consider(Found *best, int keep, int *have, const char *dir, const char *name, time_t t)
{
    int i, j;

    for (i = 0; i < *have; i++)
        if (strcmp(best[i].name, name) == 0)
            return; /* an earlier folder has it */
    for (i = 0; i < *have && best[i].t >= t; i++)
        ;
    if (i >= keep)
        return;
    if (*have < keep)
        (*have)++;
    for (j = *have - 1; j > i; j--)
        best[j] = best[j - 1];
    snprintf(best[i].name, sizeof best[i].name, "%s", name);
    snprintf(best[i].dir, sizeof best[i].dir, "%s", dir);
    best[i].t = t;
}

static void newest(const char *dir, const char *prefix, Found *best, int keep, int *have)
{
    char path[1200];
    struct stat st;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h;

    snprintf(path, sizeof path, "%s/%s*.txt", dir, prefix);
    h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!gdl_report_name_allowed(fd.cFileName))
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, fd.cFileName);
        if (stat(path, &st) == 0)
            consider(best, keep, have, dir, fd.cFileName, st.st_mtime);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    struct dirent *e;

    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, prefix, strlen(prefix)) != 0 || !gdl_report_name_allowed(e->d_name))
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) == 0)
            consider(best, keep, have, dir, e->d_name, st.st_mtime);
    }
    closedir(d);
#endif
}

static size_t total_size(const GdlReport *r)
{
    size_t t = 0;
    for (int i = 0; i < r->nfiles; i++)
        t += r->files[i].size;
    return t;
}

static int add_path(GdlReport *r, const char *path, const char *name)
{
    size_t n;
    char *data = read_file(path, &n);
    int rc;

    if (!data)
        return -1;
    if (total_size(r) + (n < LOG_MAX ? n : LOG_MAX) > TOTAL_MAX) {
        free(data);
        return -1;
    }
    rc = gdl_report_add(r, name, data, n);
    free(data);
    return rc;
}

static void header_text(const GdlReport *r)
{
    char text[1024];
    time_t t = time(NULL);
    struct tm tm;

#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    snprintf(text, sizeof text,
             "Legacy Unbound problem report\nversion: %s\nplatform: %s\nos: %s\ngpu: %s\n"
             "made: %04d-%02d-%02d %02d:%02d:%02d UTC\n",
             r->version, r->platform, r->os, r->gpu[0] ? r->gpu : "unknown", tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    gdl_report_add((GdlReport *)r, "report.txt", text, strlen(text));
}

int gdl_report_collect(GdlReport *r, const char *const *dirs)
{
    static const char *const names[] = {"gdl.log",     "last-run.log",   "previous-run.log", "gdl.ini",
                                        "netplay-stats.txt", "exit-state.txt", "missing.txt", "fatal.txt"};
    Found crash[2], desync[2];
    int nc = 0, nd = 0, d, i;
    char path[1200];

    header_text(r);
    for (i = 0; i < 2; i++) {
        for (d = 0; dirs[d]; d++)
            newest(dirs[d], i == 0 ? "crash-" : "desync-", i == 0 ? crash : desync, 2, i == 0 ? &nc : &nd);
    }
    /* The crash and desync reports first: they are small and say the most. */
    for (i = 0; i < nc; i++) {
        snprintf(path, sizeof path, "%s/%s", crash[i].dir, crash[i].name);
        add_path(r, path, crash[i].name);
    }
    for (i = 0; i < nd; i++) {
        snprintf(path, sizeof path, "%s/%s", desync[i].dir, desync[i].name);
        add_path(r, path, desync[i].name);
    }
    for (i = 0; i < (int)(sizeof names / sizeof names[0]); i++) {
        for (d = 0; dirs[d]; d++) {
            snprintf(path, sizeof path, "%s/%s", dirs[d], names[i]);
            if (add_path(r, path, names[i]) == 0)
                break;
        }
    }
    return r->nfiles;
}

void gdl_report_set_description(GdlReport *r, const char *text)
{
    size_t i = 0, k = 0, chars = 0, n = text ? strlen(text) : 0;

    while (i < n && chars < GDL_REPORT_DESC_MAX && k + 4 < sizeof r->description) {
        unsigned char c = (unsigned char)text[i];
        size_t l = utf8_len((const unsigned char *)text + i, n - i);
        if (l == 0 || (l == 1 && ((c < 0x20 && c != '\n' && c != '\t') || c == 0x7F))) {
            i++;
            continue;
        }
        memcpy(r->description + k, text + i, l);
        k += l;
        i += l;
        chars++;
    }
    r->description[k] = 0;
}

int gdl_report_count(const GdlReport *r)
{
    return r->nfiles;
}

const char *gdl_report_file_name(const GdlReport *r, int i)
{
    return i >= 0 && i < r->nfiles ? r->files[i].name : "";
}

size_t gdl_report_file_size(const GdlReport *r, int i)
{
    return i >= 0 && i < r->nfiles ? r->files[i].size : 0;
}

/* ---- the bundle ---- */

typedef struct Buf {
    char *p;
    size_t n, cap;
    int failed;
} Buf;

static void buf_add(Buf *b, const void *data, size_t n)
{
    if (b->failed)
        return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        char *nb;
        while (cap < b->n + n + 1)
            cap *= 2;
        nb = (char *)realloc(b->p, cap);
        if (!nb) {
            b->failed = 1;
            return;
        }
        b->p = nb;
        b->cap = cap;
    }
    memcpy(b->p + b->n, data, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void buf_str(Buf *b, const char *s)
{
    buf_add(b, s, strlen(s));
}

/* A JSON string. */
static void buf_json(Buf *b, const char *s)
{
    buf_str(b, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char esc[8];
        if (c == '"' || c == '\\') {
            esc[0] = '\\';
            esc[1] = (char)c;
            buf_add(b, esc, 2);
        } else if (c == '\n') {
            buf_str(b, "\\n");
        } else if (c == '\t') {
            buf_str(b, "\\t");
        } else if (c < 0x20) {
            snprintf(esc, sizeof esc, "\\u%04x", c);
            buf_str(b, esc);
        } else {
            buf_add(b, s, 1);
        }
    }
    buf_str(b, "\"");
}

/* Packs with each log cut to at most log_max bytes from its end. */
static int pack_once(const GdlReport *r, size_t log_max, unsigned char **out, size_t *n)
{
    Buf man, body;
    unsigned char *gz[GDL_REPORT_MAX_FILES];
    size_t gzn[GDL_REPORT_MAX_FILES], sizes[GDL_REPORT_MAX_FILES];
    char num[64];
    unsigned char len4[4];
    int i, rc = -1;

    memset(&man, 0, sizeof man);
    memset(&body, 0, sizeof body);
    memset(gz, 0, sizeof gz);
    for (i = 0; i < r->nfiles; i++) {
        const char *d = r->files[i].data;
        size_t s = r->files[i].size;
        /* Only on a second try: the first sends what the confirm screen showed. */
        if (log_max < LOG_MAX && is_log(r->files[i].name) && s > log_max) {
            const char *p = d + (s - log_max), *nl = memchr(p, '\n', log_max);
            if (nl)
                p = nl + 1;
            s = (size_t)(d + s - p);
            d = p;
        }
        sizes[i] = s;
        if (gdl_report_gzip((const unsigned char *)d, s, &gz[i], &gzn[i]) != 0)
            goto out;
    }
    buf_str(&man, "{\"format\":1,\"version\":");
    buf_json(&man, r->version);
    buf_str(&man, ",\"platform\":");
    buf_json(&man, r->platform);
    buf_str(&man, ",\"os\":");
    buf_json(&man, r->os);
    buf_str(&man, ",\"gpu\":");
    buf_json(&man, r->gpu);
    buf_str(&man, ",\"description\":");
    buf_json(&man, r->description);
    buf_str(&man, ",\"files\":[");
    for (i = 0; i < r->nfiles; i++) {
        buf_str(&man, i ? ",{\"name\":" : "{\"name\":");
        buf_json(&man, r->files[i].name);
        snprintf(num, sizeof num, ",\"size\":%lu,\"gz\":%lu}", (unsigned long)sizes[i], (unsigned long)gzn[i]);
        buf_str(&man, num);
    }
    buf_str(&man, "]}");
    if (man.failed || man.n > 65536)
        goto out;
    buf_add(&body, "LUR1", 4);
    for (i = 0; i < 4; i++)
        len4[i] = (unsigned char)(man.n >> (8 * i));
    buf_add(&body, len4, 4);
    buf_add(&body, man.p, man.n);
    for (i = 0; i < r->nfiles; i++)
        buf_add(&body, gz[i], gzn[i]);
    if (body.failed)
        goto out;
    *out = (unsigned char *)body.p;
    *n = body.n;
    body.p = NULL;
    rc = 0;
out:
    for (i = 0; i < r->nfiles; i++)
        free(gz[i]);
    free(man.p);
    free(body.p);
    return rc;
}

int gdl_report_pack(const GdlReport *r, unsigned char **out, size_t *n)
{
    size_t log_max = LOG_MAX;

    *out = NULL;
    *n = 0;
    /* Over the service's 2 MB packed, the logs give up their oldest lines. */
    for (;;) {
        if (pack_once(r, log_max, out, n) != 0)
            return -1;
        if (*n <= PACKED_MAX || log_max < 4096)
            return *n <= PACKED_MAX ? 0 : -1;
        free(*out);
        *out = NULL;
        log_max /= 2;
    }
}

int gdl_report_save(const unsigned char *bundle, size_t n, const char *dir, char *path, size_t pathsz)
{
    time_t t = time(NULL);
    struct tm tm;
    FILE *f;

#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    snprintf(path, pathsz, "%s/legacy-unbound-report-%04d%02d%02d-%02d%02d%02d.lur", dir && *dir ? dir : ".",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    f = fopen(path, "wb");
    if (!f)
        return -1;
    if (fwrite(bundle, 1, n, f) != n) {
        fclose(f);
        remove(path);
        return -1;
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* ---- the issue form ---- */

static const char *form_platform(const char *p)
{
    if (!p)
        return "";
    if (!strcmp(p, "windows"))
        return "Windows";
    if (!strcmp(p, "linux"))
        return "Linux";
    if (!strcmp(p, "steamdeck"))
        return "Steam Deck";
    if (!strcmp(p, "mac"))
        return "Mac";
    if (!strcmp(p, "switch"))
        return "Switch";
    if (!strcmp(p, "android"))
        return "Android";
    return p;
}

/* s percent-encoded onto out at *k, stopping before a character that
 * would pass limit; how many bytes of s went. */
static size_t enc(char *out, size_t *k, size_t limit, const char *s, size_t n)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t i = 0;

    while (i < n) {
        size_t l = utf8_len((const unsigned char *)s + i, n - i), need = 0, j;
        if (l == 0)
            l = 1;
        for (j = 0; j < l; j++) {
            unsigned char c = (unsigned char)s[i + j];
            need += isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' ? 1 : 3;
        }
        if (*k + need >= limit)
            break;
        for (j = 0; j < l; j++) {
            unsigned char c = (unsigned char)s[i + j];
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out[(*k)++] = (char)c;
            } else {
                out[(*k)++] = '%';
                out[(*k)++] = hex[c >> 4];
                out[(*k)++] = hex[c & 15];
            }
        }
        i += l;
    }
    out[*k] = 0;
    return i;
}

static void lit(char *out, size_t *k, size_t limit, const char *s)
{
    size_t n = strlen(s);
    if (*k + n < limit) {
        memcpy(out + *k, s, n);
        *k += n;
        out[*k] = 0;
    }
}

size_t gdl_report_issue_url(char *out, size_t n, const char *code, const char *platform, const char *version,
                            const char *what, int from_crash)
{
    static const char more[] = " (full text in the report)";
    size_t limit = n < GDL_REPORT_URL_MAX ? n : GDL_REPORT_URL_MAX, k = 0;

    if (n == 0)
        return 0;
    out[0] = 0;
    lit(out, &k, limit, GDL_REPORT_ISSUES "?template=bug.yml");
    if (code && *code) {
        lit(out, &k, limit, "&report=");
        enc(out, &k, limit, code, strlen(code));
    }
    lit(out, &k, limit, "&platform=");
    enc(out, &k, limit, form_platform(platform), strlen(form_platform(platform)));
    if (version && *version) {
        lit(out, &k, limit, "&version=");
        enc(out, &k, limit, version, strlen(version));
    }
    if (from_crash)
        lit(out, &k, limit, "&source=crash-prompt");
    if (what && *what) {
        /* The title: the description's first line, short. */
        size_t tl = strcspn(what, "\n"), wn = strlen(what), went, start;
        char title[80];
        if (tl > 60) {
            size_t c = 57;
            while (c > 0 && ((unsigned char)what[c] & 0xC0) == 0x80)
                c--;
            snprintf(title, sizeof title, "%.*s...", (int)c, what);
        } else {
            snprintf(title, sizeof title, "%.*s", (int)tl, what);
        }
        lit(out, &k, limit, "&title=");
        enc(out, &k, limit, title, strlen(title));
        lit(out, &k, limit, "&what=");
        start = k;
        /* Room kept for the note in case it's cut (3 bytes a character). */
        went = enc(out, &k, limit > 3 * sizeof more ? limit - 3 * sizeof more : 0, what, wn);
        if (went < wn) {
            (void)start;
            enc(out, &k, limit, more, sizeof more - 1);
        }
    }
    return k;
}

const char *gdl_report_url(const char *setting)
{
    const char *e = getenv("GDL_REPORT_URL");

    /* Empty means the default: gdl.ini's [report] url is empty until set. */
    if (e && *e)
        return e;
    if (setting && *setting)
        return setting;
    return GDL_REPORT_DEFAULT_URL;
}

/* ---- the crash prompt ---- */

int gdl_report_crash_pending(const char *dir, char *key, size_t n)
{
    Found best[1];
    int have = 0;
    char path[1200], seen[200] = "";
    struct stat st;
    FILE *f;

    key[0] = 0;
    newest(dir, "crash-", best, 1, &have);
    snprintf(path, sizeof path, "%s/fatal.txt", dir);
    if (stat(path, &st) == 0)
        consider(best, 1, &have, dir, "fatal.txt", st.st_mtime);
    if (!have || time(NULL) - best[0].t > 3 * 24 * 3600)
        return 0;
    snprintf(key, n, "%s %lld", best[0].name, (long long)best[0].t);
    snprintf(path, sizeof path, "%s/report-seen.txt", dir);
    if ((f = fopen(path, "r")) != NULL) {
        if (!fgets(seen, sizeof seen, f))
            seen[0] = 0;
        fclose(f);
        seen[strcspn(seen, "\r\n")] = 0;
    }
    return strcmp(seen, key) != 0;
}

void gdl_report_crash_seen(const char *dir, const char *key)
{
    char path[1200];
    FILE *f;

    snprintf(path, sizeof path, "%s/report-seen.txt", dir);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "%s\n", key);
        fclose(f);
    }
}
