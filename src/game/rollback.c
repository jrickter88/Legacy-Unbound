/* Rollback netcode's core (docs/rollback.md), off unless asked for.
 *
 * Each gameplay frame end saves the state into a dirty-page slot
 * (netstate.c). A remote player's pad is predicted by repeating the last
 * one known; when the real one arrives and differs from what a frame used,
 * the state goes back to the end of the frame before that one and the main
 * loop runs the frames since again with the pads now known. Replayed frames
 * leave out the draw (MBEndFrame's traversal); their state is the same
 * (docs/netstate.md, "Undrawn frames").
 *
 * GDL_ROLLBACK=1 in a netplay session (net.c, include/gdl_net.h): the
 * session runs up to the window past the last frame whose pads every
 * console has; the pads every console has come from net.c's final frames,
 * this console's own as soon as it reads them. The desync check hashes a
 * frame once its pads are final (gdl_net_hash_at).
 *
 * GDL_ROLLBACK_SIM=L[:J] runs it in one process with no network: ports 1-3
 * are "remote", their pads (from the pad script) known L frames late, give
 * or take J frames of jitter (seeded, so a run repeats). Port 0 is local.
 * The state hash log (GDL_STATEHASH) then holds each frame's state as it
 * ends up; tools/scripts/rollback_check.py compares it with a run without
 * rollback.
 *
 *   GDL_ROLLBACK_WINDOW=W   frames a prediction may run ahead (4 on the PC,
 *                           2 on the Switch); a frame needing more waits
 *   GDL_ROLLBACK_CHECK=N    the dirty slots' cold-page check (1, exact,
 *                           the only exact one without the write tracker)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gdl_net.h"
#include "gdl_netstate.h"
#include "gdl_platform.h"

/* net.c's side (scratch: these go to include/gdl_net.h with the change). */
extern int gdl_net_run_ahead, gdl_net_replaying, gdl_net_rollback_window;
extern int gdl_net_catching_up; /* net.c */
int gdl_wp_wanted(void); /* netstate_wp.c: GDL_WT_PROTECT */
void gdl_pad_rumble_hold(int on); /* pad.c: replays send no rumble */
/* dsound.c: a replay's sound starts the first run made already stay as
 * they play; what the replays don't start again stops at their end. */
void gdl_ds_frame_begin(uint64_t frame);
void gdl_ds_replay_begin(uint64_t from, uint64_t live);
void gdl_ds_replay_end(void);
void gdl_smooth_shown(void);                         /* rollback_smooth.c: the pictures after a go-back */
void gdl_smooth_cancel(void);
void gdl_smooth_put_right(unsigned long long frame);
void gdl_smooth_frame_end(int replayed);
void gdl_ds_replay_stats(unsigned long long *first, unsigned long long *kept, unsigned long long *added,
                         unsigned long long *cut);
extern uint64_t (*gdl_net_hash_at)(uint32_t frame);
uint32_t gdl_net_final_through(void);
int gdl_net_final_pad(uint32_t f, int port, GdlNetPad *st);
int gdl_net_own_pad(uint32_t f, GdlNetPad *st);
uint64_t gdl_statehash_now(void); /* statehash.c */

void gdl_netstate_set_check(unsigned n); /* netstate.c */
const char *gdl_netstate_dwhy(void);
extern GdlPadBotFn gdl_pad_rollback_hook; /* pad.c */
void gdl_net_wait_final(uint32_t f);                   /* net.c */
extern int gdl_rollback_top_set;                       /* netstate_mark.c */
extern void (*gdl_rollback_barrier_hook)(void);
void gdl_rollback_jump(void);
void gdl_timer_wait_reset(void); /* timer.c */
uint64_t gdl_clock_frame(void);
unsigned gdl_netstate_take_marks(void);                /* netstate.c */

extern int lbl_00BCDF8C;                /* main.c's main_state: 9 in gameplay */
extern int gdl_netstate_skip_draw_now;  /* netstate_mark.c */
extern int gdl_frame_replaying;         /* platform.c: no picture, swap or sound */

#define PORTS 4
#define HIST 64 /* frames of pads kept */

typedef struct {
    uint16_t buttons;
    uint8_t analog[8];
    int16_t lx, ly, rx, ry;
} Pad;

