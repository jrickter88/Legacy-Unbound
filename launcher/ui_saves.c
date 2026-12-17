/* "Saves" (ui_saves.h): the steps and the pages, shared by the game's
 * start screen and the launcher. */
#include "ui_saves.h"

#include "ui_font.h"
#include "gdl_platform.h"

#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The launcher's theme (launcher_gui.c, ui_net.c). */
#define LINE UI_RGB(38, 40, 56)
#define CARD UI_RGB(27, 29, 42)
#define SEL UI_RGB(34, 37, 58)
#define TEXT UI_RGB(236, 230, 216)
#define TEXT2 UI_RGB(201, 195, 182)
#define MUTED UI_RGB(169, 163, 154)
#define DIM UI_RGB(120, 116, 110)
#define ACCENT UI_RGB(226, 178, 92)
#define ON_ACCENT UI_RGB(26, 20, 8)
#define GOOD UI_RGB(111, 207, 151)
#define BAD UI_RGB(229, 115, 115)
#define TITLE UI_RGB(255, 248, 234)
#define EYEBROW UI_RGB(243, 226, 184)

#define X0 56.0f
#define ROW_HIT 256
#define PICK_ROWS 7

static const char *const item_name[UI_SAVES_ITEMS] = {"Export saves",  "Import saves",   "Restore a backup",
                                                        "Upload saves",  "Download saves", "Sync"};

