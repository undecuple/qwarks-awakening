/* Host test for port/rc/rc_vblank_clock.h: the frame thread's 59.94 Hz vblank clock (with runtime patch 7150).
 * Counter rates: 10 MHz (QPC on Windows 10+), 1 GHz (the Linux compat layer counts ns), 3.579545 MHz (old ACPI PM
 * timer QPC). Checks: 10 s = 599 beats (60000/1001 Hz; the old 16 ms steps gave 625), one hour stepped 1 ms at a time
 * delivers exactly floor(3600 * 60000 / 1001) = 215784 beats (no drift), a 300-beat stall delivers 240 and writes the
 * rest off (no burst after it), beat boundaries land on 1001/60 ms, and 30 days at 1 GHz matches a 128-bit reference.
 * Off path (GCM_VSYNC_GATE unset/0): rc_tick16_due against old_rc_frame_ticks below, the pre-7150 loop of
 * port/rc/main.cpp rc_frame_ticks copied as it was (ticks replaced by a counter), on 200000 random clock reads: the
 * same beats per call and the same s_fc_next_tick after every call. The switch parse: unset/""/"0..." off, else on. */
#include "rc_vblank_clock.h"
#include <stdio.h>

static int fails;
static void check(int ok, const char* what)
{
    printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    fails += !ok;
}

static uint64_t ref_beats(uint64_t freq, uint64_t d)
{
    return (uint64_t)(((unsigned __int128)d * RC_VBLANK_NUM) / ((unsigned __int128)freq * RC_VBLANK_DEN));
}

/* The pre-7150 rc_frame_ticks (main.cpp at b730eca6), its tick body replaced by `ticks++`. */
static uint64_t s_old_next;
static unsigned long long s_old_ticks;
static void old_rc_frame_ticks(uint64_t now)
{
    int fired = 0;
    while ((long long)(now - s_old_next) >= 0 && fired < 240) {
        s_old_ticks++;
        s_old_next += 16;             /* ~60 Hz */
        fired++;
    }
    if (fired >= 240) s_old_next = now;   /* fell too far behind -- resync */
}

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

int main(void)
{
    /* Off path: unchanged, step for step. Clock reads advance 0-40 ms, sometimes 0-8 s (stalls past 240 beats), and
     * once in a while go back (GetTickCount64 never does; the old loop's signed compare is kept either way). */
    { uint64_t next = 5000, now = 5000; unsigned long long ticks = 0; int same = 1, resyncs = 0;
      s_old_next = 5000; s_old_ticks = 0;
      for (int i = 0; i < 200000 && same; i++) {
          const uint64_t r = rnd();
          if (r % 97 == 0) now += r % 8000; else if (r % 1009 == 0) now -= r % 30; else now += r % 41;
          const unsigned d = rc_tick16_due(&next, now);
          if (d == 240) resyncs++;
          ticks += d;
          old_rc_frame_ticks(now);
          if (ticks != s_old_ticks || next != s_old_next) same = 0;
      }
      char what[160];
      snprintf(what, sizeof what, "off path: rc_tick16_due = the old loop on 200000 reads (%llu beats, %d resyncs)",
               ticks, resyncs);
      check(same && resyncs > 0, what); }
    check(!rc_vsync_gate_env(NULL) && !rc_vsync_gate_env("") && !rc_vsync_gate_env("0") && !rc_vsync_gate_env("00") &&
          rc_vsync_gate_env("1") && rc_vsync_gate_env("yes"), "GCM_VSYNC_GATE parse: unset, empty, 0 off; 1 on");

    const uint64_t freqs[3] = { 10000000ull, 1000000000ull, 3579545ull };
    for (int k = 0; k < 3; k++) {
        const uint64_t f = freqs[k], t0 = 123456789ull;
        rc_vblank_clock c;
        char what[160];
        rc_vblank_start(&c, f, t0);
        check(rc_vblank_due(&c, t0, 240) == 0, "no beat at the start");
        snprintf(what, sizeof what, "freq %llu: 10 s = 599 beats (59.94 Hz)", (unsigned long long)f);
        check(rc_vblank_beats_at(&c, t0 + 10 * f) == 599, what);

        /* One hour in 1 ms steps, summing what each call delivers. */
        uint64_t sum = 0, maxd = 0;
        const uint64_t ms = f / 1000;
        for (uint64_t i = 1; i <= 3600ull * 1000; i++) {
            const unsigned d = rc_vblank_due(&c, t0 + i * ms, 240);
            sum += d;
            if (d > maxd) maxd = d;
        }
        const uint64_t want = ref_beats(f, 3600ull * 1000 * ms);
        snprintf(what, sizeof what, "freq %llu: 1 h in 1 ms steps delivers %llu beats (want %llu), at most 1 per step",
                 (unsigned long long)f, (unsigned long long)sum, (unsigned long long)want);
        check(sum == want && (f % 1000 || want == 215784) && maxd == 1, what);

        /* A 300-beat stall (about 5 s): 240 now, nothing owed afterwards. */
        const uint64_t t1 = t0 + 3600ull * 1000 * ms, stall = (300ull * f * RC_VBLANK_DEN + RC_VBLANK_NUM - 1) / RC_VBLANK_NUM;
        const unsigned d1 = rc_vblank_due(&c, t1 + stall, 240);
        const unsigned d2 = rc_vblank_due(&c, t1 + stall + 1, 240);
        snprintf(what, sizeof what, "freq %llu: a 300-beat stall delivers 240 (%u) and writes the rest off (%u)",
                 (unsigned long long)f, d1, d2);
        check(d1 == 240 && d2 == 0, what);
    }

    /* Beat boundaries at 1 GHz: beat n begins at ceil(n * 1001e9 / 60000) ns. */
    { rc_vblank_clock c; rc_vblank_start(&c, 1000000000ull, 0);
      int ok = 1;
      for (uint64_t n = 1; n <= 2000; n++) {
          const uint64_t edge = (n * 1001ull * 1000000000ull + 59999ull) / 60000ull;
          if (rc_vblank_beats_at(&c, edge) != n || rc_vblank_beats_at(&c, edge - 1) != n - 1) ok = 0;
      }
      check(ok, "1 GHz: beat n begins exactly at n * 1001/60 ms (2000 beats)"); }

    /* 30 days at 1 GHz (2.6e15 ticks; a plain d * 60000 still fits, freq * 1001 * d would not). */
    { rc_vblank_clock c; rc_vblank_start(&c, 1000000000ull, 5);
      const uint64_t d = 30ull * 86400ull * 1000000000ull + 777;
      check(rc_vblank_beats_at(&c, 5 + d) == ref_beats(1000000000ull, d), "30 days at 1 GHz matches the 128-bit reference"); }

    /* A counter that reads before the start (should not happen on one thread) delivers nothing. */
    { rc_vblank_clock c; rc_vblank_start(&c, 10000000ull, 1000);
      check(rc_vblank_due(&c, 10, 240) == 0, "a counter before the start delivers nothing"); }

    printf("[rc_vblank_clock] %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
