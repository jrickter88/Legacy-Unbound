/* "Report a problem" (ui_report.h): the steps, the send on a thread and
 * the pages, shared by the game's start screen and the launcher. */
#include "ui_report.h"

#include "ui_font.h"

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
#define GOOD UI_RGB(111, 207, 151)
#define BAD UI_RGB(229, 115, 115)
#define TITLE UI_RGB(255, 248, 234)
#define EYEBROW UI_RGB(243, 226, 184)

#define X0 56.0f

static size_t chars(const char *s)
{
    size_t n = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0) != 0x80)
            n++;
    return n;
}

void ui_report_open(UiReport *s, const char *const *dirs, const char *log, const char *gpu, const char *save_dir,
                    const char *url, int from_crash)
{
    int sb = s->switch_buttons, kb = s->keyboard, deck = s->deck, la = s->launcher, skb = s->screen_kb;
    FILE *f;

    memset(s, 0, sizeof *s);
    s->switch_buttons = sb;
    s->keyboard = kb;
    s->screen_kb = skb;
    s->deck = deck;
    s->launcher = la;
    s->from_crash = from_crash;
    s->step = from_crash ? UI_REP_CRASH_ASK : UI_REP_TYPE;
    snprintf(s->save_dir, sizeof s->save_dir, "%s", save_dir ? save_dir : ".");
    snprintf(s->send_url, sizeof s->send_url, "%s", url ? url : "");
    gdl_report_init(&s->rep, NULL, gpu);
    /* GDL_LOG's file, whatever it's called, goes as gdl.log. */
    if (log && *log && (f = fopen(log, "rb")) != NULL) {
        size_t cap = 4u << 20, n;
        char *buf = (char *)malloc(cap);
        if (buf) {
            /* Only the end is kept: read the last 4 MB. */
            if (fseek(f, 0, SEEK_END) == 0) {
                long len = ftell(f);
                fseek(f, len > (long)cap ? len - (long)cap : 0, SEEK_SET);
            }
            n = fread(buf, 1, cap, f);
            gdl_report_add(&s->rep, "gdl.log", buf, n);
            free(buf);
        }
        fclose(f);
    }
    gdl_report_collect(&s->rep, dirs);
    /* Tests: GDL_REPORT_FILL=<n> starts with n characters typed, for the
     * description's limit on a console where typing 2,000 is slow. */
    {
        const char *fill = getenv("GDL_REPORT_FILL");
        int n = fill ? atoi(fill) : 0;
        if (n > 0) {
            char *t = (char *)malloc((size_t)n + 1);
            if (t) {
                for (int i = 0; i < n; i++)
                    t[i] = (char)('0' + i % 10);
                t[n] = 0;
                ui_report_set_text(s, t);
                free(t);
            }
        }
    }
}

void ui_report_close(UiReport *s)
{
    if (s->thread) {
        s->cancel = 1;
        SDL_WaitThread(s->thread, NULL);
        s->thread = NULL;
    }
    gdl_report_free(&s->rep);
}

void ui_report_type(UiReport *s, const char *utf8)
{
    size_t have = chars(s->text), n = strlen(s->text);

    for (; *utf8; utf8++) {
        unsigned char c = (unsigned char)*utf8;
        int start = (c & 0xC0) != 0x80;
        if (start && have >= GDL_REPORT_DESC_MAX)
            break;
        if (n + 1 >= sizeof s->text)
            break;
        if (c < 0x20 && c != '\n')
            continue;
        s->text[n++] = (char)c;
        have += start;
    }
    /* Never end inside a character. */
    while (n > 0 && ((unsigned char)s->text[n - 1] & 0x80)) {
        size_t k = n;
        while (k > 0 && ((unsigned char)s->text[k - 1] & 0xC0) == 0x80)
            k--;
        if (k == 0)
            break;
        {
            unsigned char lead = (unsigned char)s->text[k - 1];
            size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (n - (k - 1) >= need)
                break;
            n = k - 1;
        }
    }
    s->text[n] = 0;
}

void ui_report_backspace(UiReport *s)
{
    size_t n = strlen(s->text);

    while (n > 0 && ((unsigned char)s->text[n - 1] & 0xC0) == 0x80)
        n--;
    if (n > 0)
        n--;
    s->text[n] = 0;
}

