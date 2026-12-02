/* Host test for R&C patch 7132: PAD_SCRIPT2 / PAD_SCRIPT2_FILE drive port 1 (ported from jsp 7011). It runs cellPad.c's
 * own code, cut from the patched cellPad.c by run_pad_script2_test.sh: pad_script2_set / pad_port_on (the port-1
 * connection rule) and the script parser, player, anchor slots and pad_script_load_env (the env loader), not copies.
 * Mode (argv[1]) is the environment the run script set up; the env is read once per process, so each mode is its own run.
 *  unset: only PAD_SCRIPT -- port 1 is disconnected (as before), script 1 loads nothing, script 0 plays and its anchor
 *         fires as before; a host pad on port 1 still connects it.
 *  both:  PAD_SCRIPT (anchor A) and PAD_SCRIPT2_FILE (anchor B) -- port 1 connected (2..6 not), two scripts with their
 *         own events, holds and anchors: B's open fires B only, A's open fires A only, each script's masks are its own.
 *  text2: PAD_SCRIPT2 text only -- port 1 connected, script 0 not loaded, script 1 plays.
 *  parse FILE...: each pad file parses with no bad token and at most one anchor (the co-op drafts in tools/pad).
 * No game data. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the cut pad_port_on reads s_host_state[i].connected */
static struct { int connected; } s_host_state[7];

#define PAD_ANCHOR_NO_FS_HOOK 1
#include "pad_port_cut.inc"
#include "pad_script_cut.inc"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static PadScript sc[2];

static unsigned poll(int i, double now)
{
    unsigned m = 0; unsigned char ax[6] = {0}; int ax_set = 0;
    pad_script_poll(&sc[i], now, &m, ax, &ax_set);
    return m | (ax_set && ax[0] > 192 ? 0x10000u : 0u) | (ax_set && ax[1] < 64 ? 0x20000u : 0u);   /* 16: LS right, 17: LS up */
}