/* The service's alphabet (gdl_sync.h): what up and down step through. */
static const char symbols[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

/* Requests on the thread. */
enum { W_UPLOAD = 1, W_DELETE, W_DOWNLOAD, W_SYNC_NOW, W_TURN_ON, W_PAIR, W_JOIN, W_KEEP_HERE, W_KEEP_THEIRS, W_TURN_OFF };

static void entry_open(UiSaves *s, int n, int what);

void ui_saves_open(UiSaves *s, const char *user, const GdlSaveIo *io, int item)
{
    int sb = s->switch_buttons, la = s->launcher, ph = s->phone;

    ui_saves_close(s);
    memset(s, 0, sizeof *s);
    s->switch_buttons = sb;
    s->launcher = la;
    s->phone = ph;
    s->io = io;
    snprintf(s->user, sizeof s->user, "%s", user ? user : ".");
    snprintf(s->url, sizeof s->url, "%s", gdl_sync_url(gdl_setting("GDL_SYNC_URL"), gdl_setting("GDL_REPORT_URL")));
    s->step = UI_SAVES_MENU;
    if (item >= 0 && item < UI_SAVES_ITEMS) {
        s->sel = item;
        ui_saves_input(s, UI_SAVES_B_OK);
    }
}

int ui_saves_busy(const UiSaves *s)
{
    return s->thread != NULL;
}

void ui_saves_close(UiSaves *s)
{
    if (s->thread) {
        s->sync.cancel = 1;
        SDL_WaitThread((SDL_Thread *)s->thread, NULL);
        s->thread = NULL;
    }
    saves_sync_free(&s->sync);
    free(s->here);
    free(s->incoming);
    s->here = s->incoming = NULL;
}

static void done(UiSaves *s, int ok, const char *title, const char *line, const char *path)
{
    s->step = UI_SAVES_DONE;
    s->ok = ok;
    snprintf(s->done_title, sizeof s->done_title, "%s", title);
    snprintf(s->done_line, sizeof s->done_line, "%s", line ? line : "");
    snprintf(s->done_path, sizeof s->done_path, "%s", path ? path : "");
    printf("gdl: saves: %s%s%s%s%s\n", title, line && *line ? ": " : "", line ? line : "", path && *path ? ": " : "",
           path ? path : "");
    fflush(stdout);
}

static void export_saves(UiSaves *s)
{
    char path[GDL_LUS_PATH];
    GdlLus *b = (GdlLus *)malloc(sizeof *b);
    int n = b ? gdl_lus_read(s->user, b) : 0;

    free(b);
    if (!n) {
        done(s, 0, "Nothing to export", "This device has no saves yet.", NULL);
        return;
    }
    if (gdl_lus_write_saves(s->user, s->user, "saves", path, sizeof path) != 0) {
        done(s, 0, "The saves weren't exported", "The file couldn't be written. Is the storage full?", NULL);
        return;
    }
    done(s, 1, "Your saves were exported",
         s->phone ? "The file stays in the app's private folder. To move your saves, use Upload saves or Sync."
                  : "Copy this file to your other device, then choose Import saves there.",
         path);
}

static void pick_open(UiSaves *s, int restoring)
{
    char backups[GDL_LUS_PATH];
    const char *dirs[3];

    gdl_lus_backup_dir(s->user, backups, sizeof backups);
    if (restoring) {
        dirs[0] = backups;
        dirs[1] = NULL;
    } else {
        dirs[0] = s->user;
        dirs[1] = gdl_lus_downloads();
        dirs[2] = NULL;
    }
    s->restoring = restoring;
    s->nfiles = gdl_lus_list(dirs, s->files, UI_SAVES_FILES);
    s->file_sel = s->file_top = 0;
    s->step = UI_SAVES_PICK;
}

static void pick_take(UiSaves *s)
{
    int r;

    if (s->file_sel < 0 || s->file_sel >= s->nfiles)
        return;
    if (!s->here)
        s->here = (GdlLus *)malloc(sizeof *s->here);
    if (!s->incoming)
        s->incoming = (GdlLus *)malloc(sizeof *s->incoming);
    if (!s->here || !s->incoming) {
        done(s, 0, "Something went wrong", "Out of memory.", NULL);
        return;
    }
    snprintf(s->from, sizeof s->from, "%s", s->files[s->file_sel].path);
    r = gdl_lus_load(s->from, s->incoming);
    if (r != GDL_LUS_OK) {
        done(s, 0, "That file can't be used", gdl_lus_error(r), s->from);
        return;
    }
    gdl_lus_read(s->user, s->here);
    s->step = UI_SAVES_CONFIRM;
}

static void replace_all(UiSaves *s)
{
    char backup[GDL_LUS_PATH], err[400], line[700];
    const char *leaf;

    if (gdl_lus_apply(s->user, s->incoming, s->io, backup, sizeof backup, err, sizeof err) != 0) {
        done(s, 0, "Your saves weren't replaced", err, backup[0] ? backup : NULL);
        return;
    }
    leaf = strrchr(backup, '/');
    snprintf(line, sizeof line, "The saves you had are kept as %s in the backups folder: Restore a backup puts them back.",
             leaf ? leaf + 1 : backup);
    done(s, 1, s->restoring ? "The backup was restored" : "Your saves were replaced", line, NULL);
}

/* ---- online ---- */

static void sync_setup(UiSaves *s)
{
    snprintf(s->sync.url, sizeof s->sync.url, "%s", s->url);
    snprintf(s->sync.user, sizeof s->sync.user, "%s", s->user);
    snprintf(s->sync.key, sizeof s->sync.key, "%s", saves_sync_key());
    s->sync.io = s->io;
    s->sync.push_only = 0;
    s->sync.cancel = 0;
}

static int SDLCALL work_thread(void *u)
{
    UiSaves *s = (UiSaves *)u;
    SavesSync *r = &s->sync;
    int rc;

    switch (s->work) {
    case W_UPLOAD: {
        unsigned char *buf = (unsigned char *)malloc(GDL_LUS_MAX);
        GdlLus *b = (GdlLus *)malloc(sizeof *b);
        r->result = SAVES_SYNC_FAILED;
        if (!buf || !b) {
            snprintf(r->err, sizeof r->err, "Out of memory.");
        } else if (!gdl_lus_read(s->user, b)) {
            snprintf(r->err, sizeof r->err, "This device has no saves yet.");
            r->result = SAVES_SYNC_SAME;
        } else {
            size_t n = gdl_lus_pack(b, buf);
            rc = gdl_sync_upload(s->url, buf, n, s->code, &s->expires, &r->cancel, r->err, sizeof r->err);
            r->result = rc == GDL_SYNC_OK ? SAVES_SYNC_PUSHED : rc == GDL_SYNC_OFF ? SAVES_SYNC_OFF : SAVES_SYNC_FAILED;
        }
        free(buf);
        free(b);
        break;
    }
    case W_DELETE:
        rc = gdl_sync_delete(s->url, s->code, r->err, sizeof r->err);
        r->result = rc == GDL_SYNC_OK || rc == GDL_SYNC_NONE ? SAVES_SYNC_SAME : SAVES_SYNC_FAILED;
        break;
    case W_DOWNLOAD: {
        unsigned char *buf = NULL;
        size_t n = 0;
        rc = gdl_sync_download(s->url, s->entry, &buf, &n, r->err, sizeof r->err);
        r->result = SAVES_SYNC_FAILED;
        if (rc == GDL_SYNC_NONE)
            r->result = SAVES_SYNC_GONE;
        else if (rc == GDL_SYNC_OK) {
            int pr = gdl_lus_parse(buf, n, s->incoming);
            if (pr == GDL_LUS_OK) {
                gdl_lus_read(s->user, s->here);
                r->result = SAVES_SYNC_TOOK;
            } else
                snprintf(r->err, sizeof r->err, "The saves for that code can't be used (%s).", gdl_lus_error(pr));
        } else if (rc == GDL_SYNC_OFF)
            r->result = SAVES_SYNC_OFF;
        free(buf);
        break;
    }
    case W_SYNC_NOW: saves_sync_run(r); break;
    case W_TURN_ON:
        if (saves_sync_turn_on(r) == SAVES_SYNC_PUSHED &&
            gdl_sync_pair(s->url, r->key, s->code, &s->expires, &r->cancel, r->err, sizeof r->err) != GDL_SYNC_OK)
            s->code[0] = 0; /* on, but no pairing code: the key can be typed */
        break;
    case W_PAIR:
        rc = gdl_sync_pair(s->url, r->key, s->code, &s->expires, &r->cancel, r->err, sizeof r->err);
        r->result = rc == GDL_SYNC_OK ? SAVES_SYNC_SAME : rc == GDL_SYNC_NONE ? SAVES_SYNC_GONE : SAVES_SYNC_FAILED;
        break;
    case W_JOIN: saves_sync_join(r, s->entry); break;
    case W_KEEP_HERE: saves_sync_resolve(r, 1); break;
    case W_KEEP_THEIRS: saves_sync_resolve(r, 0); break;
    case W_TURN_OFF: saves_sync_turn_off(r); break;
    default: break;
    }
    s->work_done = 1;
    return 0;
}

static void work_start(UiSaves *s, int what)
{
    if (s->thread)
        return;
    s->work = what;
    s->work_from = s->step;
    s->work_done = 0;
    s->sync.cancel = 0;
    s->sync.err[0] = 0;
    if (what == W_DOWNLOAD) {
        if (!s->here)
            s->here = (GdlLus *)malloc(sizeof *s->here);
        if (!s->incoming)
            s->incoming = (GdlLus *)malloc(sizeof *s->incoming);
        if (!s->here || !s->incoming) {
            done(s, 0, "Something went wrong", "Out of memory.", NULL);
            return;
        }
    }
    s->step = UI_SAVES_WORK;
    s->thread = SDL_CreateThread(work_thread, "saves-sync", s);
    if (!s->thread) {
        s->step = s->work_from;
        done(s, 0, "Something went wrong", "The request couldn't start.", NULL);
    }
}

static void sync_done(UiSaves *s, const char *title)
{
    SavesSync *r = &s->sync;
    char line[700];

    switch (r->result) {
    case SAVES_SYNC_ASK:
        s->ask_keep = 1;
        s->step = UI_SAVES_ASK;
        return;
    case SAVES_SYNC_TOOK:
    case SAVES_SYNC_PUSHED:
    case SAVES_SYNC_SAME:
        if (r->backup[0]) {
            const char *leaf = strrchr(r->backup, '/');
            if (r->result != SAVES_SYNC_TOOK)
                snprintf(line, sizeof line, "Your saves are on the server now. The other device's set is kept as %s "
                                            "in the backups folder.",
                         leaf ? leaf + 1 : r->backup);
            else
                snprintf(line, sizeof line, "The other device's saves are here now. The ones this device had are kept "
                                            "as %s in the backups folder.",
                         leaf ? leaf + 1 : r->backup);
        } else
            snprintf(line, sizeof line, "%s", saves_sync_text(r));
        done(s, 1, title, line, NULL);
        return;
    default: done(s, 0, "The sync didn't work", saves_sync_text(r), NULL); return;
    }
}

void ui_saves_poll(UiSaves *s)
{
    SavesSync *r = &s->sync;
    char line[700];

    if (!s->thread || !s->work_done)
        return;
    SDL_WaitThread((SDL_Thread *)s->thread, NULL);
    s->thread = NULL;
    printf("gdl: saves: request %d: result %d%s%s\n", s->work, r->result, r->err[0] ? ": " : "", r->err);
    fflush(stdout);
    switch (s->work) {
    case W_UPLOAD:
        if (r->result == SAVES_SYNC_PUSHED)
            s->step = UI_SAVES_CODE;
        else if (r->result == SAVES_SYNC_SAME)
            done(s, 0, "Nothing to upload", "This device has no saves yet.", NULL);
        else
            done(s, 0, "The saves weren't uploaded", r->err, NULL);
        break;
    case W_DELETE:
        if (r->result == SAVES_SYNC_SAME)
            done(s, 1, "Deleted from the server", "The code no longer works.", NULL);
        else {
            snprintf(line, sizeof line, "%s The code stops working by itself when it expires.", r->err);
            done(s, 0, "The saves weren't deleted", line, NULL);
        }
        break;
    case W_DOWNLOAD:
        if (r->result == SAVES_SYNC_TOOK) {
            char shown[16];
            gdl_sync_shown(s->entry, shown, sizeof shown);
            snprintf(s->from, sizeof s->from, "code %s", shown);
            s->restoring = 0;
            s->step = UI_SAVES_CONFIRM;
        } else if (r->result == SAVES_SYNC_GONE) {
            s->note = "No saves for that code: check it, or it may have expired (3 days or 10 downloads).";
            s->step = UI_SAVES_ENTRY;
        } else
            done(s, 0, "The saves weren't downloaded", r->err, NULL);
        break;
    case W_TURN_ON:
        if (r->result == SAVES_SYNC_PUSHED) {
            s->step = UI_SAVES_PAIR;
        } else
            done(s, 0, "Sync wasn't turned on", saves_sync_text(r), NULL);
        break;
    case W_PAIR:
        if (r->result == SAVES_SYNC_SAME)
            s->step = UI_SAVES_PAIR;
        else if (r->result == SAVES_SYNC_GONE)
            done(s, 0, "No pairing code", "This sync key has no saves on the server yet: choose Sync now first.",
                 NULL);
        else
            done(s, 0, "No pairing code", r->err, NULL);
        break;
    case W_JOIN:
        if (r->result == SAVES_SYNC_FAILED && !r->key[0]) {
            s->note = r->err[0] ? r->err : "That didn't work.";
            s->step = UI_SAVES_ENTRY;
        } else if (r->result == SAVES_SYNC_GONE)
            done(s, 0, "Sync wasn't joined", r->err, NULL);
        else
            sync_done(s, "Sync is on");
        break;
    case W_TURN_OFF:
        if (r->result == SAVES_SYNC_SAME)
            done(s, 1, "Sync is off", "The server's copy is deleted. Your saves on this device stay as they are.",
                 NULL);
        else
            done(s, 0, "Sync is still on", r->err, NULL);
        break;
    default: sync_done(s, "Synced"); break;
    }
}

void ui_saves_open_ask(UiSaves *s, const char *user, const GdlSaveIo *io, SavesSync *r)
{
    ui_saves_open(s, user, io, -1);
    s->sync = *r;
    r->here = r->theirs = NULL;
    sync_setup(s);
    s->sync.result = SAVES_SYNC_ASK;
    s->ask_keep = 1;
    s->step = UI_SAVES_ASK;
}

static void entry_open(UiSaves *s, int n, int what)
{
    memset(s->entry, 0, sizeof s->entry);
    s->entry_n = n;
    s->entry_pos = 0;
    s->entry_for = what;
    s->note = NULL;
    s->step = UI_SAVES_ENTRY;
}

void ui_saves_type(UiSaves *s, int c)
{
    char *ch;

    if (s->step != UI_SAVES_ENTRY)
        return;
    ch = &s->entry[s->entry_pos];
    if (c == '\b') {
        if (!*ch && s->entry_pos > 0)
            ch = &s->entry[--s->entry_pos];
        *ch = 0;
        return;
    }
    c = toupper(c);
    if (c == 'O')
        c = '0';
    else if (c == 'I' || c == 'L')
        c = '1';
    if (!c || !strchr(symbols, c))
        return;
    *ch = (char)c;
    if (s->entry_pos + 1 < s->entry_n)
        s->entry_pos++;
}

static void entry_input(UiSaves *s, unsigned b)
{
    int n = (int)strlen(symbols), pos = s->entry_pos;
    char *ch = &s->entry[pos];

    if (b & (UI_SAVES_B_UP | UI_SAVES_B_DOWN)) {
        const char *at = *ch ? strchr(symbols, *ch) : NULL;
        int i = !at ? (b & UI_SAVES_B_UP ? 0 : n - 1) : ((int)(at - symbols) + (b & UI_SAVES_B_UP ? 1 : n - 1)) % n;
        *ch = symbols[i];
    }
    if ((b & UI_SAVES_B_LEFT) && pos > 0)
        s->entry_pos--;
    if ((b & UI_SAVES_B_RIGHT) && pos + 1 < s->entry_n && *ch)
        s->entry_pos++;
    if (b & UI_SAVES_B_BACK) {
        s->step = s->entry_for == W_JOIN ? UI_SAVES_SYNCPAGE : UI_SAVES_MENU;
        return;
    }
    if ((b & UI_SAVES_B_X) && s->entry_for == W_JOIN) {
        /* A pairing code, or the key typed by hand. */
        entry_open(s, s->entry_n == GDL_SYNC_CODE ? GDL_SYNC_KEY : GDL_SYNC_CODE, W_JOIN);
        return;
    }
    if (b & (UI_SAVES_B_OK | UI_SAVES_B_START)) {
        if ((int)strlen(s->entry) == s->entry_n) {
            s->note = NULL;
            if (s->entry_for == W_JOIN)
                sync_setup(s);
            work_start(s, s->entry_for);
        } else if (*ch && pos + 1 < s->entry_n)
            s->entry_pos++;
    }
}

/* The sync page's rows: off, the first two; on, the other three. */
enum { SY_TURN_ON, SY_JOIN, SY_NOW, SY_PAIR, SY_OFF };

static int sync_rows(int *rows)
{
    if (!saves_sync_key()[0]) {
        rows[0] = SY_TURN_ON;
        rows[1] = SY_JOIN;
        return 2;
    }
    rows[0] = SY_NOW;
    rows[1] = SY_PAIR;
    rows[2] = SY_OFF;
    return 3;
}

static void sync_input(UiSaves *s, unsigned b)
{
    int rows[3], n = sync_rows(rows);

    if (s->sync_sel >= n)
        s->sync_sel = 0;
    if (b & UI_SAVES_B_UP)
        s->sync_sel = (s->sync_sel + n - 1) % n;
    if (b & UI_SAVES_B_DOWN)
        s->sync_sel = (s->sync_sel + 1) % n;
    if (b & UI_SAVES_B_BACK) {
        s->step = UI_SAVES_MENU;
        return;
    }
    if (!(b & (UI_SAVES_B_OK | UI_SAVES_B_START)))
        return;
    sync_setup(s);
    switch (rows[s->sync_sel]) {
    case SY_TURN_ON: work_start(s, W_TURN_ON); break;
    case SY_JOIN: entry_open(s, GDL_SYNC_CODE, W_JOIN); break;
    case SY_NOW: work_start(s, W_SYNC_NOW); break;
    case SY_PAIR: work_start(s, W_PAIR); break;
    default: work_start(s, W_TURN_OFF); break;
    }
}

int ui_saves_input(UiSaves *s, unsigned b)
{
    switch (s->step) {
    case UI_SAVES_WORK:
        /* B stops a proof of work; a request already sent finishes. */
        if (b & UI_SAVES_B_BACK)
            s->sync.cancel = 1;
        return UI_SAVES_KEEP;
    case UI_SAVES_CODE:
        if (b & UI_SAVES_B_X)
            work_start(s, W_DELETE);
        else if (b & (UI_SAVES_B_OK | UI_SAVES_B_BACK | UI_SAVES_B_START))
            s->step = UI_SAVES_MENU;
        return UI_SAVES_KEEP;
    case UI_SAVES_ENTRY: entry_input(s, b); return UI_SAVES_KEEP;
    case UI_SAVES_SYNCPAGE: sync_input(s, b); return UI_SAVES_KEEP;
    case UI_SAVES_PAIR:
        if (b & (UI_SAVES_B_OK | UI_SAVES_B_BACK | UI_SAVES_B_START))
            s->step = UI_SAVES_SYNCPAGE;
        return UI_SAVES_KEEP;
    case UI_SAVES_ASK:
        if (b & (UI_SAVES_B_LEFT | UI_SAVES_B_RIGHT | UI_SAVES_B_UP | UI_SAVES_B_DOWN))
            s->ask_keep = !s->ask_keep;
        if (b & UI_SAVES_B_BACK) {
            /* Decide later: the next start, or Sync now, asks again. */
            s->step = UI_SAVES_MENU;
        } else if (b & (UI_SAVES_B_OK | UI_SAVES_B_START))
            work_start(s, s->ask_keep ? W_KEEP_HERE : W_KEEP_THEIRS);
        return UI_SAVES_KEEP;
    default: break;
    }
    switch (s->step) {
    case UI_SAVES_MENU:
        if (b & UI_SAVES_B_UP)
            s->sel = (s->sel + UI_SAVES_ITEMS - 1) % UI_SAVES_ITEMS;
        if (b & UI_SAVES_B_DOWN)
            s->sel = (s->sel + 1) % UI_SAVES_ITEMS;
        if (b & UI_SAVES_B_BACK)
            return UI_SAVES_CLOSE;
        if (b & (UI_SAVES_B_OK | UI_SAVES_B_START)) {
            if (s->sel == UI_SAVES_EXPORT)
                export_saves(s);
            else if (s->sel == UI_SAVES_UPLOAD)
                work_start(s, W_UPLOAD);
            else if (s->sel == UI_SAVES_DOWNLOAD)
                entry_open(s, GDL_SYNC_CODE, W_DOWNLOAD);
            else if (s->sel == UI_SAVES_SYNC) {
                s->sync_sel = 0;
                s->step = UI_SAVES_SYNCPAGE;
            } else
                pick_open(s, s->sel == UI_SAVES_RESTORE);
        }
        break;
    case UI_SAVES_PICK:
        if ((b & UI_SAVES_B_UP) && s->file_sel > 0)
            s->file_sel--;
        if ((b & UI_SAVES_B_DOWN) && s->file_sel + 1 < s->nfiles)
            s->file_sel++;
        if (s->file_sel < s->file_top)
            s->file_top = s->file_sel;
        if (s->file_sel >= s->file_top + PICK_ROWS)
            s->file_top = s->file_sel - PICK_ROWS + 1;
        if (b & UI_SAVES_B_BACK)
            s->step = UI_SAVES_MENU;
        else if (b & (UI_SAVES_B_OK | UI_SAVES_B_START))
            pick_take(s);
        break;
    case UI_SAVES_CONFIRM:
        if (b & UI_SAVES_B_BACK)
            s->step = strncmp(s->from, "code ", 5) ? UI_SAVES_PICK : UI_SAVES_MENU;
        else if (b & (UI_SAVES_B_OK | UI_SAVES_B_START))
            replace_all(s);
        break;
    default:
        if (b & (UI_SAVES_B_OK | UI_SAVES_B_BACK | UI_SAVES_B_START))
            s->step = UI_SAVES_MENU;
        break;
    }
    return UI_SAVES_KEEP;
}

int ui_saves_click(UiSaves *s, float x, float y)
{
    for (int i = s->nhits - 1; i >= 0; i--)
        if (x >= s->hits[i].x && x < s->hits[i].x + s->hits[i].w && y >= s->hits[i].y &&
            y < s->hits[i].y + s->hits[i].h) {
            int what = s->hits[i].what;
            if (what >= ROW_HIT) {
                /* A row: picked, then taken. */
                if (s->step == UI_SAVES_MENU)
                    s->sel = what - ROW_HIT;
                else if (s->step == UI_SAVES_PICK)
                    s->file_sel = what - ROW_HIT;
                else if (s->step == UI_SAVES_SYNCPAGE)
                    s->sync_sel = what - ROW_HIT;
                else if (s->step == UI_SAVES_ASK) {
                    s->ask_keep = what - ROW_HIT;
                    return UI_SAVES_KEEP;
                } else if (s->step == UI_SAVES_ENTRY) {
                    s->entry_pos = what - ROW_HIT;
                    return UI_SAVES_KEEP;
                }
                return ui_saves_input(s, UI_SAVES_B_OK);
            }
            return ui_saves_input(s, (unsigned)what);
        }
    return UI_SAVES_KEEP;
}

/* ---- drawing ---- */

static void hit(UiSaves *s, int what, float x, float y, float w, float h)
{
    if (s->nhits < UI_SAVES_MAX_HITS) {
        s->hits[s->nhits].what = what;
        s->hits[s->nhits].x = x;
        s->hits[s->nhits].y = y;
        s->hits[s->nhits].w = w;
        s->hits[s->nhits].h = h;
        s->nhits++;
    }
}

/* A pad button and what it does; in the launcher, a clickable button. */
static float pad_button(UiCanvas *c, UiSaves *s, float x, float y, int what, const char *label)
{
    const char *letter;
    float w;

    if (s->launcher) {
        int main = what == UI_SAVES_B_OK || what == UI_SAVES_B_START;
        w = ui_text_width(c, UI_BOLD, 14, label) + 40;
        ui_round_rect(c, x, y - 24, w, 34, 8, main ? ACCENT : CARD);
        ui_round_frame(c, x, y - 24, w, 34, 8, 1, LINE);
        ui_center_text(c, UI_BOLD, 14, x, y - 24, w, 34, main ? ON_ACCENT : TEXT, label);
        hit(s, what, x, y - 24, w, 34);
        return x + w + 12;
    }
    /* By position: the Xbox A's place is the Switch's B, and so on. */
    switch (what) {
    case UI_SAVES_B_OK: letter = s->switch_buttons ? "B" : "A"; break;
    case UI_SAVES_B_BACK: letter = s->switch_buttons ? "A" : "B"; break;
    case UI_SAVES_B_X: letter = s->switch_buttons ? "Y" : "X"; break;
    default: letter = s->switch_buttons ? "+" : "START"; break;
    }
    if (strlen(letter) > 1) {
        float e = ui_text(c, UI_BOLD, 13, x, y, TEXT, letter);
        return ui_text(c, UI_REGULAR, 13, e + 8, y, TEXT2, label) + 26;
    }
    ui_circle(c, x + 11, y - 5, 11, UI_RGB(52, 54, 62));
    ui_ring(c, x + 11, y - 5, 11, 1, UI_RGB(90, 93, 108));
    ui_center_text(c, UI_BOLD, 12, x, y - 16, 22, 22, TEXT, letter);
    return ui_text(c, UI_REGULAR, 13, x + 30, y, TEXT2, label) + 26;
}

static void heading(UiCanvas *c, const char *eyebrow, const char *title)
{
    ui_text_tracked(c, UI_BOLD, 13, 3, X0, 52, EYEBROW, eyebrow);
    ui_text(c, UI_DISPLAY, 30, X0, 92, TITLE, title);
}

/* A folder for a line: the user folder by name, else as it is. */
static const char *where(const UiSaves *s, const char *path, char *out, size_t n)
{
    size_t u = strlen(s->user);
    const char *dl = gdl_lus_downloads();

    if (!strncmp(path, s->user, u) && path[u] == '/')
        snprintf(out, n, "%s", strncmp(path + u + 1, "backups/", 8) ? "your user folder" : "backups");
    else if (*dl && !strncmp(path, dl, strlen(dl)))
        snprintf(out, n, "Downloads");
    else {
        /* Another folder: the folder itself. */
        char *slash;
        snprintf(out, n, "%s", path);
        if ((slash = strrchr(out, '/')) != NULL && slash != out)
            *slash = 0;
    }
    return out;
}

static void page_menu(UiCanvas *c, UiSaves *s, float w, float h)
{
    static const char *const help[UI_SAVES_ITEMS] = {
        "Writes all eight save slots to one .lus file, to copy to another device.",
        "Replaces all eight slots with a .lus file's. Your saves are backed up first.",
        "Puts back the saves an import or a sync replaced (the last ten are kept).",
        "Sends your saves to the online service for a code to type on your other device.",
        "Type the code your other device showed. Your saves are backed up first.",
        "Keeps your devices' saves in step with a sync key, each time the game starts and closes."};
    float y = 128, bw = w - 2 * X0;
    char line[GDL_LUS_PATH + 80], fit[400];

    heading(c, "SAVES", "Move your saves");
    for (int i = 0; i < UI_SAVES_ITEMS; i++) {
        int on = s->sel == i;
        char label[80];
        snprintf(label, sizeof label, "%s%s", item_name[i],
                 i == UI_SAVES_SYNC ? (saves_sync_key()[0] ? ": on" : ": off") : "");
        ui_round_rect(c, X0, y, bw, 44, 10, on ? SEL : CARD);
        ui_round_frame(c, X0, y, bw, 44, 10, on ? 2.5f : 1, on ? ACCENT : LINE);
        ui_text(c, UI_BOLD, 15, X0 + 16, y + 19, on ? TITLE : TEXT, label);
        ui_text(c, UI_REGULAR, 12, X0 + 16, y + 35, MUTED,
                i == UI_SAVES_EXPORT && s->phone ? "Writes all eight save slots to one .lus file, kept on this device." : help[i]);
        hit(s, ROW_HIT + i, X0, y, bw, 44);
        y += 50;
    }
    snprintf(line, sizeof line, "Saves and .lus files are in %s", s->user);
    ui_text(c, UI_REGULAR, 12, X0, y + 14, MUTED, ui_fit_mid(c, UI_REGULAR, 12, bw, line, fit, sizeof fit));
    if (s->phone)
        ui_text(c, UI_REGULAR, 12, X0, y + 32, MUTED,
                "On Android exported files stay in the app's private folder. To move saves, use Upload saves or Sync.");
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Select");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Back");
    }
}