static int on = -1;            /* 0 off, 1 simulated, 2 a netplay session */
static uint64_t hist_hash[HIST], hist_hash_frame[HIST]; /* each frame end's state hash */
static unsigned latency, jitter, window;
static uint64_t head;          /* the newest frame run live */
static uint64_t replay_to;     /* while replaying: the frame to run to, else 0 */
static Pad used[HIST][PORTS];  /* what each frame's pads were, by frame % HIST */
static uint64_t used_frame[HIST][PORTS];
static Pad truth[HIST][PORTS]; /* the sim's real pads, as the script gives them */
static uint64_t truth_frame[HIST][PORTS];
static uint64_t known;         /* remote pads are known up to this frame */
static uint64_t first_frame;   /* the first gameplay frame */
static uint64_t pending;       /* the earliest frame found mispredicted, not yet put right */
static int predicting;         /* remote pads are predicted (the main loop's frames in gameplay) */
static uint64_t predicted_to;  /* the newest frame run on a predicted remote pad */
/* The replay's slots (see the replay's end in gdl_rollback_frame): the
 * frame it started from, how many times it has run again (the second time
 * every save is checked), and the slots newly hot pages had dropped when
 * it started. */
static uint64_t replay_from;
static int replay_again;
static unsigned long long replay_drops;
/* The main-loop frame ends saved into a slot, by frame % HIST (frame + 1):
 * a go-back that has to pass one whose slot is gone counts in `gone` (ci.py's
 * rollback jitter check wants none; a nested loop's frames, never saved,
 * don't count). */
static uint64_t saved_at[HIST];
static unsigned long long rollbacks, replayed, refused, stalls, mispredicts, further, lost, barriers, rechecked, gone;
static unsigned long long presence_mispredicts; /* frames whose presence was wrong (pads_differ) */
static unsigned long long depth_hist[16];

static unsigned rng_state = 12345;

/* Resyncing (docs/rollback.md, "Resyncing") ------------------------------------
 *
 * Every CK_EVERY frames a main-loop frame end is copied whole into a
 * checkpoint (netstate.c's full copy). It counts once every pad up to its
 * frame turned out final with no go-back past it; a go-back past it drops
 * it, and the next frame end takes another. The two newest that count are
 * kept. When the host says this console's game differs (net.c), the game
 * goes back to the newest one no later than the last frame whose hash
 * matched and runs the frames since again, as a rollback's replay does, on
 * the final pads. A checkpoint from before a load can't be gone back to
 * (netstate.c refuses it), so a desync found soon after a load ends the
 * session as before. GDL_ROLLBACK_CK=0 keeps none. */
#define CK_EVERY 90u
#define CKS 3 /* two that count and one waiting to */
extern int gdl_net_resync_want;       /* net.c */
extern uint32_t gdl_net_resync_from;
void gdl_net_resync_result(int ok);
void gdl_statehash_spoil(void);       /* statehash.c: GDL_NET_SPOIL (tests) */
static struct {
    unsigned char *buf;
    size_t len;
    uint64_t frame;
    int state; /* 0 none, 1 taken (pads not all final yet), 2 counts */
} ck[CKS];
static size_t ck_cap;
static int ck_on = -1;
static uint64_t ck_due, spoil_at;
static unsigned long long ck_taken, ck_dropped, resyncs, resync_fails;

static unsigned rng(void)
{
    rng_state = rng_state * 1103515245u + 12345u;
    return rng_state >> 16;
}

static void summary(void)
{
    printf("gdl: rollback: %llu rollbacks (%llu frames replayed), %llu mispredicted pads, %llu refused, %llu "
           "frames further back for a dropped slot, %llu stalls, %llu put right before a load, %llu replays run "
           "again for a page first written in one, %llu saved frames passed with their slot gone, %llu lost; depth",
           rollbacks, replayed, mispredicts, refused, further, stalls, barriers, rechecked, gone, lost);
    for (int i = 1; i < 16; i++)
        if (depth_hist[i])
            printf(" %d:%llu", i, depth_hist[i]);
    printf("\n");
    printf("gdl: rollback: presence: %llu frames ran with a player the final frames didn't have, or without one "
           "they had\n", presence_mispredicts);
    {
        unsigned long long first, kept, added, cut;
        gdl_ds_replay_stats(&first, &kept, &added, &cut);
        printf("gdl: rollback: sounds: %llu started in frames' first runs; %llu starts and stops a replay made again left as they were, "
               "%llu new, %llu stopped at a replay's end\n", first, kept, added, cut);
    }
    if (on == 2)
        printf("gdl: rollback: resync checkpoints: %llu taken, %llu dropped by a go-back past them; %llu resyncs, "
               "%llu with no checkpoint to go back to\n", ck_taken, ck_dropped, resyncs, resync_fails);
    fflush(stdout);
}

/* A netplay session that runs rollback: net.c settles it at the start
 * (gdl_net_rollback_window, 0 when a console has it off). */
static int session_off(void)
{
    return on == 2 && (!gdl_net_active() || gdl_net_rollback_window <= 0);
}

static unsigned cur_window(void)
{
    unsigned w = on == 2 ? (unsigned)gdl_net_rollback_window : window;
    return w > GDL_NET_RING - 2 ? GDL_NET_RING - 2 : w;
}