void ui_report_set_text(UiReport *s, const char *utf8)
{
    s->text[0] = 0;
    ui_report_type(s, utf8 ? utf8 : "");
}

/* The send: packed, sent, else saved. */
static int SDLCALL send_thread(void *u)
{
    UiReport *s = (UiReport *)u;
    unsigned char *b = NULL;
    size_t n = 0;
    int r;

    gdl_report_set_description(&s->rep, s->text);
    if (gdl_report_pack(&s->rep, &b, &n) != 0) {
        snprintf(s->err, sizeof s->err, "The report couldn't be put together.");
        s->result = GDL_REPORT_FAILED;
        s->done = 1;
        return 0;
    }
    r = gdl_report_send(s->send_url, b, n, s->code, sizeof s->code, &s->cancel, s->err, sizeof s->err);
    if (r != GDL_REPORT_SENT && gdl_report_save(b, n, s->save_dir, s->saved, sizeof s->saved) != 0)
        s->saved[0] = 0;
    free(b);
    s->result = r;
    s->done = 1;
    return 0;
}

static void links(UiReport *s)
{
    gdl_report_issue_url(s->url_full, sizeof s->url_full, s->code, s->rep.platform, s->rep.version, s->text,
                         s->from_crash);
    gdl_report_issue_url(s->url_qr, sizeof s->url_qr, s->code, s->rep.platform, s->rep.version, NULL,
                         s->from_crash);
    s->qr_size = gdl_report_qr(s->url_qr, s->qr);
}

void ui_report_poll(UiReport *s)
{
    if (s->step != UI_REP_SENDING || !s->done)
        return;
    if (s->thread) {
        SDL_WaitThread(s->thread, NULL);
        s->thread = NULL;
    }
    if (s->result == GDL_REPORT_SENT) {
        links(s);
        printf("gdl: report sent: %s (%u characters; proof of work %.2f s, %llu hashes)%s%s\n", s->code,
               (unsigned)chars(s->text), gdl_report_pow_seconds, gdl_report_pow_tries,
               s->github ? "; issue form " : "", s->github ? s->url_qr : "");
        s->step = UI_REP_SENT;
    } else {
        printf("gdl: report not sent (%s)%s%s\n", s->err, s->saved[0] ? "; saved as " : "",
               s->saved[0] ? s->saved : "");
        s->step = UI_REP_SAVED;
    }
    fflush(stdout);
}

int ui_report_input(UiReport *s, unsigned b)
{
    switch (s->step) {
    case UI_REP_CRASH_ASK:
        if (b & (UI_REP_B_OK | UI_REP_B_START))
            s->step = UI_REP_TYPE;
        else if (b & UI_REP_B_BACK)
            return UI_REP_CLOSE;
        break;
    case UI_REP_TYPE:
        if (b & UI_REP_B_START) {
            s->step = UI_REP_CONFIRM;
            s->choice = 0;
        } else if (b & UI_REP_B_BACK) {
            return UI_REP_CLOSE;
        } else if ((b & UI_REP_B_OK) && !s->keyboard) {
            return UI_REP_KEYBOARD;
        }
        break;
    case UI_REP_CONFIRM:
        if (b & (UI_REP_B_UP | UI_REP_B_LEFT))
            s->choice = 0;
        if (b & (UI_REP_B_DOWN | UI_REP_B_RIGHT))
            s->choice = 1;
        if (b & UI_REP_B_BACK) {
            s->step = UI_REP_TYPE;
        } else if (b & (UI_REP_B_OK | UI_REP_B_START)) {
            s->github = s->choice == 0;
            s->done = 0;
            s->cancel = 0;
            s->step = UI_REP_SENDING;
            s->thread = SDL_CreateThread(send_thread, "report", s);
            if (!s->thread)
                send_thread(s);
        }
        break;
    case UI_REP_SENDING:
        break;
    case UI_REP_SENT:
        if ((b & UI_REP_B_X) && s->github && s->url_full[0])
            return UI_REP_OPEN_URL;
        if (b & (UI_REP_B_OK | UI_REP_B_BACK | UI_REP_B_START))
            return UI_REP_CLOSE;
        break;
    default:
        if (b & (UI_REP_B_OK | UI_REP_B_BACK | UI_REP_B_START))
            return UI_REP_CLOSE;
        break;
    }
    return UI_REP_KEEP;
}