static void page_pick(UiCanvas *c, UiSaves *s, float w, float h)
{
    float y = 134, bw = w - 2 * X0;
    char fit[400], tm[40], line[GDL_LUS_PATH + 80], wh[GDL_LUS_PATH];

    heading(c, s->restoring ? "RESTORE A BACKUP" : "IMPORT SAVES", s->restoring ? "Pick a backup" : "Pick a saves file");
    if (!s->nfiles) {
        const char *dl = gdl_lus_downloads();
        if (s->restoring) {
            ui_text(c, UI_REGULAR, 15, X0, y + 16, TEXT2, "No backups yet.");
            ui_text(c, UI_REGULAR, 13, X0, y + 42, MUTED,
                    "Each import keeps the saves it replaces here, so there is one after the first.");
        } else {
            ui_text(c, UI_REGULAR, 15, X0, y + 16, TEXT2, "No .lus files found.");
            if (s->phone) /* the app's private folder: nothing else can put a file there */
                snprintf(line, sizeof line, "To bring saves from another device, use Download saves or Sync.");
            else
                snprintf(line, sizeof line, "Put the file from your other device in %s%s%s.", s->user,
                         *dl ? " or " : "", *dl ? dl : "");
            ui_text(c, UI_REGULAR, 13, X0, y + 42, MUTED, ui_fit_mid(c, UI_REGULAR, 13, bw, line, fit, sizeof fit));
        }
    }
    for (int i = s->file_top; i < s->nfiles && i < s->file_top + PICK_ROWS; i++) {
        const GdlLusFile *f = &s->files[i];
        int on = s->file_sel == i;
        ui_round_rect(c, X0, y, bw, 44, 10, on ? SEL : CARD);
        ui_round_frame(c, X0, y, bw, 44, 10, on ? 2.5f : 1, on ? ACCENT : LINE);
        ui_text(c, UI_BOLD, 15, X0 + 16, y + 27, on ? TITLE : TEXT,
                ui_fit_mid(c, UI_BOLD, 15, bw * 0.55f, f->name, fit, sizeof fit));
        gdl_lus_time_text(f->time, tm, sizeof tm);
        snprintf(line, sizeof line, "%s, in %s", tm, where(s, f->path, wh, sizeof wh));
        ui_text(c, UI_REGULAR, 12, X0 + bw * 0.58f, y + 27, MUTED,
                ui_fit_mid(c, UI_REGULAR, 12, bw * 0.42f - 16, line, fit, sizeof fit));
        hit(s, ROW_HIT + i, X0, y, bw, 44);
        y += 50;
    }
    if (s->nfiles > PICK_ROWS) {
        snprintf(line, sizeof line, "%d of %d", s->file_sel + 1, s->nfiles);
        ui_text(c, UI_REGULAR, 12, w - X0 - ui_text_width(c, UI_REGULAR, 12, line), 122, MUTED, line);
    }
    {
        float x = X0;
        if (s->nfiles)
            x = pad_button(c, s, x, h - 26, UI_SAVES_B_OK, "Choose");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Back");
    }
}