static int sim_local;          /* the sim's local port (GDL_ROLLBACK_SIM_LOCAL, 0) */

static int remote(int port)
{
    return port != sim_local;
}

/* Presence: whether a port had a player in each frame, as the frame used it
 * and (the sim) as the script has it, by frame % HIST. */
static uint8_t used_in[HIST][PORTS], truth_in[HIST][PORTS];
static uint64_t used_in_frame[HIST][PORTS], truth_in_frame[HIST][PORTS];

/* A session's final presence for a port at frame f: 1, 0, or -1 when f
 * isn't final (or is too old). Only frames up to final_through count: past
 * it gdl_net_final_pad may answer with a peer's pad (the mesh's hint), and
 * the host decides who is in. */
static int final_presence(uint64_t f, int port)
{
    GdlNetPad np;
    if (f > gdl_net_final_through())
        return -1;
    return gdl_net_final_pad((uint32_t)f, port, &np);
}

/* pad.c's presence hook (refresh_connections): a port's presence in a frame
 * not final yet is the last final frame's, as its pad is the last one known.
 * A player who leaves (or comes) is seen from the final frame that says so;
 * a frame that ran predicted on the old presence is put right like a wrong
 * pad (pads_differ). Every port alike, port 0 and this console's own
 * included: after a host migration port 0 can be the one gone. The run ahead
 * of the final frames is the window (gdl_net_run_ahead), so a predicted
 * presence is never older than the slots: frames with no final pads for a
 * while (a host gone quiet) wait rather than run on. Before the first final
 * frame the session's answer (its start mask) stands. */
static int presence_hook(int port, unsigned long long frame, int connected)
{
    unsigned h = (unsigned)(frame % HIST);

    if (port < 0 || port >= PORTS || !on)
        return connected;
    if (on == 2) {
        int r;
        if (session_off())
            return connected;
        r = final_presence(frame, port);
        if (r < 0) {
            r = final_presence(gdl_net_final_through(), port);
            /* A frame run on a predicted presence, as on a predicted pad:
             * a barrier out of gameplay checks up to it. */
            if (first_frame && frame > predicted_to)
                predicted_to = frame;
        }
        if (r >= 0)
            connected = r;
    } else {
        if (truth_in_frame[h][port] != frame + 1) {
            truth_in[h][port] = (uint8_t)(connected != 0);
            truth_in_frame[h][port] = frame + 1;
        }
        if (remote(port) && first_frame && predicting && frame > known) {
            unsigned k = (unsigned)(known % HIST);
            if (truth_in_frame[k][port] == known + 1)
                connected = truth_in[k][port];
            if (frame > predicted_to)
                predicted_to = frame;
        }
    }
    used_in[h][port] = (uint8_t)(connected != 0);
    used_in_frame[h][port] = frame + 1;
    return connected != 0;
}

/* pad.c's hook, after the script: a remote port's pad for `frame` is the
 * real one when it is known by now, else the last one known. */
static int pad_hook(int port, unsigned long long frame, uint16_t *buttons, uint8_t analog[8], int16_t *lx,
                    int16_t *ly, int16_t *rx, int16_t *ry)
{
    Pad p;
    unsigned h = (unsigned)(frame % HIST);

    if (port < 0 || port >= PORTS || !on)
        return 0;
    if (on == 2) {
        GdlNetPad np;
        if (session_off())
            return 0;
        int src = 0;
        if (gdl_net_final_pad((uint32_t)frame, port, &np) >= 0)
            src = frame > gdl_net_final_through() ? 4 : 1; /* 4: the mesh's hint, not final yet */
        else if (port == gdl_net_local_port() && gdl_net_own_pad((uint32_t)frame, &np) > 0)
            src = 2;
        else if (gdl_net_final_pad(gdl_net_final_through(), port, &np) >= 0)
            src = 3;
        else
            memset(&np, 0, sizeof np);
        /* A hint can be wrong (the player dropped from that frame), so it
         * counts as a prediction here too. */
        if ((src == 0 || src == 3 || src == 4) && first_frame && frame > predicted_to)
            predicted_to = frame;
        if (getenv("GDL_ROLLBACK_PADLOG"))
            printf("gdl: rollback pad: frame %llu port %d %s buttons %04X a0 %u%s\n", frame, port,
                   src == 1 ? "final" : src == 2 ? "own" : src == 3 ? "predicted" : src == 4 ? "hint" : "none",
                   np.buttons, np.analog[0], replay_to ? " (replay)" : "");
        memcpy(&p, &np, sizeof p);
        used[h][port] = p;
        used_frame[h][port] = frame + 1;
        *buttons = p.buttons;
        memcpy(analog, p.analog, 8);
        *lx = p.lx;
        *ly = p.ly;
        *rx = p.rx;
        *ry = p.ry;
        return 1;
    }
    p.buttons = *buttons;
    memcpy(p.analog, analog, 8);
    p.lx = *lx;
    p.ly = *ly;
    p.rx = *rx;
    p.ry = *ry;
    if (truth_frame[h][port] != frame + 1) {
        truth[h][port] = p;
        truth_frame[h][port] = frame + 1;
    }
    if (remote(port) && first_frame && predicting && frame > known) {
        unsigned k = (unsigned)(known % HIST);
        if (truth_frame[k][port] == known + 1)
            p = truth[k][port];
        if (frame > predicted_to)
            predicted_to = frame;
    }
    used[h][port] = p;
    used_frame[h][port] = frame + 1;
    *buttons = p.buttons;
    memcpy(analog, p.analog, 8);
    *lx = p.lx;
    *ly = p.ly;
    *rx = p.rx;
    *ry = p.ry;
    return 1;
}

