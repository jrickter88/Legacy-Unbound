/* timer: under the fixed clock, timeSetEvent callbacks run from
 * gdl_timer_frame at exact frames; GetTickCount's busy-wait rule. With the
 * argument "live" (GDL_FIXED_CLOCK=0), a real SDL timer fires. */
#include "gdl_platform.h"
#include "xdk/xapi.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>

#include "check.h"

#define MAX_LOG 64

static struct {
    UINT id;
    DWORD_PTR user;
    uint64_t frame;
} fired[MAX_LOG];
static int nfired;
static UINT periodic_id, replacement_id;

static void __stdcall on_timer(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR dw1, DWORD_PTR dw2)
{
    (void)msg;
    (void)dw1;
    (void)dw2;
    if (nfired < MAX_LOG) {
        fired[nfired].id = id;
        fired[nfired].user = user;
        fired[nfired].frame = gdl_clock_frame();
        nfired++;
    }
}

/* Kills itself on its first run and sets a one-shot in its place. */
static void __stdcall self_killer(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR dw1, DWORD_PTR dw2)
{
    on_timer(id, msg, user, dw1, dw2);
    CHECK_EQ(timeKillEvent(id), TIMERR_NOERROR);
    replacement_id = timeSetEvent(20, 1, on_timer, 99, TIME_ONESHOT);
}

static SDL_atomic_t live_count;

static void __stdcall live_timer(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR dw1, DWORD_PTR dw2)
{
    (void)id;
    (void)msg;
    (void)user;
    (void)dw1;
    (void)dw2;
    SDL_AtomicAdd(&live_count, 1);
}

/* What gdl_platform_end_frame does. */
static void end_frame(void)
{
    gdl_timer_frame();
    gdl_clock_advance_frame();
}

static int live_run(void)
{
    UINT id;

    CHECK(!gdl_config.fixed_clock);
    SDL_Init(SDL_INIT_TIMER);
    gdl_clock_init(0);
    id = timeSetEvent(5, 1, live_timer, 0, TIME_PERIODIC);
    CHECK(id != 0);
    for (int i = 0; i < 400 && SDL_AtomicGet(&live_count) < 3; i++)
        SDL_Delay(5);
    CHECK(SDL_AtomicGet(&live_count) >= 3);
    CHECK_EQ(timeKillEvent(id), TIMERR_NOERROR);

    /* GDL_FRAME_SLEEP: MBEndFrame's wait for 34 ticks, as patched. The
     * count still reaches the target, never early, and on a PC, Mac or
     * Linux most of the wait went in sleeps: every try. Never more than a
     * few ms late: a CI machine running other builds can wake a sleep late
     * now and then (once 10+ ms on the PC), so each frame has up to five
     * tries and one in time is enough. A wait that is late every time, the
     * bug this guards, still fails. */
    for (int frame = 0; frame < 3; frame++) {
        DWORD best = 0xFFFFFFFFu;

        for (int attempt = 0; attempt < 5 && best >= 10; attempt++) {
            uint64_t n0, n1, slept0, slept1, margin, t0;
            DWORD start = GetTickCount(), target = start + 34, t;

            gdl_timer_sleep_stats(&n0, &slept0, &margin);
            t0 = gdl_clock_us();
            gdl_timer_frame_wait(target);
            do
                t = GetTickCount();
            while (t - start < 34);
            gdl_timer_sleep_stats(&n1, &slept1, &margin);
            CHECK(gdl_clock_us() - t0 >= 33000u);
#if !defined(__SWITCH__) && !defined(__ANDROID__)
            CHECK(n1 > n0);
            CHECK(slept1 - slept0 >= 20000u);
#endif
            if (t - target < best)
                best = t - target;
            if (t - target >= 10)
                printf("xapi_timer_live: frame %d try %d woke %lu ms late\n", frame, attempt,
                       (unsigned long)(t - target));
        }
        CHECK(best < 10); /* late on all five tries: the wait itself is late */
    }
    SDL_Quit();
    return check_result("xapi_timer_live");
}