/* One side of a slot's row: the character, or "Empty". */
static void slot_cell(UiCanvas *c, const GdlLus *b, int slot, float x, float y, float cw, uint32_t col)
{
    GdlLusSlotInfo in;
    char line[160], tm[40], fit[200];
    float x0 = x;

    gdl_lus_slot_info(b, slot, &in);
    if (!in.present) {
        ui_text(c, UI_REGULAR, 13, x, y, DIM, "Empty");
        return;
    }
    gdl_lus_time_text(in.time, tm, sizeof tm);
    x = ui_text(c, UI_BOLD, 13, x, y, col, in.name[0] ? in.name : "(no name)") + 8;
    snprintf(line, sizeof line, "%s, level %d", in.class_name, in.level);
    x = ui_text(c, UI_REGULAR, 13, x, y, col == TITLE ? TEXT : TEXT2, line) + 10;
    if (in.time > 0)
        ui_text(c, UI_REGULAR, 12, x, y, MUTED, ui_fit_end(c, UI_REGULAR, 12, x0 + cw - x, tm, fit, sizeof fit));
}

static void page_confirm(UiCanvas *c, UiSaves *s, float w, float h)
{
    float top = 166, rh = 29, cx1 = X0 + 70, cx2 = X0 + 70 + (w - 2 * X0 - 70) / 2, cw = (w - 2 * X0 - 70) / 2 - 12;
    char warn[400], fit[300], line[GDL_LUS_PATH + 40], wh[GDL_LUS_PATH];
    int newer = 0, changed = 0;
    size_t wn = 0;

    heading(c, s->restoring ? "RESTORE A BACKUP" : strncmp(s->from, "code ", 5) ? "IMPORT SAVES" : "DOWNLOAD SAVES",
            "Replace all your saves?");
    if (!strncmp(s->from, "code ", 5))
        snprintf(line, sizeof line, "Downloaded with %s", s->from);
    else
        snprintf(line, sizeof line, "From %s, in %s", strrchr(s->from, '/') ? strrchr(s->from, '/') + 1 : s->from,
                 where(s, s->from, wh, sizeof wh));
    ui_text(c, UI_REGULAR, 13, X0, 136, TEXT2, ui_fit_mid(c, UI_REGULAR, 13, w - 2 * X0, line, fit, sizeof fit));
    ui_text(c, UI_BOLD, 12, X0, top - 8, MUTED, "SLOT");
    ui_text(c, UI_BOLD, 12, cx1, top - 8, MUTED, "THIS DEVICE");
    ui_text(c, UI_BOLD, 12, cx2, top - 8, MUTED, "INCOMING");
    warn[0] = 0;
    for (int i = 0; i < GDL_CHAR_SLOTS; i++) {
        float y = top + (float)i * rh;
        int diff = gdl_lus_slot_differs(s->here, s->incoming, i);
        char num[8];
        changed += diff;
        ui_round_rect(c, X0, y, w - 2 * X0, rh - 3, 6, diff ? SEL : CARD);
        if (diff)
            ui_round_rect(c, X0, y, 4, rh - 3, 2, ACCENT);
        snprintf(num, sizeof num, "%d", i + 1);
        ui_text(c, UI_BOLD, 13, X0 + 16, y + 18, diff ? ACCENT : MUTED, num);
        slot_cell(c, s->here, i, cx1, y + 18, cw, TEXT);
        if (diff)
            slot_cell(c, s->incoming, i, cx2, y + 18, cw, TITLE);
        else
            ui_text(c, UI_REGULAR, 13, cx2, y + 18, DIM, s->here->present[i] ? "The same" : "Empty");
        /* The save here was made after the one coming in: say so. */
        if (diff && s->here->present[i] &&
            (!s->incoming->present[i] || s->here->time[i] > s->incoming->time[i])) {
            newer++;
            if (wn < sizeof warn - 64)
                wn += (size_t)snprintf(warn + wn, sizeof warn - wn, "%sSlot %d on this device is %s.", wn ? " " : "",
                                       i + 1, s->incoming->present[i] ? "newer" : "a save the file doesn't have");
        }
    }
    {
        float y = top + 8 * rh + 18;
        if (newer)
            ui_text(c, UI_BOLD, 13, X0, y, BAD, ui_fit_end(c, UI_BOLD, 13, w - 2 * X0, warn, fit, sizeof fit));
        else if (!changed)
            ui_text(c, UI_REGULAR, 13, X0, y, TEXT2, "The file holds the same saves as this device.");
        ui_text(c, UI_REGULAR, 12, X0, y + 20, MUTED,
                "Every slot becomes the file's, empty ones too. Your saves now are kept in backups first.");
    }
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Replace all");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Cancel");
    }
}