static uint64_t hash_at(uint32_t f)
{
    unsigned h = f % HIST;
    if (hist_hash_frame[h] != (uint64_t)f + 1 || known + 1 < f)
        return 0; /* not kept, or not final yet: the desync check sees a 0 */
    return hist_hash[h];
}

static void barrier(void);

static void setup(void)
{
    const char *e = getenv("GDL_ROLLBACK_SIM");
    const char *n = getenv("GDL_ROLLBACK");

    on = 0;
    if ((!n || !*n || atoi(n) > 0) && gdl_net_configured()) { /* always on in a session */
#ifdef __SWITCH__
        if (!gdl_wp_wanted())
            return; /* only with the page-protection tracker here (net.c says so in the log) */
#endif
        on = 2;
    }
    else if (!e || !*e)
        return;
    if (on != 2) {
        latency = (unsigned)atoi(e);
        if (strchr(e, ':'))
            jitter = (unsigned)atoi(strchr(e, ':') + 1);
    }
    window = 4; /* the Switch too since its go-backs got cheaper (docs/rollback.md) */
    if (getenv("GDL_ROLLBACK_WINDOW") && atoi(getenv("GDL_ROLLBACK_WINDOW")) > 0)
        window = (unsigned)atoi(getenv("GDL_ROLLBACK_WINDOW"));
    if (window > GDL_NET_RING - 2)
        window = GDL_NET_RING - 2;
    {
        const char *c = getenv("GDL_ROLLBACK_CHECK");
        gdl_netstate_set_check(c && atoi(c) > 0 ? (unsigned)atoi(c) : 1);
    }
    if (on != 2 && getenv("GDL_ROLLBACK_SIM_LOCAL")) {
        /* The sim's local port (the others are remote): 1-3 makes port 0
         * remote, for a run where port 0 leaves. */
        sim_local = atoi(getenv("GDL_ROLLBACK_SIM_LOCAL"));
        if (sim_local < 0 || sim_local >= PORTS)
            sim_local = 0;
    }
    gdl_pad_rollback_hook = pad_hook;
    gdl_pad_presence_hook = presence_hook;
    gdl_rollback_barrier_hook = barrier;
    {
        /* file.c, save.c: a save written is a barrier too. */
        extern void (*gdl_file_write_barrier_hook)(void);
        gdl_file_write_barrier_hook = barrier;
    }
    if (!on)
        on = 1;
    atexit(summary);
    if (on == 2) {
        gdl_net_hash_at = hash_at;
        printf("gdl: rollback: asked for in netplay (net.c says whether the session runs it)\n");
    } else {
        printf("gdl: rollback: simulated, remote pads %u frames late (jitter %u), window %u, local port %d\n",
               latency, jitter, window, sim_local);
    }
    fflush(stdout);
}

static int pads_differ(uint64_t g)
{
    unsigned h = (unsigned)(g % HIST);
    int differ = 0;
    if (on == 2) {
        for (int port = 0; port < PORTS; port++) {
            GdlNetPad np;
            int r = final_presence(g, port);
            /* Presence first: a frame that saw a player the final frame
             * hasn't (or the other way) ran wrong, whatever the pads. */
            if (r >= 0 && used_in_frame[h][port] == g + 1 && used_in[h][port] != (r > 0)) {
                differ = 1;
                presence_mispredicts++;
            }
            if (used_frame[h][port] != g + 1 || gdl_net_final_pad((uint32_t)g, port, &np) < 0)
                continue;
            if (memcmp(&used[h][port], &np, sizeof(Pad)) != 0)
                differ = 1;
        }
        return differ;
    }
    for (int port = 0; port < PORTS; port++) {
        if (!remote(port))
            continue;
        if (used_in_frame[h][port] == g + 1 && truth_in_frame[h][port] == g + 1 &&
            used_in[h][port] != truth_in[h][port]) {
            differ = 1;
            presence_mispredicts++;
        }
        if (used_frame[h][port] == g + 1 && truth_frame[h][port] == g + 1 &&
            memcmp(&used[h][port], &truth[h][port], sizeof(Pad)) != 0)
            differ = 1;
    }
    return differ;
}