int ui_report_click(UiReport *s, float x, float y)
{
    for (int i = 0; i < s->nhits; i++)
        if (x >= s->hits[i].x && x < s->hits[i].x + s->hits[i].w && y >= s->hits[i].y &&
            y < s->hits[i].y + s->hits[i].h) {
            if (s->step == UI_REP_CONFIRM && (s->hits[i].what & (UI_REP_B_UP | UI_REP_B_DOWN))) {
                s->choice = s->hits[i].what & UI_REP_B_UP ? 0 : 1;
                return ui_report_input(s, UI_REP_B_OK);
            }
            return ui_report_input(s, (unsigned)s->hits[i].what);
        }
    return UI_REP_KEEP;
}

/* ---- drawing ---- */

static void hit(UiReport *s, int what, float x, float y, float w, float h)
{
    if (s->nhits < UI_REP_MAX_HITS) {
        s->hits[s->nhits].what = what;
        s->hits[s->nhits].x = x;
        s->hits[s->nhits].y = y;
        s->hits[s->nhits].w = w;
        s->hits[s->nhits].h = h;
        s->nhits++;
    }
}

/* A pad button and what it does; in the launcher, a clickable button. */
static float pad_button(UiCanvas *c, UiReport *s, float x, float y, int what, const char *label)
{
    const char *letter;
    float w;

    if (s->launcher) {
        w = ui_text_width(c, UI_BOLD, 14, label) + 40;
        ui_round_rect(c, x, y - 24, w, 34, 8, what == UI_REP_B_OK || what == UI_REP_B_START ? ACCENT : CARD);
        ui_round_frame(c, x, y - 24, w, 34, 8, 1, LINE);
        ui_center_text(c, UI_BOLD, 14, x, y - 24, w, 34,
                       what == UI_REP_B_OK || what == UI_REP_B_START ? UI_RGB(26, 20, 8) : TEXT, label);
        hit(s, what, x, y - 24, w, 34);
        return x + w + 12;
    }
    /* By position: the Xbox A's place is the Switch's B, and so on. */
    switch (what) {
    case UI_REP_B_OK: letter = s->switch_buttons ? "B" : "A"; break;
    case UI_REP_B_BACK: letter = s->switch_buttons ? "A" : "B"; break;
    case UI_REP_B_X: letter = s->switch_buttons ? "Y" : "X"; break;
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

static void size_text(size_t n, char *out, size_t sz)
{
    if (n >= (1u << 20))
        snprintf(out, sz, "%.1f MB", (double)n / (1 << 20));
    else if (n >= 1024)
        snprintf(out, sz, "%.0f KB", (double)n / 1024);
    else
        snprintf(out, sz, "%u bytes", (unsigned)n);
}

/* s word-wrapped in w at line height lh, breaking inside a word too long
 * for a line (ui_text_wrap keeps a word whole, so 2,000 characters with no
 * space ran off the box on the Switch); new lines kept. Drawn when draw,
 * else only measured. Returns the height used. */
static float wrap_text(UiCanvas *c, float size, float x, float y, float w, float lh, uint32_t color, const char *s,
                       int draw)
{
    char line[GDL_REPORT_DESC_MAX * 4 + 8];
    size_t n = 0, brk = 0; /* the line so far, and its last space (0 none) */
    float lw = 0, at_brk = 0;
    int lines = 0;

    while (1) {
        unsigned char ch = (unsigned char)*s;
        size_t l = !ch ? 0 : ch < 0x80 ? 1 : ch >= 0xF0 ? 4 : ch >= 0xE0 ? 3 : 2;
        char one[5];
        float cw;
        if (!ch || ch == '\n') {
            line[n] = 0;
            if (draw)
                ui_text(c, UI_REGULAR, size, x, y + (float)lines * lh, color, line);
            lines++;
            if (!ch)
                break;
            s++;
            n = brk = 0;
            lw = 0;
            continue;
        }
        memcpy(one, s, l);
        one[l] = 0;
        cw = ui_text_width(c, UI_REGULAR, size, one);
        if (lw + cw > w && n > 0) {
            /* Break at the last space, else here. */
            size_t cut = brk ? brk : n;
            char rest[GDL_REPORT_DESC_MAX * 4 + 8];
            size_t rn = n - cut - (brk ? 1 : 0);
            memcpy(rest, line + n - rn, rn);
            line[cut] = 0;
            if (draw)
                ui_text(c, UI_REGULAR, size, x, y + (float)lines * lh, color, line);
            lines++;
            memcpy(line, rest, rn);
            n = rn;
            line[n] = 0;
            lw = brk ? lw - at_brk : 0;
            brk = 0;
        }
        if (ch == ' ') {
            brk = n;
            at_brk = lw + cw;
        }
        memcpy(line + n, s, l);
        n += l;
        lw += cw;
        s += l;
    }
    return (float)lines * lh;
}

static void page_type(UiCanvas *c, UiReport *s, float w, float h)
{
    float bx = X0, by = 120, bw = w - 2 * X0, bh = h - by - 110, th;
    char count[64], shown[GDL_REPORT_DESC_MAX * 4 + 8];
    /* With an on-screen keyboard the cursor shows only while it is up, so
     * an empty box keeps its line steady. */
    int blink = (!s->screen_kb || s->typing) && (int)(s->t * 2.0) % 2;

    heading(c, "REPORT A PROBLEM", "What happened?");
    ui_round_rect(c, bx, by, bw, bh, 10, CARD);
    ui_round_frame(c, bx, by, bw, bh, 10, 2, ACCENT);
    snprintf(shown, sizeof shown, "%s%s", s->text, blink ? "|" : " ");
    if (!s->text[0] && !blink)
        snprintf(shown, sizeof shown, "%s",
                 s->keyboard || s->typing ? "What you were doing, and what went wrong."
                 : s->screen_kb           ? "Tap here or press the button below to type."
                                          : "Press the button below to type.");
    /* The end stays in view: measured first. */
    th = wrap_text(c, 16, 0, 0, bw - 32, 22, 0, shown, 0);
    ui_clip(c, bx + 2, by + 2, bw - 4, bh - 4);
    wrap_text(c, 16, bx + 16, th > bh - 32 ? by + bh - 10 - th + 16 : by + 30, bw - 32, 22,
              s->text[0] ? TEXT : MUTED, shown, 1);
    ui_unclip(c);
    snprintf(count, sizeof count, "%u / %d", (unsigned)chars(s->text), GDL_REPORT_DESC_MAX);
    ui_text(c, UI_REGULAR, 12, bx + bw - ui_text_width(c, UI_REGULAR, 12, count), by + bh + 20, MUTED, count);
    if (s->keyboard)
        ui_text(c, UI_REGULAR, 12, bx, by + bh + 20, MUTED,
                s->deck ? "On a Steam Deck, STEAM + X brings up the keyboard. Shift+Enter starts a new line."
                        : "Shift+Enter starts a new line.");
    else if (s->screen_kb)
        ui_text(c, UI_REGULAR, 12, bx, by + bh + 20, MUTED,
                "The keyboard's Enter or the button below closes it; Next goes on.");
    else
        ui_text(c, UI_REGULAR, 12, bx, by + bh + 20, MUTED,
                "The keyboard takes 500 characters at a time: open it again to add more.");
    {
        float x = X0, y = h - 26;
        if (s->launcher) {
            x = pad_button(c, s, x, y, UI_REP_B_START, "Next");
            pad_button(c, s, x, y, UI_REP_B_BACK, "Cancel");
        } else if (s->keyboard) {
            x = ui_text(c, UI_REGULAR, 13, ui_text(c, UI_BOLD, 13, x, y, TEXT, "Enter") + 8, y, TEXT2, "Next") + 26;
            x = ui_text(c, UI_REGULAR, 13, ui_text(c, UI_BOLD, 13, x, y, TEXT, "Esc") + 8, y, TEXT2, "Cancel") + 26;
            x = pad_button(c, s, x, y, UI_REP_B_START, "Next");
        } else {
            x = pad_button(c, s, x, y, UI_REP_B_OK, s->typing ? "Done" : "Type");
            x = pad_button(c, s, x, y, UI_REP_B_START, "Next");
            pad_button(c, s, x, y, UI_REP_B_BACK, "Cancel");
        }
    }
}

static void choice_box(UiCanvas *c, UiReport *s, int i, float x, float y, float w, const char *title,
                       const char *line)
{
    int on = s->choice == i;
    char fit[200];

    ui_round_rect(c, x, y, w, 52, 10, on ? SEL : CARD);
    ui_round_frame(c, x, y, w, 52, 10, on ? 2.5f : 1, on ? ACCENT : LINE);
    ui_text(c, UI_BOLD, 15, x + 16, y + 22, on ? TITLE : TEXT, title);
    ui_text(c, UI_REGULAR, 12, x + 16, y + 41, MUTED, ui_fit_end(c, UI_REGULAR, 12, w - 32, line, fit, sizeof fit));
    hit(s, i == 0 ? UI_REP_B_UP : UI_REP_B_DOWN, x, y, w, 52);
}

static void page_confirm(UiCanvas *c, UiReport *s, float w, float h)
{
    float y = 142, col = (w - 2 * X0) / 2;
    char line[160], sz[32];
    size_t total = strlen(s->text);
    int n = gdl_report_count(&s->rep), rows = (n + 2) / 2, i;

    heading(c, "REPORT A PROBLEM", "This is what will be sent");
    for (i = 0; i < n; i++)
        total += gdl_report_file_size(&s->rep, i);
    size_text(total, sz, sizeof sz);
    snprintf(line, sizeof line, "Your description (%u characters) and these files, %s before compression:",
             (unsigned)chars(s->text), sz);
    ui_text(c, UI_REGULAR, 14, X0, y, TEXT2, line);
    y += 24;
    for (i = 0; i < n; i++) {
        float x = X0 + (i / rows) * col, yy = y + (float)(i % rows) * 18;
        size_text(gdl_report_file_size(&s->rep, i), sz, sizeof sz);
        ui_text(c, UI_REGULAR, 13, ui_text(c, UI_BOLD, 13, x, yy, TEXT, gdl_report_file_name(&s->rep, i)) + 10,
                yy, MUTED, sz);
    }
    y += (float)rows * 18 + 10;
    ui_text(c, UI_REGULAR, 12, X0, y, MUTED,
            "Your home folder and user name are replaced with <home>. Never your saves, game files or disc data.");
    ui_text(c, UI_REGULAR, 12, X0, y + 18, MUTED,
            "Kept for 30 days, readable only by the project's maintainers, and never made public.");
    y += 34;
    if (y + 2 * 60 > h - 50)
        y = h - 50 - 2 * 60;
    choice_box(c, s, 0, X0, y, w - 2 * X0, "Send and open the issue form",
               "You get a code and a link to the bug form on GitHub with it filled in.");
    choice_box(c, s, 1, X0, y + 60, w - 2 * X0, "Send without GitHub",
               "Only the maintainers see it. No account needed.");
    {
        float x = X0, yb = h - 26;
        if (s->launcher) {
            pad_button(c, s, x, yb, UI_REP_B_BACK, "Back");
        } else {
            x = pad_button(c, s, x, yb, UI_REP_B_OK, "Send");
            pad_button(c, s, x, yb, UI_REP_B_BACK, "Back");
        }
    }
}

static void page_sent(UiCanvas *c, UiReport *s, float w, float h)
{
    float y = 140;

    heading(c, "REPORT A PROBLEM", s->github ? "Sent. Now the issue form" : "Sent, privately");
    if (s->github && s->qr_size > 0) {
        /* The QR code on white, with its quiet zone. */
        /* Whole units a module, so the modules stay even. */
        float cell = (float)(int)(300.0f / (float)(s->qr_size + 8)), side, qx, qy = 124;
        if (cell < 2)
            cell = 2;
        side = cell * (float)(s->qr_size + 8);
        qx = w - X0 - side;
        ui_rect(c, qx, qy, side, side, UI_RGB(255, 255, 255));
        for (int my = 0; my < s->qr_size; my++)
            for (int mx = 0; mx < s->qr_size; mx++)
                if (s->qr[my * s->qr_size + mx])
                    ui_rect(c, qx + (float)(mx + 4) * cell, qy + (float)(my + 4) * cell, cell + 0.02f, cell + 0.02f,
                            UI_RGB(0, 0, 0));
        ui_text(c, UI_REGULAR, 13, X0, y, TEXT2, "Your report code:");
        ui_text(c, UI_BOLD, 34, X0, y + 44, ACCENT, s->code);
        ui_text(c, UI_REGULAR, 14, X0, y + 84, TEXT2, "Scan the code to open the bug form with it filled in,");
        ui_text(c, UI_REGULAR, 14, X0, y + 104, TEXT2, "or open this page and put the report code in its first box:");
        ui_text(c, UI_BOLD, 14, X0, y + 130, TEXT, "github.com/trailerparktycoon/Legacy-Unbound/issues");
        ui_text(c, UI_REGULAR, 13, X0, y + 160, MUTED,
                s->launcher ? "The form is open in your browser." : "It needs a GitHub account.");
    } else {
        ui_text(c, UI_REGULAR, 13, X0, y, TEXT2, "Your report code:");
        ui_text(c, UI_BOLD, 34, X0, y + 44, ACCENT, s->code);
        ui_text(c, UI_REGULAR, 15, X0, y + 90, TEXT2, "The report was sent privately. The maintainers will read it.");
        ui_text(c, UI_REGULAR, 13, X0, y + 116, MUTED,
                "Keep the code if you want to ask about it later. It is kept for 30 days.");
    }
    {
        float x = X0, yb = h - 26;
        x = pad_button(c, s, x, yb, UI_REP_B_OK, "Done");
        if (s->github && !s->launcher && !s->switch_buttons)
            pad_button(c, s, x, yb, UI_REP_B_X, "Open in the browser");
        else if (s->github && s->launcher)
            pad_button(c, s, x, yb, UI_REP_B_X, "Open the form again");
    }
}

static void page_saved(UiCanvas *c, UiReport *s, float w, float h)
{
    float y = 140;
    char fit[300];

    heading(c, "REPORT A PROBLEM", "The report wasn't sent");
    ui_text(c, UI_REGULAR, 15, X0, y, TEXT2, ui_fit_end(c, UI_REGULAR, 15, w - 2 * X0, s->err, fit, sizeof fit));
    if (s->saved[0]) {
        ui_text(c, UI_REGULAR, 15, X0, y + 36, TEXT2, "It was saved as:");
        ui_text(c, UI_BOLD, 14, X0, y + 60, TEXT, ui_fit_mid(c, UI_BOLD, 14, w - 2 * X0, s->saved, fit, sizeof fit));
        ui_text(c, UI_REGULAR, 13, X0, y + 92, MUTED,
                "Try again later, or attach gdl.log and any crash-*.txt from that folder to a bug report on");
        ui_text(c, UI_REGULAR, 13, X0, y + 110, MUTED, "github.com/trailerparktycoon/Legacy-Unbound/issues.");
    } else {
        ui_text(c, UI_REGULAR, 15, X0, y + 36, BAD, "It couldn't be saved either.");
    }
    pad_button(c, s, X0, h - 26, UI_REP_B_OK, "Done");
}

void ui_report_draw(UiCanvas *c, const UiReport *cs, float w, float h)
{
    UiReport *s = (UiReport *)cs; /* the hit list is the draw's output */

    s->nhits = 0;
    ui_rect(c, 0, 0, w, h, UI_RGB(18, 19, 28));
    ui_rect(c, 0, 112, w, 1, LINE);
    switch (s->step) {
    case UI_REP_CRASH_ASK:
        heading(c, "REPORT A PROBLEM", "The last run crashed. Report it?");
        ui_text(c, UI_REGULAR, 15, X0, 150, TEXT2,
                "A report helps get it fixed. You see everything it sends before it goes,");
        ui_text(c, UI_REGULAR, 15, X0, 174, TEXT2, "and nothing is sent unless you say so.");
        {
            float x = pad_button(c, s, X0, h - 26, UI_REP_B_OK, "Report it");
            pad_button(c, s, x, h - 26, UI_REP_B_BACK, "Not now");
        }
        break;
    case UI_REP_TYPE: page_type(c, s, w, h); break;
    case UI_REP_CONFIRM: page_confirm(c, s, w, h); break;
    case UI_REP_SENDING: {
        int dots = (int)(s->t * 3.0) % 4;
        char line[64];
        heading(c, "REPORT A PROBLEM", "Sending");
        snprintf(line, sizeof line, "Sending the report%.*s", dots, "...");
        ui_text(c, UI_REGULAR, 15, X0, 150, TEXT2, line);
        ui_text(c, UI_REGULAR, 13, X0, 176, MUTED, "This takes a few seconds.");
        break;
    }
    case UI_REP_SENT: page_sent(c, s, w, h); break;
    default: page_saved(c, s, w, h); break;
    }
}