static void page_done(UiCanvas *c, UiSaves *s, float w, float h)
{
    float y = 150;
    char fit[700];

    heading(c, "SAVES", s->done_title);
    y += ui_text_wrap(c, UI_REGULAR, 15, X0, y, w - 2 * X0, 22, s->ok ? TEXT2 : BAD, s->done_line);
    if (s->done_path[0]) {
        ui_text(c, UI_BOLD, 14, X0, y + 16, TEXT, ui_fit_mid(c, UI_BOLD, 14, w - 2 * X0, s->done_path, fit, sizeof fit));
    }
    pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Done");
}

/* A code in big boxes, XXXX-XXXX; the cursor's box when entry. */
static void code_boxes(UiCanvas *c, UiSaves *s, const char *code, int n, float y, int entry)
{
    float bw = n > GDL_SYNC_CODE ? 34.0f : 60.0f, bh = n > GDL_SYNC_CODE ? 48.0f : 72.0f, gap = n > GDL_SYNC_CODE ? 5.0f : 10.0f;
    float x = X0, fs = n > GDL_SYNC_CODE ? 26.0f : 38.0f;
    int group = n > GDL_SYNC_CODE ? 5 : 4;

    for (int i = 0; i < n; i++) {
        int on = entry && i == s->entry_pos;
        char ch[2] = {code[i], 0};
        if (i && i % group == 0) {
            ui_rect(c, x + 2, y + bh / 2 - 1, gap + 6, 3, MUTED);
            x += gap + 10;
        }
        ui_round_rect(c, x, y, bw, bh, 8, on ? SEL : CARD);
        ui_round_frame(c, x, y, bw, bh, 8, on ? 2.5f : 1, on ? ACCENT : LINE);
        if (ch[0])
            ui_center_text(c, UI_BOLD, fs, x, y, bw, bh, TITLE, ch);
        else if (on && (int)(s->t * 2.0) % 2)
            ui_rect(c, x + bw / 4, y + bh - 14, bw / 2, 3, ACCENT);
        if (entry)
            hit(s, ROW_HIT + i, x, y, bw, bh);
        x += bw + gap;
    }
}