/* At start-up (entry.c): read the settings before a session's lobby. */
void gdl_rollback_init(void)
{
    if (on < 0)
        setup();
}

/* At each frame end (entry.c), before the state hash. */
void gdl_debug_item_chain(unsigned long long frame); /* statehash.c */

/* Puts the state back to the newest main-loop frame end at or before the
 * frame before `pending` whose slot still holds it (replaying a few more
 * frames, all on known pads, gives the same state), and replays to
 * `upto`. 1 when it did. */
int gdl_netstate_tracked(void); /* netstate.c */
int gdl_netstate_undo(void);    /* netstate.c */
void gdl_mb_rewalk(void);       /* patches.txt, mb_main.cpp */

static int restoring; /* go_back is restoring a slot: no barrier */

static int go_back(uint64_t f, uint64_t upto)
{
    uint64_t back = pending - 1, oldest = f > GDL_NET_RING - 2 ? f - (GDL_NET_RING - 2) : 0, g;
    int ok = 0;

    /* Where the frame shown has the characters, before the state goes
     * back (rollback_smooth.c). */
    gdl_smooth_shown();
    /* First find the pages written since the last save (a nested loop's
     * frames, a frame cut short): a checked save into the spare slot. A
     * page still taken for unwritten would keep this timeline's bytes. */
    gdl_netstate_dsave(GDL_NET_RING - 1, 0);

    /* A restore puts the open disc files back where they were (fakelib's
     * gdl_fd_sim_state), and file.c's seeks are barriers: one in here went
     * back again before this go-back had its state, and again inside that,
     * until the stack ran out (a Mac host online, a joiner dropped at the
     * timeout). No barrier runs while a restore does. */
    restoring = 1;
    for (; back >= first_frame && back > oldest; back--) {
        if (gdl_netstate_dslot_frame((int)(back % (GDL_NET_RING - 1))) == back &&
            gdl_netstate_drestore((int)(back % (GDL_NET_RING - 1)), 0) == 0) {
            ok = 1;
            break;
        }
        if (saved_at[back % HIST] == back + 1)
            gone++;
    }
    restoring = 0;
    if (!ok) {
        refused++;
        lost++;
        gdl_smooth_cancel();
        if (refused <= 10)
            printf("gdl: rollback: frame %llu: can't go back before frame %llu: %s; the consoles will come apart\n",
                   (unsigned long long)f, (unsigned long long)pending, gdl_netstate_dwhy());
        pending = 0;
        return 0;
    }
    /* The write tracker leaves the draw's files out: what the walk wrote
     * into the game's nodes is written again (patches.txt, gdl_mb_rewalk). */
    if (gdl_netstate_tracked() && !gdl_netstate_undo())
        gdl_mb_rewalk();
    further += pending - 1 - back;
    g = back + 1;
    for (int i = 0; i < CKS; i++)
        if (ck[i].state == 1 && ck[i].frame > back) {
            ck[i].state = 0;
            ck_dropped++;
            ck_due = 0;
        }
    /* The frames after it are another timeline's now: their slots go (a
     * frame number may come back as a nested loop's frame, not saved). */
    for (int i = 0; i < GDL_NET_RING - 1; i++)
        if (gdl_netstate_dslot_frame(i) > back)
            gdl_netstate_ddrop(i);
    for (int i = 0; i < HIST; i++)
        if (saved_at[i] > back + 1)
            saved_at[i] = 0;
    pending = 0;
    rollbacks++;
    if (getenv("GDL_ROLLBACK_LOG"))
        printf("gdl: rollback: at %llu back to %llu, replaying to %llu (first %llu, known %llu)\n",
               (unsigned long long)f, (unsigned long long)(g - 1), (unsigned long long)upto,
               (unsigned long long)first_frame, (unsigned long long)known);
    depth_hist[f - g + 1 < 16 ? f - g + 1 : 15]++;
    replay_to = upto > back ? upto : 0;
    replay_from = back;
    replay_drops = gdl_netstate_ddropped();
    gdl_netstate_skip_draw_now = replay_to && getenv("GDL_ROLLBACK_DRAW") == NULL; /* GDL_ROLLBACK_DRAW: replays drawn (debugging) */
    gdl_frame_replaying = replay_to != 0;
    if (!replay_to)
        gdl_smooth_cancel(); /* the frame runs again from its top: no frame shown to slide from */
    gdl_pad_rumble_hold(replay_to != 0);
    if (replay_to)
        gdl_ds_replay_begin(g, upto);
    gdl_ds_frame_begin(g); /* the state is frame g - 1's end */
    if (on == 2)
        gdl_net_replaying = replay_to != 0;
    return 1;
}

