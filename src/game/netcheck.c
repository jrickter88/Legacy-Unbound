/* GDL_NETCHECK=<url>: the game's own online features against a test
 * service, then exit (CI's net reach check, tools/scripts/netcheck.py;
 * docs/report.md, "Tests"). Off unless set. Runs before the game needs
 * its disc, with the same calls the start screen's pages make:
 *
 *   http     whether this build has HTTP at all (gdl_http_available)
 *   report   a report of the run files, packed and sent to <url>
 *            (gdl_report_send: the challenge, the proof of work, the POST)
 *   code     an empty .lus uploaded for a one-off code, then downloaded by
 *            that code and compared
 *   key      a new sync key pushed, pulled and compared, a pairing code
 *            made for it and redeemed for the same key, then forgotten
 *   update   the release feed checked (gdl_update_fetch) at GDL_UPDATE_URL;
 *            skipped when that isn't set, so the real feed is never asked
 *
 * One line each, "gdl: netcheck: <feature>: ok ..." or "...: FAILED ...",
 * then "gdl: netcheck: PASS" or "FAIL"; the exit code is 0 or 1. The
 * report and the codes go only to <url>, never to the project's service.
 * A build that isn't a release sends version 0.0.0, as the service takes
 * reports from released versions only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gdl_report.h"
#include "gdl_run.h"
#include "gdl_savebundle.h"
#include "gdl_sync.h"
#include "gdl_update.h"

#ifdef __SWITCH__
int gdl_nx_sockets(void); /* nx_init.c */
#endif

static int fails;

static void line(const char *what, int ok, const char *fmt, const char *detail)
{
    printf("gdl: netcheck: %s: %s", what, ok ? "ok" : "FAILED");
    if (detail && *detail) {
        printf(" (");
        printf(fmt, detail);
        printf(")");
    }
    printf("\n");
    fflush(stdout);
    if (!ok)
        fails++;
}

static void report(const char *url, const char *version)
{
    static GdlReport r;
    const char *dirs[2];
    unsigned char *b = NULL;
    size_t n = 0;
    char code[64] = "", err[256] = "", msg[400];
    int rc;

    gdl_report_init(&r, version, "netcheck");
    dirs[0] = gdl_run_dir();
    dirs[1] = NULL;
    gdl_report_collect(&r, dirs);
    gdl_report_set_description(&r, "GDL_NETCHECK: a test report");
    if (gdl_report_pack(&r, &b, &n) != 0) {
        line("report", 0, "%s", "it didn't pack");
        gdl_report_free(&r);
        return;
    }
    rc = gdl_report_send(url, b, n, code, sizeof code, NULL, err, sizeof err);
    snprintf(msg, sizeof msg, "%s %s, %d files, %u bytes: %s", r.platform, r.version, gdl_report_count(&r),
             (unsigned)n, rc == GDL_REPORT_SENT ? code : rc == GDL_REPORT_OFF ? "sending is off" : err);
    line("report", rc == GDL_REPORT_SENT, "%s", msg);
    free(b);
    gdl_report_free(&r);
}

static void codes(const char *url)
{
    static GdlLus lus;
    static unsigned char out[GDL_LUS_MAX];
    unsigned char *got = NULL, *theirs = NULL;
    size_t n, gn = 0, tn = 0;
    char code[GDL_SYNC_CODE + 1] = "", key[GDL_SYNC_KEY + 1], key2[GDL_SYNC_KEY + 1] = "", err[256] = "";
    char msg[400];
    long long exp = 0, rev = 0, rev2 = 0;
    int rc;

    memset(&lus, 0, sizeof lus);
    n = gdl_lus_pack(&lus, out);

    /* A one-off code: up, then down by the code. */
    rc = gdl_sync_upload(url, out, n, code, &exp, NULL, err, sizeof err);
    if (rc == GDL_SYNC_OK)
        rc = gdl_sync_download(url, code, &got, &gn, err, sizeof err);
    if (rc == GDL_SYNC_OK && (gn != n || memcmp(got, out, n) != 0)) {
        snprintf(err, sizeof err, "the saves came back different");
        rc = GDL_SYNC_FAILED;
    }
    snprintf(msg, sizeof msg, "%s%s%s", code, code[0] ? ": " : "", rc == GDL_SYNC_OK ? "uploaded and redeemed" : err);
    line("code", rc == GDL_SYNC_OK, "%s", msg);
    free(got);
    got = NULL;

    /* A sync key: push, pull, pair, redeem the pairing, forget. */
    err[0] = 0;
    if (gdl_sync_new_key(key) != 0) {
        line("key", 0, "%s", "no system randomness for a key");
        return;
    }
    rc = gdl_sync_push(url, key, 0, out, n, &rev, &theirs, &tn, err, sizeof err);
    if (rc == GDL_SYNC_OK)
        rc = gdl_sync_pull(url, key, &got, &gn, &rev2, err, sizeof err);
    if (rc == GDL_SYNC_OK && (gn != n || memcmp(got, out, n) != 0 || rev2 != rev)) {
        snprintf(err, sizeof err, "the pull isn't the push (revision %lld, pushed %lld)", rev2, rev);
        rc = GDL_SYNC_FAILED;
    }
    if (rc == GDL_SYNC_OK)
        rc = gdl_sync_pair(url, key, code, &exp, NULL, err, sizeof err);
    if (rc == GDL_SYNC_OK)
        rc = gdl_sync_paired(url, code, key2, err, sizeof err);
    if (rc == GDL_SYNC_OK && strcmp(key, key2) != 0) {
        snprintf(err, sizeof err, "the pairing code gave another key");
        rc = GDL_SYNC_FAILED;
    }
    if (rc == GDL_SYNC_OK)
        rc = gdl_sync_forget(url, key, err, sizeof err);
    snprintf(msg, sizeof msg, "revision %lld: %s", rev,
             rc == GDL_SYNC_OK ? "pushed, pulled, paired and forgotten" : err[0] ? err : "no such key");
    line("key", rc == GDL_SYNC_OK, "%s", msg);
    free(got);
    free(theirs);
}

static void update(void)
{
    static GdlRelease rel;
    const char *feed = getenv("GDL_UPDATE_URL");
    char err[256] = "", msg[400];
    int newer = 0;

    if (!feed || !*feed) {
        printf("gdl: netcheck: update: skipped (no GDL_UPDATE_URL)\n");
        return;
    }
    if (gdl_update_fetch(gdl_update_url(feed), NULL, &rel, &newer, err, (int)sizeof err) != 0) {
        line("update", 0, "%s", err);
        return;
    }
    snprintf(msg, sizeof msg, "the feed has v%s, %s than v%s", rel.version, newer ? "newer" : "not newer",
             gdl_update_current());
    line("update", 1, "%s", msg);
}

int gdl_netcheck_run(const char *url)
{
    const char *v = gdl_update_current();
    const char *version = gdl_version_is_release(v) ? v : "0.0.0";

    printf("gdl: netcheck: against %s, version %s, platform %s\n", url, version, gdl_report_platform());
#ifdef __SWITCH__
    if (gdl_nx_sockets() != 0)
        printf("gdl: netcheck: the Switch's sockets didn't start\n");
#endif
    line("http", gdl_http_available(), "%s", gdl_http_available() ? "" : "this build has no HTTP");
    if (gdl_http_available()) {
        report(url, version);
        codes(url);
        update();
    }
    gdl_http_cleanup();
    printf("gdl: netcheck: %s\n", fails ? "FAIL" : "PASS");
    fflush(stdout);
    return fails ? 1 : 0;
}