int main(int argc, char **argv)
{
    static const uint64_t periodic_frames[] = {1, 2, 3, 4, 5, 7};
    UINT oneshot_id, killer_id;
    int i, n;

    gdl_config_load();
    if (argc > 1 && strcmp(argv[1], "live") == 0)
        return live_run();
    CHECK(gdl_config.fixed_clock);
    gdl_clock_init(1);

    /* The game's sound timer: 20 ms, periodic. And a 50 ms one-shot. */
    CHECK(timeSetEvent(0, 1, on_timer, 0, TIME_PERIODIC) == 0);
    CHECK(timeSetEvent(20, 1, NULL, 0, TIME_PERIODIC) == 0);
    periodic_id = timeSetEvent(20, 1, on_timer, 7, TIME_PERIODIC);
    oneshot_id = timeSetEvent(50, 1, on_timer, 8, TIME_ONESHOT);
    CHECK(periodic_id != 0 && oneshot_id != 0 && periodic_id != oneshot_id);

    /* Frames end at 16.7, 33.3, 50, 66.7, 83.3, 100, 116.7, 133.3 ms: due
     * times 20, 40, 60, 80, 100 and 120 fall in frames 1, 2, 3, 4, 5, 7. */
    for (i = 0; i < 8; i++)
        end_frame();
    n = 0;
    for (i = 0; i < nfired; i++)
        if (fired[i].id == periodic_id) {
            CHECK(n < 6 && fired[i].frame == periodic_frames[n]);
            CHECK_EQ(fired[i].user, 7);
            n++;
        }
    CHECK_EQ(n, 6);
    /* In frame 2 the periodic one (due 40) runs before the one-shot (50). */
    CHECK_EQ(nfired, 7);
    CHECK_EQ(fired[2].id, oneshot_id);
    CHECK_EQ(fired[2].frame, 2);
    CHECK_EQ(fired[1].frame, 2);
    CHECK_EQ(timeKillEvent(oneshot_id), MMSYSERR_INVALPARAM); /* already gone */

    /* Killed: nothing more. */
    CHECK_EQ(timeKillEvent(periodic_id), TIMERR_NOERROR);
    nfired = 0;
    for (i = 0; i < 6; i++)
        end_frame();
    CHECK_EQ(nfired, 0);

    /* A callback that kills itself and sets a new timer. Frame 14 ends at
     * 250 ms; set at 233.3 ms + 5 ms, it runs there, and its 20 ms
     * replacement (due 253.3) at the end of frame 15 (266.7 ms). A timer
     * set from a callback still runs this frame if it falls due in it. */
    CHECK_EQ(gdl_clock_frame(), 14);
    killer_id = timeSetEvent(5, 1, self_killer, 1, TIME_PERIODIC);
    end_frame();
    CHECK_EQ(nfired, 1);
    CHECK_EQ(fired[0].id, killer_id);
    CHECK_EQ(fired[0].frame, 14);
    CHECK(replacement_id != 0);
    end_frame();
    CHECK_EQ(nfired, 2);
    CHECK_EQ(fired[1].id, replacement_id);
    CHECK_EQ(fired[1].user, 99);
    CHECK_EQ(fired[1].frame, 15);
    end_frame();
    CHECK_EQ(nfired, 2);

    /* GetTickCount: frame 17 starts at 283 ms. A 1000 ms busy-wait in one
     * frame ends after 1000 calls; the count then holds until the clock
     * catches up, and never goes back. */
    {
        DWORD start = GetTickCount(), t = start, prev;
        int calls = 0;
        CHECK_EQ(start, 283);
        while (t < start + 1000) {
            t = GetTickCount();
            calls++;
        }
        CHECK_EQ(calls, 1000);
        end_frame();
        prev = t;
        CHECK_EQ(GetTickCount(), prev); /* 300 ms by the clock, but held */
        for (i = 0; i < 70; i++)
            end_frame();
        /* Frame 88 starts at 1466 ms, past the 1283 the count reached. */
        CHECK_EQ(GetTickCount(), 1466);
    }

    /* Vsync's game time at 60 Hz, two vblanks (33.3 ms) a frame: the 34 ms
     * wait ends 3 ms early, at 30.3 ms; a swap on time at 33.3 ms, or one
     * vblank late at 50 ms, is 34 ms; past 66.7 ms real time comes back. */
    CHECK_EQ(gdl_vsync_game_us(0, 33333), 0);
    CHECK_EQ(gdl_vsync_game_us(15167, 33333), 17000);
    CHECK_EQ(gdl_vsync_game_us(30333, 33333), 34000);
    CHECK_EQ(gdl_vsync_game_us(30332, 33333) < 34000, 1);
    CHECK_EQ(gdl_vsync_game_us(33333, 33333), 34000);
    CHECK_EQ(gdl_vsync_game_us(50000, 33333), 34000);
    CHECK_EQ(gdl_vsync_game_us(66666 + 500, 33333), 34500);
    /* A longer lead ends the wait sooner: 34 ms of game time at 26.3 ms. */
    CHECK_EQ(gdl_vsync_game_lead_us(26333, 33333, 7000), 34000);
    CHECK_EQ(gdl_vsync_game_lead_us(26332, 33333, 7000) < 34000, 1);
    CHECK_EQ(gdl_vsync_game_lead_us(30333, 33333, 3000), gdl_vsync_game_us(30333, 33333));
    /* The first vblank after now on a 16.67 ms grid, from a vblank before
     * now or after it. */
    CHECK_EQ(gdl_vsync_next_vblank(100000, 90000, 16667), 106667);
    CHECK_EQ(gdl_vsync_next_vblank(106667, 90000, 16667), 123334);
    CHECK_EQ(gdl_vsync_next_vblank(100000, 150000, 16667), 116666);
    CHECK_EQ(gdl_vsync_next_vblank(100000, 133334, 16667), 116667);
    CHECK_EQ(gdl_vsync_next_vblank(100000, 105000, 16667), 105000);
    CHECK_EQ(gdl_vsync_next_vblank(100000, 90000, 0), 100000);
    /* Never back: monotonic over a frame and a long stall. */
    {
        uint64_t e, last = 0;
        for (e = 0; e < 200000; e += 7) {
            uint64_t g = gdl_vsync_game_us(e, 34722);
            CHECK(g >= last);
            last = g;
        }
    }
    return check_result("xapi_timer");
}