/* A load is about to set up a model (model_expand.c): it can't be gone
 * back across, so every pad up to the frame running now must be the real
 * one first. A misprediction puts the state back and goes to the main
 * loop's top; the frame runs again on the real pads. The frame running is
 * the clock's next one: its own pads were read at its start, and checking
 * only up to the clock's left them out, so a level's load found its frame's
 * misprediction a few frames later, with every slot before it gone ("can't
 * go back before frame 800").
 *
 * Out of gameplay it checks the frames run on predictions (predicted_to:
 * a predicted pad, a mesh hint not final yet, or a predicted presence). The
 * go-back is the nested loop's: to a slot, the main loop's frames again,
 * then the loop's top; never across a load, whose own barrier put every pad
 * before it right. */
static void barrier(void)
{
    uint64_t c = gdl_clock_frame() + 1, upto = c, now_known, g;

    if (!on || !first_frame || replay_to || restoring || !gdl_rollback_top_set)
        return;
    if (!predicting) {
        /* Out of gameplay the pads are the real ones, but the first frame
         * out ran on a prediction made at the last gameplay frame's end and
         * is checked only at its own end: a load or a read in it (file.c's
         * io_barrier) checks the frames run on predicted pads first. */
        if (predicted_to <= known)
            return;
        upto = predicted_to;
    }
    if (on == 2) {
        if (session_off())
            return;
        gdl_net_wait_final((uint32_t)upto);
        now_known = gdl_net_final_through();
        if (now_known > upto)
            now_known = upto;
    } else {
        now_known = upto;
    }
    if (now_known > known) {
        for (g = known + 1; g <= now_known; g++)
            if (g > first_frame && pads_differ(g)) {
                if (!pending || g < pending)
                    pending = g;
                mispredicts++;
                break;
            }
        known = now_known;
    }
    if (pending && go_back(c, head)) {
        if (!predicting && getenv("GDL_ROLLBACK_LOG"))
            printf("gdl: rollback: a barrier out of gameplay at %llu found a misprediction up to frame %llu\n",
                   (unsigned long long)c, (unsigned long long)upto);
        barriers++;
        gdl_timer_wait_reset();
        gdl_rollback_jump();
    }
}

static void ck_take(uint64_t f)
{
    int slot = -1, counted = 0;

    if (ck_on < 0) {
        const char *e = getenv("GDL_ROLLBACK_CK");
        ck_on = on == 2 && !(e && *e && atoi(e) == 0);
        if (getenv("GDL_NET_SPOIL"))
            spoil_at = strtoull(getenv("GDL_NET_SPOIL"), NULL, 10);
    }
    /* A console catching up (net.c, joining mid-game) can't be asked to
     * resync until it plays: its checkpoints start then. */
    if (!ck_on || f < ck_due || gdl_net_catching_up)
        return;
    for (int i = 0; i < CKS; i++) {
        if (ck[i].state == 1)
            return; /* one already waits for its pads */
        counted += ck[i].state == 2;
    }
    /* A free one, else the oldest that counts (two stay). */
    for (int i = 0; i < CKS && slot < 0; i++)
        if (ck[i].state == 0)
            slot = i;
    if (slot < 0 || counted > 2) {
        uint64_t oldest = UINT64_MAX;
        for (int i = 0; i < CKS; i++)
            if (ck[i].state == 2 && ck[i].frame < oldest) {
                oldest = ck[i].frame;
                slot = i;
            }
    }
    if (slot < 0)
        return;
    {
        /* The state grows as a level's pool fills: room for it, and a
         * quarter more. */
        size_t need = gdl_netstate_size();
        if (need > ck_cap) {
            size_t cap = need + need / 4;
            for (int i = 0; i < CKS; i++) {
                unsigned char *b = (unsigned char *)realloc(ck[i].buf, cap);
                if (!b) {
                    printf("gdl: rollback: no memory for resync checkpoints; a desync ends the session\n");
                    ck_on = 0;
                    return;
                }
                ck[i].buf = b;
            }
            ck_cap = cap;
        }
    }
    ck[slot].state = 0;
    ck[slot].len = gdl_netstate_save(ck[slot].buf, ck_cap);
    if (!ck[slot].len) {
        ck_due = f + CK_EVERY;
        return;
    }
    ck[slot].frame = f;
    ck[slot].state = 1;
    ck_taken++;
    if (getenv("GDL_ROLLBACK_LOG"))
        printf("gdl: rollback: checkpoint of frame %llu taken (%zu bytes)\n", (unsigned long long)f, ck[slot].len);
}