static void expiry_text(long long t, char *out, size_t n)
{
    char tm[40];
    gdl_lus_time_text((int64_t)t, tm, sizeof tm);
    snprintf(out, n, "%s", tm);
}

static const char *work_title(int w)
{
    switch (w) {
    case W_UPLOAD: return "Uploading your saves";
    case W_DELETE: return "Deleting from the server";
    case W_DOWNLOAD: return "Downloading the saves";
    case W_TURN_ON: return "Turning on sync";
    case W_PAIR: return "Asking for a pairing code";
    case W_JOIN: return "Joining sync";
    case W_TURN_OFF: return "Turning off sync";
    default: return "Syncing";
    }
}

static void page_work(UiCanvas *c, UiSaves *s, float w, float h)
{
    char dots[4] = "...";
    (void)w;
    dots[((int)(s->t * 3.0)) % 3 + 1] = 0;
    heading(c, s->work == W_UPLOAD || s->work == W_DELETE ? "UPLOAD SAVES"
               : s->work == W_DOWNLOAD                   ? "DOWNLOAD SAVES"
                                                         : "SYNC",
            work_title(s->work));
    ui_text(c, UI_REGULAR, 15, X0, 160, TEXT2, dots);
    ui_text(c, UI_REGULAR, 13, X0, 190, MUTED, "This takes a few seconds.");
    if (s->work == W_UPLOAD || s->work == W_PAIR || s->work == W_TURN_ON)
        pad_button(c, s, X0, h - 26, UI_SAVES_B_BACK, "Cancel");
}

