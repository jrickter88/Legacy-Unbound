/* "Report a problem" (docs/report.md): the same steps in the game's start
 * screen (src/game/net_screen.c) and the launcher (launcher_gui.c), drawn
 * in the launcher's look. What happened, typed; what will be sent; send
 * with the issue form or without GitHub; the code, a QR code and the
 * link. The report itself is src/report's. */
#ifndef UI_REPORT_H
#define UI_REPORT_H

#include "gdl_report.h"
#include "ui_draw.h"

#include <SDL.h>

enum {
    UI_REP_CRASH_ASK, /* "The last run crashed. Report it?" */
    UI_REP_TYPE,      /* what happened */
    UI_REP_CONFIRM,   /* what will be sent, and how */
    UI_REP_SENDING,
    UI_REP_SENT,      /* the code (and with GitHub, the QR code and link) */
    UI_REP_SAVED      /* not sent: saved in the settings folder */
};

/* Buttons, by the Xbox pad's places (the Switch's by position). */
enum {
    UI_REP_B_UP = 1,
    UI_REP_B_DOWN = 2,
    UI_REP_B_OK = 4,
    UI_REP_B_BACK = 8,
    UI_REP_B_START = 16,
    UI_REP_B_X = 32,
    UI_REP_B_LEFT = 64,
    UI_REP_B_RIGHT = 128
};

/* What the caller does after ui_report_input. */
enum { UI_REP_KEEP, UI_REP_CLOSE, UI_REP_KEYBOARD, UI_REP_OPEN_URL };

#define UI_REP_MAX_HITS 8

typedef struct UiReport {
    int step;
    int choice;        /* UI_REP_CONFIRM: 0 send and the issue form, 1 without GitHub */
    int github;        /* the choice taken */
    int from_crash;    /* the crash prompt started it */
    int switch_buttons;
    int keyboard;      /* a real keyboard types (PC, Mac, Linux): Enter goes on */
    int deck;          /* on a Steam Deck: how to bring up its keyboard */
    int screen_kb;     /* the pad goes on, OK or a tap brings up an on-screen
                        * keyboard that types into the box (Android) */
    int typing;        /* that keyboard is up: the cursor shows */
    int launcher;      /* in the launcher: the issue form opens in the browser */
    double t;
    char text[GDL_REPORT_DESC_MAX * 4 + 1];
    GdlReport rep;
    char code[40], err[400], saved[1200];
    char url_full[GDL_REPORT_URL_MAX + 1], url_qr[400];
    unsigned char qr[GDL_REPORT_QR_MAX * GDL_REPORT_QR_MAX];
    int qr_size;
    char save_dir[1024], send_url[512];
    SDL_Thread *thread;
    volatile int done, cancel;
    int result;
    /* Clickable places from the last draw (the launcher's mouse). */
    int nhits;
    struct {
        int what; /* a UI_REP_B_* press */
        float x, y, w, h;
    } hits[UI_REP_MAX_HITS];
} UiReport;

/* Starts a report: its files from dirs (NULL-terminated, the first with a
 * name wins), plus log (may be NULL) as gdl.log; gpu for the header;
 * where a report that can't go is saved; the service (gdl_report_url).
 * from_crash opens on the crash prompt. */
void ui_report_open(UiReport *s, const char *const *dirs, const char *log, const char *gpu, const char *save_dir,
                    const char *url, int from_crash);
void ui_report_close(UiReport *s);

/* Typing on UI_REP_TYPE: UTF-8 text added (cut at GDL_REPORT_DESC_MAX
 * characters), the last character taken off, or all of it set (the
 * Switch's keyboard). */
void ui_report_type(UiReport *s, const char *utf8);
void ui_report_backspace(UiReport *s);
void ui_report_set_text(UiReport *s, const char *utf8);

/* Presses since the last call; what the caller does next. UI_REP_KEYBOARD
 * asks for the platform's keyboard (the Switch's); UI_REP_OPEN_URL for
 * url_full in the browser. Call ui_report_poll each frame too. */
int ui_report_input(UiReport *s, unsigned buttons);
void ui_report_poll(UiReport *s);
/* A click at (x, y) in the canvas's units, as a press. */
int ui_report_click(UiReport *s, float x, float y);

/* The page, in a w x h area of units at the canvas's origin. */
void ui_report_draw(UiCanvas *c, const UiReport *s, float w, float h);

#endif