/* Pads final up to `upto` with no go-back past a waiting checkpoint: it counts. */
static void ck_confirm(uint64_t upto)
{
    for (int i = 0; i < CKS; i++)
        if (ck[i].state == 1 && ck[i].frame <= upto && !pending) {
            ck[i].state = 2;
            ck_due = ck[i].frame + CK_EVERY;
            if (getenv("GDL_ROLLBACK_LOG"))
                printf("gdl: rollback: checkpoint of frame %llu counts\n", (unsigned long long)ck[i].frame);
        }
}

/* net.c asked for a resync: back to the newest checkpoint no later than
 * gdl_net_resync_from, then the frames to `f` again. 1 when it went back. */
static int resync(uint64_t f)
{
    int best = -1;

    for (int i = 0; i < CKS; i++)
        if (ck[i].state == 2 && ck[i].frame <= gdl_net_resync_from && ck[i].frame < f &&
            (best < 0 || ck[i].frame > ck[best].frame))
            best = i;
    if (best >= 0 && f - ck[best].frame > 200) {
        printf("gdl: rollback: the checkpoint of frame %llu is too old to replay from\n",
               (unsigned long long)ck[best].frame);
        best = -1;
    }
    if (best >= 0 && gdl_netstate_restore(ck[best].buf, ck[best].len) != 0) {
        printf("gdl: rollback: the checkpoint of frame %llu can't be restored (a load since)\n",
               (unsigned long long)ck[best].frame);
        best = -1;
    }
    if (best < 0) {
        resync_fails++;
        gdl_net_resync_result(0);
        return 0;
    }
    {
        uint64_t back = ck[best].frame;
        printf("gdl: rollback: resync at %llu: back to the checkpoint of frame %llu, replaying %llu frames\n",
               (unsigned long long)f, (unsigned long long)back, (unsigned long long)(f - back));
        fflush(stdout);
        /* What the walk wrote into the game's nodes, as go_back does. */
        if (gdl_netstate_tracked() && !gdl_netstate_undo())
            gdl_mb_rewalk();
        for (int i = 0; i < GDL_NET_RING; i++)
            if (gdl_netstate_dslot_frame(i))
                gdl_netstate_ddrop(i);
        for (int i = 0; i < HIST; i++)
            if (saved_at[i] > back + 1)
                saved_at[i] = 0;
        /* A slot of the checkpoint's state, for a replay that has to run
         * again (a page first written in it) to start from. */
        saved_at[back % HIST] =
            gdl_netstate_dsave((int)(back % (GDL_NET_RING - 1)), 0) == 0 ? back + 1 : 0;
        for (int i = 0; i < CKS; i++)
            if (ck[i].frame > back)
                ck[i].state = 0;
        ck_due = 0;
        pending = 0;
        resyncs++;
        replay_to = f > back ? f : 0;
        replay_from = back;
        replay_drops = gdl_netstate_ddropped();
        gdl_netstate_skip_draw_now = replay_to && getenv("GDL_ROLLBACK_DRAW") == NULL;
        gdl_frame_replaying = replay_to != 0;
        gdl_pad_rumble_hold(replay_to != 0);
        if (replay_to)
            gdl_ds_replay_begin(back + 1, f);
        gdl_ds_frame_begin(back + 1);
        gdl_net_replaying = replay_to != 0;
    }
    gdl_net_resync_result(1);
    return 1;
}