static const char* A = "/dev_hdd0/game/X/USRDIR/packed/levels/luminopolis/level_uncached.psarc";
static const char* B = "/dev_hdd0/game/X/USRDIR/ui/screens/hud_global.gfx";

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "";
    if (!strcmp(mode, "parse")) {
        for (int k = 2; k < argc; k++) {
            char* txt = pad_script_read_file(argv[k]);
            PadScript p; memset(&p, 0, sizeof p);
            CHECK(txt != NULL, "cannot read %s", argv[k]);
            if (!txt) continue;
            pad_script_parse(&p, txt); free(txt);
            CHECK(p.n > 0 && p.bad == 0 && p.dropped == 0, "%s: %d events, %d bad, %d dropped", argv[k], p.n, p.bad, p.dropped);
            printf("parse %s: %d event(s), anchor %s\n", argv[k], p.n, p.anchor.set ? p.anchor.text : "-");
        }
    } else if (!strcmp(mode, "unset")) {
        CHECK(pad_port_on(0) == 1, "port 0 not on");
        CHECK(pad_port_on(1) == 0, "port 1 on without PAD_SCRIPT2 and without a host pad");
        CHECK(pad_port_on(2) == 0, "port 2 on");
        s_host_state[1].connected = 1;
        CHECK(pad_port_on(1) == 1, "a host pad on port 1 no longer connects it");
        s_host_state[1].connected = 0;
        CHECK(pad_script_load_env(&sc[0], 0) == 1 && sc[0].n == 3 && sc[0].inst == 0, "script 0: n %d", sc[0].n);
        CHECK(pad_script_load_env(&sc[1], 1) == 0 && sc[1].n == 0, "script 1 loaded without PAD_SCRIPT2: n %d", sc[1].n);
        CHECK(s_anchor_script[0] == &sc[0] && s_anchor_script[1] == NULL, "anchor slots %p %p", (void*)s_anchor_script[0],
              (void*)s_anchor_script[1]);
        CHECK(poll(0, 10.0) & 0x0008, "script 0 START at 10 s");
        CHECK(!(poll(0, 100.0) & 0x4000), "script 0 anchored CROSS before its anchor");
        pad_script_fs_note(A);
        CHECK(!(poll(0, 101.0) & 0x4000) && sc[0].anchor.resolved && sc[0].anchor.at == 101.0, "anchor A resolved at 101 s");
        CHECK(poll(0, 106.0) & 0x4000, "script 0 anchored CROSS at A+5");
    } else if (!strcmp(mode, "both")) {
        CHECK(pad_port_on(0) == 1 && pad_port_on(1) == 1, "ports 0/1: %d %d (want 1 1)", pad_port_on(0), pad_port_on(1));
        for (int i = 2; i < 7; i++) CHECK(pad_port_on(i) == 0, "port %d on", i);
        CHECK(pad_script_load_env(&sc[0], 0) == 1 && sc[0].n == 3 && sc[0].bad == 0, "script 0: n %d bad %d", sc[0].n, sc[0].bad);
        CHECK(pad_script_load_env(&sc[1], 1) == 1 && sc[1].n == 4 && sc[1].bad == 0 && sc[1].inst == 1,
              "script 1: n %d bad %d inst %d", sc[1].n, sc[1].bad, sc[1].inst);
        CHECK(sc[0].anchor.set && strstr(A, sc[0].anchor.text) && sc[1].anchor.set && strstr(B, sc[1].anchor.text),
              "anchor texts '%s' '%s'", sc[0].anchor.text, sc[1].anchor.text);
        CHECK(s_anchor_script[0] == &sc[0] && s_anchor_script[1] == &sc[1], "each script has its own anchor slot");
        /* unanchored: each script's own events on the shared clock */
        unsigned m0 = poll(0, 10.0), m1 = poll(1, 10.0);
        CHECK((m0 & 0x0008) && !(m0 & 0x0040), "port 0 at 10 s: 0x%X (want START only)", m0);
        CHECK(m1 == 0, "port 1 at 10 s: 0x%X (want nothing)", m1);
        m0 = poll(0, 12.0); m1 = poll(1, 12.0);
        CHECK((m1 & 0x0040) && !(m1 & 0x0008), "port 1 at 12 s: 0x%X (want DOWN only)", m1);
        CHECK(!(m0 & 0x0040), "port 0 at 12 s got port 1's DOWN: 0x%X", m0);
        /* anchors: B (script 1's) first */
        pad_script_fs_note(B);
        CHECK(!sc[0].anchor.hit && sc[1].anchor.hit, "B's open: hit %d %d (want 0 1)", sc[0].anchor.hit, sc[1].anchor.hit);
        m0 = poll(0, 50.0); m1 = poll(1, 50.0);
        CHECK(sc[1].anchor.resolved && sc[1].anchor.at == 50.0 && !sc[0].anchor.resolved, "B resolved at 50 s, A not");
        m0 = poll(0, 53.0); m1 = poll(1, 53.0);
        CHECK((m1 & 0x4000) && !(m0 & 0x4000), "at B+3 port 1 CROSS 0x%X, port 0 0x%X", m1, m0);
        m0 = poll(0, 55.5); m1 = poll(1, 55.5);
        CHECK((m1 & 0x10000) && !(m0 & 0x10000), "at B+5.5 port 1 stick right 0x%X, port 0 0x%X", m1, m0);
        m0 = poll(0, 90.0);
        CHECK(!(m0 & 0x4000) && !(m0 & 0x20000), "port 0's anchored events fired before A: 0x%X", m0);
        pad_script_fs_note(A);
        CHECK(sc[0].anchor.hit, "A's open did not hit script 0's anchor");
        poll(0, 100.0); poll(1, 100.0);
        CHECK(sc[0].anchor.at == 100.0 && sc[1].anchor.at == 50.0, "anchors at %.1f %.1f (want 100 50)", sc[0].anchor.at, sc[1].anchor.at);
        m0 = poll(0, 102.0); m1 = poll(1, 102.0);
        CHECK((m0 & 0x20000) && !(m1 & 0x20000), "at A+2 port 0 stick up 0x%X, port 1 0x%X", m0, m1);
        m0 = poll(0, 106.0); m1 = poll(1, 106.0);   /* 0's stick hold (1 s) over, its CROSS at A+5; 1's events all done */
        CHECK((m0 & 0x4000) && !(m0 & 0x20000) && !(m1 & 0x4000), "at A+6 port 0 0x%X, port 1 0x%X", m0, m1);
        pad_script_fs_note(B);   /* a second open of B moves nothing */
        CHECK(sc[1].anchor.at == 50.0, "a second open moved anchor B");
    } else if (!strcmp(mode, "text2")) {
        CHECK(pad_port_on(1) == 1, "port 1 off with PAD_SCRIPT2 text");
        CHECK(pad_script_load_env(&sc[0], 0) == 0 && sc[0].n == 0, "script 0 loaded without PAD_SCRIPT");
        CHECK(pad_script_load_env(&sc[1], 1) == 1 && sc[1].n == 2, "script 1: n %d", sc[1].n);
        CHECK(poll(1, 3.0) & 0x0008, "port 1 START at 3 s");
        CHECK(poll(1, 7.0) & 0x10000, "port 1 stick right at 6 s, held");
    } else {
        printf("usage: test_pad_script2 unset|both|text2|parse FILE...\n");
        return 2;
    }
    if (fails) { printf("test_pad_script2 %s: %d check(s) FAILED\n", mode, fails); return 1; }
    printf("test_pad_script2 %s: all checks pass\n", mode);
    return 0;
}
