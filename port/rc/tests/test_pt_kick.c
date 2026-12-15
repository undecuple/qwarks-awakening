/* Host test for R&C patch 7149: a PSO miss wakes the template scout (rsx_pt_kick.h, the code that ships).
 *
 * A fake sleep advances a clock and can set the kick flag or the stop flag at a given time, so each case checks what
 * the scout's wait returns and after how many milliseconds. The timer cases also hold the wait to the loop it replaced
 * (patch 2071: 'for (w = 0; w < wait_ms && !stop; w += 50) Sleep(50)', the same sleeps for any wait_ms).
 * run_pt_kick_test.sh builds this against mutated copies of the header too; each mutant must fail. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "rsx_pt_kick.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

static rsx_pt_kick K;
static volatile int stop;
static unsigned clock_ms, sleeps, kick_at, stop_at;   /* kick_at/stop_at: 0 = never */
static void fake_sleep(unsigned ms)
{
    sleeps++;
    clock_ms += ms;
    if (kick_at && clock_ms >= kick_at) { rsx_pt_kick_miss(&K, 1, 1, 0, 1); kick_at = 0; }
    if (stop_at && clock_ms >= stop_at) stop = 1;
}
static void reset(void)
{
    memset(&K, 0, sizeof K);
    stop = 0; clock_ms = sleeps = kick_at = stop_at = 0;
}
/* The loop the wait replaced, counted in sleeps. */
static unsigned old_loop_sleeps(unsigned wait_ms)
{
    unsigned n = 0;
    for (unsigned w = 0; w < wait_ms; w += 50) n++;
    return n;
}

int main(void)
{
    /* the timer: 1.5 s, 5 s after 40 passes, 15 s after 200, at least 3x the last pass */
    CHECK(rsx_pt_scout_backoff_ms(0, 0) == 1500, "backoff(0)");
    CHECK(rsx_pt_scout_backoff_ms(40, 0) == 1500, "backoff(40)");
    CHECK(rsx_pt_scout_backoff_ms(41, 0) == 5000, "backoff(41)");
    CHECK(rsx_pt_scout_backoff_ms(200, 0) == 5000, "backoff(200)");
    CHECK(rsx_pt_scout_backoff_ms(201, 0) == 15000, "backoff(201)");
    CHECK(rsx_pt_scout_backoff_ms(0, 1000000ull) == 3000, "backoff(0, 1 s pass) = %u", rsx_pt_scout_backoff_ms(0, 1000000ull));
    CHECK(rsx_pt_scout_backoff_ms(41, 2000000ull) == 6000, "backoff(41, 2 s pass)");
    CHECK(rsx_pt_scout_backoff_ms(41, 1000000ull) == 5000, "backoff(41, 1 s pass)");
    /* the floor: 3x the last pass, at least one step */
    CHECK(rsx_pt_scout_floor_ms(0, 50) == 50, "floor(0)");
    CHECK(rsx_pt_scout_floor_ms(100000ull, 50) == 300, "floor(100 ms pass) = %u", rsx_pt_scout_floor_ms(100000ull, 50));

    /* no kick: the old loop, sleep for sleep */
    static const unsigned waits[] = { 50, 1500, 1501, 3000, 5000, 15000, 6123 };
    for (unsigned i = 0; i < sizeof waits / sizeof waits[0]; i++) {
        reset();
        const int r = rsx_pt_scout_wait(&K, &stop, waits[i], 50, 50, fake_sleep);
        CHECK(r == RSX_PT_WAIT_TIMER && sleeps == old_loop_sleeps(waits[i]),
              "no kick, wait %u: r=%d sleeps=%u (old loop %u)", waits[i], r, sleeps, old_loop_sleeps(waits[i]));
    }
    /* stop mid-wait */
    reset(); stop_at = 700;
    { const int r = rsx_pt_scout_wait(&K, &stop, 5000, 50, 50, fake_sleep);
      CHECK(r == RSX_PT_WAIT_STOP && clock_ms == 700 && sleeps == old_loop_sleeps(700), "stop at 700: r=%d clock=%u", r, clock_ms); }

    /* the walker side */
    reset();
    CHECK(rsx_pt_kick_miss(&K, 0, 1, 0, 10) == 0 && !K.pending && !K.kicks, "kick off must not set the flag");
    CHECK(rsx_pt_kick_miss(&K, 1, 0, 0, 10) == 0 && !K.pending, "no scout: no kick");
    CHECK(rsx_pt_kick_miss(&K, 1, 1, 10, 10) == 0 && !K.pending, "every record queued: no kick");
    CHECK(rsx_pt_kick_miss(&K, 1, 1, 9, 10) == 1 && K.pending == 1 && K.kicks == 1, "a miss with unqueued records kicks");
    rsx_pt_kick_consume(&K);
    CHECK(K.pending == 0, "a pass consumes the kick");

    /* a kick made before the wait ends it at the floor, not before */
    reset(); rsx_pt_kick_miss(&K, 1, 1, 0, 1);
    { const int r = rsx_pt_scout_wait(&K, &stop, 5000, 300, 50, fake_sleep);
      CHECK(r == RSX_PT_WAIT_KICK && clock_ms == 300 && K.pending == 0 && K.taken == 1,
            "kick before the wait, floor 300: r=%d clock=%u pending=%ld", r, clock_ms, K.pending); }
    /* a kick during the wait ends it at once when past the floor */
    reset(); kick_at = 1000;
    { const int r = rsx_pt_scout_wait(&K, &stop, 5000, 300, 50, fake_sleep);
      CHECK(r == RSX_PT_WAIT_KICK && clock_ms == 1000, "kick at 1000 ms: r=%d clock=%u", r, clock_ms); }
    /* a floor longer than the timer: the timer wins and the kick stays pending for the next pass */
    reset(); rsx_pt_kick_miss(&K, 1, 1, 0, 1);
    { const int r = rsx_pt_scout_wait(&K, &stop, 100, 300, 50, fake_sleep);
      CHECK(r == RSX_PT_WAIT_TIMER && clock_ms == 100 && K.pending == 1, "floor 300 > wait 100: r=%d clock=%u", r, clock_ms); }
    /* stop wins over a pending kick */
    reset(); rsx_pt_kick_miss(&K, 1, 1, 0, 1); stop = 1;
    CHECK(rsx_pt_scout_wait(&K, &stop, 5000, 50, 50, fake_sleep) == RSX_PT_WAIT_STOP && sleeps == 0, "stop before a kick");

    if (fails) { fprintf(stderr, "%d of %d checks failed\n", fails, checks); return 1; }
    printf("ok %d checks\n", checks);
    return 0;
}