void gdl_rollback_frame(uint64_t f)
{
    uint64_t now_known, g;
    int main_end, play_end;

    if (on < 0)
        setup();
    gdl_debug_item_chain(f);
    if (!on || session_off())
        return;
    gdl_smooth_frame_end(gdl_frame_replaying);
    gdl_ds_frame_begin(f + 1); /* the frame after this one: its sounds' frame */
    /* Only a main loop frame end can be gone back to (in gameplay, or one
     * leaving it for a menu or a load): the frames of a loop nested in the
     * game's (a dialog's, a load's) run on known pads, and are replayed
     * with the rest when a rollback spans them. Pads are predicted only in
     * gameplay. */
    {
        unsigned m = gdl_netstate_take_marks();
        /* Mark 3 comes just before the main loop's MBEndFrame and in no
         * nested loop. */
        main_end = (m & 8) != 0;
        play_end = main_end && lbl_00BCDF8C == 9;
    }
    if (!first_frame) {
        if (!play_end) {
            known = f;
            predicting = 0;
            return;
        }
        if (getenv("GDL_ROLLBACK_LOG"))
            printf("gdl: rollback: %llu first gameplay frame\n", (unsigned long long)f);
        first_frame = f;
        known = f;
        head = f;
    }
    if (f % 30 == 0) {
        /* Only the frames net.c asks hash_at for (multiples of its
         * HASH_EVERY, 30): hashing every frame end, replays too, cost
         * 0.65 ms a frame on pc64. */
        unsigned h = (unsigned)(f % HIST);
        hist_hash[h] = gdl_statehash_now();
        hist_hash_frame[h] = f + 1;
    }
    if (replay_to) {
        /* A replay's saves skip the cold-page check (about 4 ms each on
         * pc64 without the write tracker) but its last one, which finds any
         * page the replay wrote for the first time; out of a nested loop's
         * frame, a checked save into the spare slot finds them. Such a page
         * drops the replay's slots: a misprediction found a few frames
         * later would have nowhere to go back to and be lost (G3 under
         * GDL_ROLLBACK_SIM=3:1: "can't go back before frame 910"). So the
         * replay runs again from the same slot, whose save came before the
         * page was written: the page is hot now and every save copies it.
         * Should that run drop slots too, a last one checks every save.
         * Checking every replayed save instead cost about 4 ms a replayed
         * frame (G3, 3:1: a rollback 27 ms on the mean, against 13 ms). */
        int last = f >= replay_to;
        if (main_end)
            saved_at[f % HIST] = gdl_netstate_dsave((int)(f % (GDL_NET_RING - 1)),
                                                    last || replay_again >= 2 ? 0 : GDL_NET_NO_CHECK) == 0 ? f + 1 : 0;
        else if (last)
            gdl_netstate_dsave(GDL_NET_RING - 1, 0);
        replayed++;
        if (!last)
            return; /* the next frame replays too */
        replay_to = 0;
        gdl_netstate_skip_draw_now = 0;
        gdl_frame_replaying = 0;
        gdl_smooth_put_right(f);
        gdl_pad_rumble_hold(0); /* the motors as the replays left them */
        gdl_ds_replay_end();
        gdl_ds_frame_begin(f + 1);
        if (on == 2)
            gdl_net_replaying = 0;
        if (gdl_netstate_ddropped() != replay_drops && replay_again < 2) {
            rechecked++;
            if (getenv("GDL_ROLLBACK_LOG"))
                printf("gdl: rollback: at %llu a page first written in the replay from %llu: run again\n",
                       (unsigned long long)f, (unsigned long long)replay_from);
            if (!pending || pending > replay_from + 1)
                pending = replay_from + 1;
            replay_again++;
            if (main_end) {
                if (!go_back(f, f))
                    replay_again = 0;
            } else if (gdl_rollback_top_set && go_back(f, head)) {
                gdl_timer_wait_reset();
                gdl_rollback_jump();
            } else {
                replay_again = 0;
            }
            return;
        }
        replay_again = 0;
        return;
    }
    if (main_end) {
        head = f;
        if (spoil_at && f == spoil_at && on == 2) {
            printf("gdl: rollback: GDL_NET_SPOIL: frame %llu's state spoiled on purpose\n", (unsigned long long)f);
            gdl_statehash_spoil();
        }
        if (on == 2 && gdl_net_resync_want && resync(f))
            return; /* the frames since the checkpoint run again first */
        saved_at[f % HIST] = gdl_netstate_dsave((int)(f % (GDL_NET_RING - 1)), 0) == 0 ? f + 1 : 0;
        if (on == 2)
            ck_take(f);
    }
    if (on == 2) {
        /* Outside the main loop's frame the session runs in lockstep; back
         * in it, ahead by the window again. */
        gdl_net_run_ahead = play_end ? (int)cur_window() : 0;
        if (!play_end)
            gdl_net_wait_final((uint32_t)(f - 1));
        now_known = gdl_net_final_through();
        if (now_known >= f)
            now_known = f - 1;
    } else if (!play_end) {
        now_known = f - 1; /* the sim: every pad known at once */
    } else {
        /* What has arrived: frames up to f - latency, less up to `jitter`. */
        now_known = f > latency ? f - latency : 0;
        if (jitter)
            now_known -= rng() % (jitter + 1);
        if (now_known + cur_window() < f) { /* too far ahead: the real thing waits for the pads */
            stalls++;
            now_known = f - window;
        }
    }
    predicting = play_end;
    if (now_known > known) {
        for (g = known + 1; g <= now_known; g++)
            if (g > first_frame && pads_differ(g)) {
                if (!pending || g < pending)
                    pending = g;
                mispredicts++;
                break;
            }
        known = now_known;
    }
    if (on == 2 && !pending)
        ck_confirm(known);
    if (!pending)
        return;
    if (main_end) {
        go_back(f, f);
        return;
    }
    /* Inside a nested loop: back to the main loop's top, from a frame end
     * of the last main-loop frame run (the nested loop's frames run again). */
    if (gdl_rollback_top_set && go_back(f, head)) {
        if (getenv("GDL_ROLLBACK_LOG"))
            printf("gdl: rollback: jump from a nested frame at %llu\n", (unsigned long long)f);
        gdl_timer_wait_reset();
        gdl_rollback_jump();
    }
}