static void page_code(UiCanvas *c, UiSaves *s, float w, float h)
{
    char shown[16], line[400], when[60];
    float y;

    gdl_sync_shown(s->code, shown, sizeof shown);
    heading(c, "UPLOAD SAVES", "Your code");
    code_boxes(c, s, s->code, GDL_SYNC_CODE, 136, 0);
    y = 136 + 72 + 36;
    snprintf(line, sizeof line,
             "Your code is %s. Type it on your other device within 3 days. Anyone with the code can download these "
             "saves.",
             shown);
    y += ui_text_wrap(c, UI_REGULAR, 15, X0, y, w - 2 * X0, 22, TEXT2, line);
    expiry_text(s->expires, when, sizeof when);
    snprintf(line, sizeof line, "It works until %s or for 10 downloads, whichever comes first. On the other device: "
                                "Saves > Download saves.",
             when);
    ui_text_wrap(c, UI_REGULAR, 13, X0, y + 12, w - 2 * X0, 20, MUTED, line);
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Done");
        pad_button(c, s, x, h - 26, UI_SAVES_B_X, "Delete from server");
    }
}

static void page_entry(UiCanvas *c, UiSaves *s, float w, float h)
{
    int join = s->entry_for == W_JOIN, key = s->entry_n == GDL_SYNC_KEY;
    float y = 160;
    char fit[300];

    heading(c, join ? "JOIN SYNC" : "DOWNLOAD SAVES",
            key ? "Type the sync key" : join ? "Enter the pairing code" : "Enter the code");
    ui_text(c, UI_REGULAR, 15, X0, 136, TEXT2,
            key    ? "The 20 letters and numbers from Saves > Sync on your other device."
            : join ? "The code your other device shows under Saves > Sync > Pair another device."
                   : "The code your other device showed after Upload saves.");
    code_boxes(c, s, s->entry, s->entry_n, y, 1);
    y += (key ? 48 : 72) + 30;
    ui_text(c, UI_REGULAR, 13, X0, y, MUTED,
            "Type it, or pick each letter with up and down and move with left and right.");
    if (s->note && *s->note)
        ui_text(c, UI_REGULAR, 13, X0, y + 24, BAD, ui_fit_end(c, UI_REGULAR, 13, w - 2 * X0, s->note, fit, sizeof fit));
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, join ? "Join" : "Download");
        if (join)
            x = pad_button(c, s, x, h - 26, UI_SAVES_B_X, key ? "Type a pairing code" : "Type the key instead");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Back");
    }
}

static void page_sync(UiCanvas *c, UiSaves *s, float w, float h)
{
    static const char *const name[] = {"Turn on sync", "Join sync", "Sync now", "Pair another device",
                                       "Turn off sync"};
    static const char *const help[] = {
        "Makes a sync key for this device's saves and shows a code to pair your other device.",
        "Type the pairing code your other device shows (or its sync key).",
        "Pulls the other device's changes, or pushes this device's.",
        "Shows a code, good for 10 minutes, to type on your other device.",
        "Deletes the server's copy. The saves on each device stay as they are."};
    int rows[3], n = sync_rows(rows);
    float y = 150, bw = w - 2 * X0;
    const char *key = saves_sync_key();

    heading(c, "SYNC", key[0] ? "Sync is on" : "Sync is off");
    if (key[0]) {
        char shown[32], line[160];
        gdl_sync_shown(key, shown, sizeof shown);
        snprintf(line, sizeof line, "Sync key %s", shown);
        ui_text(c, UI_REGULAR, 13, X0, 136, TEXT2,
                "Your saves are pulled when the game starts and pushed when it closes.");
        ui_text(c, UI_BOLD, 13, X0, 156, TEXT, line);
        ui_text(c, UI_REGULAR, 12, X0 + ui_text_width(c, UI_BOLD, 13, line) + 12, 156, MUTED,
                "Anyone with it can read and replace your saves.");
        y = 176;
    } else
        ui_text(c, UI_REGULAR, 13, X0, 136, TEXT2,
                "With a sync key, your devices keep the same saves, each time the game starts and closes.");
    if (s->sync_sel >= n)
        s->sync_sel = 0;
    for (int i = 0; i < n; i++) {
        int on = s->sync_sel == i;
        ui_round_rect(c, X0, y, bw, 52, 10, on ? SEL : CARD);
        ui_round_frame(c, X0, y, bw, 52, 10, on ? 2.5f : 1, on ? ACCENT : LINE);
        ui_text(c, UI_BOLD, 16, X0 + 16, y + 22, on ? TITLE : TEXT, name[rows[i]]);
        ui_text(c, UI_REGULAR, 12, X0 + 16, y + 41, MUTED, help[rows[i]]);
        hit(s, ROW_HIT + i, X0, y, bw, 52);
        y += 60;
    }
    ui_text(c, UI_REGULAR, 12, X0, y + 14, MUTED,
            "If both devices changed the saves, you pick which to keep; the other set goes to backups.");
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Select");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Back");
    }
}

static void page_pair(UiCanvas *c, UiSaves *s, float w, float h)
{
    char line[300], shown[32];
    float y = 136;

    heading(c, "SYNC", "Pair your other device");
    if (s->code[0]) {
        code_boxes(c, s, s->code, GDL_SYNC_CODE, y, 0);
        y += 72 + 34;
        y += ui_text_wrap(c, UI_REGULAR, 15, X0, y, w - 2 * X0, 22, TEXT2,
                          "On your other device, choose Saves > Sync > Join sync and type this code within 10 "
                          "minutes. It works once.");
    } else {
        y += 20;
        y += ui_text_wrap(c, UI_REGULAR, 15, X0, y, w - 2 * X0, 22, TEXT2,
                          "Sync is on, but no pairing code came. Type the sync key on your other device instead.");
    }
    gdl_sync_shown(s->sync.key[0] ? s->sync.key : saves_sync_key(), shown, sizeof shown);
    snprintf(line, sizeof line, "Or type the sync key there (Join sync, then Type the key instead): %s", shown);
    ui_text_wrap(c, UI_REGULAR, 13, X0, y + 12, w - 2 * X0, 20, MUTED, line);
    pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Done");
}

