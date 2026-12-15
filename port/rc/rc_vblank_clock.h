/* rc_vblank_clock.h -- the guest vblank clock of the frame thread (port/rc/main.cpp rc_frame_ticks). Pure arithmetic,
 * host test port/rc/tests/test_rc_vblank_clock.c.
 * GCM_VSYNC_GATE=1 (runtime patch 7150, the VSYNC flip gate, opt-in): rc_vblank_due, 1001/60000 s beats off
 * QueryPerformanceCounter. Unset or 0: rc_tick16_due, the old 16 ms GetTickCount64 loop's arithmetic, unchanged.
 *
 * Cause [read]: rc_frame_ticks stepped GetTickCount64 milliseconds by 16 per beat, 62.5 beats/s, while the port
 * reports 59.94 Hz to the game (cellVideoOut.c refreshRates 0x0001 = CELL_VIDEO_OUT_REFRESH_RATE_59_94HZ), and the
 * console's NTSC vblank is 60000/1001 Hz. RPCS3 makes the same 1001/60000 s period by default
 * (rpcs3/Emu/RSX/Core/RSXDisplayEngine.cpp start_vblank_thread: vblank_period = 1'000'000 + 1000 us per vblank_rate=60
 * beats, "Vblank NTSC Fixup" on by default in Emu/system_config.h). Anything paced by vblank ran ~4 % fast, and with
 * patch 7150 the flip cap is one flip per beat, so the beat must be the console's.
 *
 * The beat count is computed from the elapsed counter ticks, never accumulated per beat, so it does not drift:
 * beats(t) = floor((t - start) * 60000 / (freq * 1001)), split so that 64 bits never overflow for any realistic
 * counter rate (QPC is 10 MHz on Windows 10+, the Linux compat layer counts nanoseconds). */
#ifndef RC_VBLANK_CLOCK_H
#define RC_VBLANK_CLOCK_H
#include <stdint.h>

#define RC_VBLANK_NUM 60000u   /* beats per RC_VBLANK_DEN seconds: 59.94 Hz NTSC */
#define RC_VBLANK_DEN 1001u

typedef struct {
    uint64_t freq;    /* counter ticks per second */
    uint64_t start;   /* counter at beat 0 */
    uint64_t fired;   /* beats delivered (or written off by a resync) */
} rc_vblank_clock;

static inline void rc_vblank_start(rc_vblank_clock* c, uint64_t freq, uint64_t now)
{
    c->freq = freq ? freq : 1;
    c->start = now;
    c->fired = 0;
}

/* Beats that have begun by counter value `now` (beat 0 begins at start and is not counted). */
static inline uint64_t rc_vblank_beats_at(const rc_vblank_clock* c, uint64_t now)
{
    if (now <= c->start) return 0;
    const uint64_t d = now - c->start, den = c->freq * RC_VBLANK_DEN;
    return (d / den) * RC_VBLANK_NUM + (d % den) * RC_VBLANK_NUM / den;
}

/* How many beats to deliver now, at most `max`. A backlog of more than `max` (the thread was descheduled, a debugger
 * stopped it) delivers `max` and writes the rest off, as the old 16 ms loop's "fell too far behind -- resync" did. */
static inline unsigned rc_vblank_due(rc_vblank_clock* c, uint64_t now, unsigned max)
{
    const uint64_t b = rc_vblank_beats_at(c, now);
    if (b <= c->fired) return 0;
    const uint64_t due = b - c->fired;
    c->fired = b;
    return due > max ? max : (unsigned)due;
}

/* The switch, parsed as the runtime's gcm_vsync_gate_on does: set, not empty, not starting with '0'. */
static inline int rc_vsync_gate_env(const char* e)
{
    return (e && *e && *e != '0') ? 1 : 0;
}

/* The old clock (GCM_VSYNC_GATE unset or 0), the arithmetic of the pre-7150 rc_frame_ticks loop moved here unchanged:
 * one beat per 16 ms of GetTickCount64 that has begun (62.5 Hz), at most 240 per call; at 240 the next beat re-bases
 * on `now` ("fell too far behind -- resync"). Returns the beats to deliver; *next is the old s_fc_next_tick. */
static inline unsigned rc_tick16_due(uint64_t* next, uint64_t now)
{
    unsigned fired = 0;
    while ((long long)(now - *next) >= 0 && fired < 240) {
        *next += 16;             /* ~60 Hz */
        fired++;
    }
    if (fired >= 240) *next = now;   /* fell too far behind -- resync */
    return fired;
}

#endif