static void page_ask(UiCanvas *c, UiSaves *s, float w, float h)
{
    float top = 164, rh = 26, cx1 = X0 + 70, cx2 = X0 + 70 + (w - 2 * X0 - 70) / 2, cw = (w - 2 * X0 - 70) / 2 - 12;
    const GdlLus *a = s->sync.here, *b = s->sync.theirs;
    float bw = (w - 2 * X0 - 16) / 2, by;

    heading(c, "SYNC", "Which saves do you keep?");
    ui_text(c, UI_REGULAR, 13, X0, 132, TEXT2,
            "Both devices changed these saves since they last synced. Pick one set: the other is kept in backups.");
    ui_text(c, UI_BOLD, 12, X0, top - 6, MUTED, "SLOT");
    ui_text(c, UI_BOLD, 12, cx1, top - 6, MUTED, "THIS DEVICE");
    ui_text(c, UI_BOLD, 12, cx2, top - 6, MUTED, "OTHER DEVICE");
    for (int i = 0; i < GDL_CHAR_SLOTS && a && b; i++) {
        float y = top + (float)i * rh;
        int diff = gdl_lus_slot_differs(a, b, i);
        char num[8];
        ui_round_rect(c, X0, y, w - 2 * X0, rh - 3, 6, diff ? SEL : CARD);
        if (diff)
            ui_round_rect(c, X0, y, 4, rh - 3, 2, ACCENT);
        snprintf(num, sizeof num, "%d", i + 1);
        ui_text(c, UI_BOLD, 13, X0 + 16, y + 17, diff ? ACCENT : MUTED, num);
        slot_cell(c, a, i, cx1, y + 17, cw, s->ask_keep ? TITLE : TEXT);
        if (diff)
            slot_cell(c, b, i, cx2, y + 17, cw, s->ask_keep ? TEXT : TITLE);
        else
            ui_text(c, UI_REGULAR, 13, cx2, y + 17, DIM, a->present[i] ? "The same" : "Empty");
    }
    by = top + 8 * rh + 8;
    for (int k = 0; k < 2; k++) {
        int on = s->ask_keep == (k == 0);
        float x = X0 + (float)k * (bw + 16);
        ui_round_rect(c, x, by, bw, 40, 10, on ? SEL : CARD);
        ui_round_frame(c, x, by, bw, 40, 10, on ? 2.5f : 1, on ? ACCENT : LINE);
        ui_center_text(c, UI_BOLD, 15, x, by, bw, 40, on ? TITLE : TEXT,
                       k == 0 ? "Keep this device's" : "Use the other device's");
        hit(s, ROW_HIT + (k == 0 ? 1 : 0), x, by, bw, 40);
    }
    {
        float x = pad_button(c, s, X0, h - 26, UI_SAVES_B_OK, "Choose");
        pad_button(c, s, x, h - 26, UI_SAVES_B_BACK, "Decide later");
    }
}

void ui_saves_draw(UiCanvas *c, const UiSaves *cs, float w, float h)
{
    UiSaves *s = (UiSaves *)cs; /* the hit list is the draw's output */

    s->nhits = 0;
    ui_rect(c, 0, 0, w, h, UI_RGB(18, 19, 28));
    ui_rect(c, 0, 112, w, 1, LINE);
    switch (s->step) {
    case UI_SAVES_MENU: page_menu(c, s, w, h); break;
    case UI_SAVES_PICK: page_pick(c, s, w, h); break;
    case UI_SAVES_WORK: page_work(c, s, w, h); break;
    case UI_SAVES_CODE: page_code(c, s, w, h); break;
    case UI_SAVES_ENTRY: page_entry(c, s, w, h); break;
    case UI_SAVES_SYNCPAGE: page_sync(c, s, w, h); break;
    case UI_SAVES_PAIR: page_pair(c, s, w, h); break;
    case UI_SAVES_ASK:
        if (s->sync.here && s->sync.theirs) {
            page_ask(c, s, w, h);
            break;
        }
        page_done(c, s, w, h);
        break;
    case UI_SAVES_CONFIRM:
        if (s->here && s->incoming) {
            page_confirm(c, s, w, h);
            break;
        }
        /* fall through */
    default: page_done(c, s, w, h); break;
    }
}

/* ---- screenshots ---- */

static void sample_body(unsigned char *b, const char *name, int cls, int32_t exp)
{
    memset(b, 0, GDL_CHAR_SIZE);
    memcpy(b, name, strlen(name));
    b[8] = (unsigned char)cls;
    b[0x10 + cls * 0x18] = (unsigned char)exp;
    b[0x10 + cls * 0x18 + 1] = (unsigned char)(exp >> 8);
    b[0x10 + cls * 0x18 + 2] = (unsigned char)(exp >> 16);
}

void ui_saves_sample(UiSaves *s, int step)
{
    static const char *const names[] = {"ARWEN", "BRUNO", "CASS", "DUNK"};
    int64_t t0 = 1797000000;

    ui_saves_close(s);
    s->step = step;
    snprintf(s->user, sizeof s->user, "%s", "%APPDATA%/gdl-port/gdl");
    if (step == UI_SAVES_PICK) {
        for (int i = 0; i < 3; i++) {
            GdlLusFile *f = &s->files[i];
            snprintf(f->path, sizeof f->path, "%s/saves-2026121%d-18050%d.lus", i == 2 ? "D:/Downloads" : s->user,
                     9 - i, i);
            f->name = strrchr(f->path, '/') + 1;
            f->time = t0 - i * 86400;
        }
        s->nfiles = 3;
        return;
    }
    if (step == UI_SAVES_CODE || step == UI_SAVES_PAIR) {
        snprintf(s->code, sizeof s->code, "%s", step == UI_SAVES_CODE ? "K7QM3XRA" : "M4TR9WQ2");
        snprintf(s->sync.key, sizeof s->sync.key, "%s", "8D2KXQ7MNP4RT0VW3YZ6");
        s->expires = t0 + 3 * 86400;
        return;
    }
    if (step == UI_SAVES_ENTRY) {
        entry_open(s, GDL_SYNC_CODE, W_DOWNLOAD);
        memcpy(s->entry, "K7QM3", 5);
        s->entry_pos = 5;
        return;
    }
    if (step == UI_SAVES_SYNCPAGE || step == UI_SAVES_WORK) {
        s->work = W_UPLOAD;
        return;
    }
    if (step == UI_SAVES_DONE) {
        done(s, 1, "Your saves were replaced",
             "The saves you had are kept as saves-20261210-180501.lus in the backups folder: Restore a backup puts "
             "them back.",
             NULL);
        return;
    }
    s->here = (GdlLus *)calloc(1, sizeof *s->here);
    s->incoming = (GdlLus *)calloc(1, sizeof *s->incoming);
    if (!s->here || !s->incoming)
        return;
    snprintf(s->from, sizeof s->from, "%s/saves-20261209-180500.lus", s->user);
    for (int i = 0; i < 4; i++) {
        sample_body(s->here->body[i], names[i], i * 2, 40000 * (i + 1));
        s->here->present[i] = 1;
        s->here->time[i] = t0 - 3600 * (i + 1);
        memcpy(s->incoming->body[i], s->here->body[i], GDL_CHAR_SIZE);
        s->incoming->present[i] = 1;
        s->incoming->time[i] = s->here->time[i];
    }
    /* Slot 2 played further elsewhere; slot 3 newer here; slot 6 new. */
    sample_body(s->incoming->body[1], "BRUNO", 2, 260000);
    s->incoming->time[1] = t0;
    sample_body(s->incoming->body[2], "CASS", 4, 30000);
    s->incoming->time[2] = t0 - 86400 * 2;
    sample_body(s->incoming->body[5], "ELFIE", 6, 90000);
    s->incoming->present[5] = 1;
    s->incoming->time[5] = t0 - 600;
    if (step == UI_SAVES_ASK) {
        s->sync.here = s->here;
        s->sync.theirs = s->incoming;
        s->here = s->incoming = NULL;
        s->ask_keep = 1;
    }
}
