/* Host test for R&C patch 7062: PAD_SCRIPT anchors ("@fs:TEXT", libs/input/pad_script_anchor.h). It runs cellPad.c's
 * own script parser and player (pad_script_parse / pad_script_poll, cut from the patched cellPad.c by
 * run_pad_anchor_test.sh), not a copy.
 * 1. Parse: events after the anchor are marked anchored, events before it are not; the anchor text ends at a separator;
 *    an unknown kind and an empty text count as unparsable (7133: a second anchor starts part 2 of a chain).
 * 2. Play: unanchored events fire on the pad clock as before; anchored events never fire before the anchor, however
 *    late; an open of another path does not fire it; the first matching open fires it at the next poll and the
 *    anchored events then fire at anchor + t; a later matching open does not move it.
 * 3. The same events without the anchor fire at their absolute seconds (the control: the anchor is what holds them).
 * 4. fixtures/pad/tods-newgame-anchored.txt (argv[1]) parses with no bad token: the 6 menu events unanchored, the rest
 *    anchored to Metropolis' streaming_sound.dat.
 * 5. R&C patch 7064, the frame clock (pad_anchor_frame_clock, 60 flips = 1 s): anchored events and their holds count
 *    flips since the anchor whatever the wall clock does; unanchored events stay on the pad clock.
 * 6. R&C patch 7133, chained anchors: the parts fire in order, each timed from its own anchor; an open counts only for
 *    the armed anchor (a later part's text opened early, or opened in the poll interval in which the previous anchor
 *    was noted, does not fire it); a text opened repeatedly fires each part on its next open after the previous
 *    anchor; an anchor that never fires holds its part and every later part; fired parts play in parallel; per-part
 *    frame clock; the load and fire log lines (checked by run_pad_anchor_test.sh: a one-anchor script's lines are
 *    7062's byte for byte, a chain's carry "k/N").
 * 8. R&C patch 7136: at most one digital event fires per poll and never onto its own buttons still down: two DOWNs
 *    due together after a polling gap give two presses (the 11-30 CHEATS miss); different buttons fire on successive
 *    polls; a stick event is not held back; a re-press of a held button waits for a poll with it up. Section 3's
 *    control fires its two digital events on two polls.
 * 7. The chained A4O pads (argv[2..], fixtures/pad/a4o-save-loc-*.txt and a4o-coop-p1/p2.txt): parse with no bad token,
 *    the CONTINUE before the first anchor, and replay a fixture of the port's opens in the order and at the seconds of
 *    a port run of location 7 (guest paths as the port's cellFsOpen / sys_fs_open see them, with the decoys: the
 *    install copy's opens of every menu bank, the lobby's level_uncached, each menu echo before the next screen's
 *    movie, the character-select and launch echoes): every anchor fires on its own screen's open, and every event fires.
 * 9. (2026-12-09) fixtures/pad/qfb-newgame-play.txt (chain: A = the USRDIR/game.psarc probe after the install, B = the
 *    next prologue level_textures open) and rc2-newgame-play.txt (one anchor, level0/sound.bnk): parse with no bad token,
 *    replay qfb-s1's / rc2-play3's open order with the install copies and the boot sound bank as decoys: each anchor
 *    fires on its own open, every event fires, the level part starts at B + its first second.
 * No game data. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAD_ANCHOR_NO_FS_HOOK 1
#include "pad_script_cut.inc"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static PadScript s;

static unsigned poll_at(double now, int* fired)
{
    unsigned m = 0; unsigned char ax[6] = {0}; int ax_set = 0;
    *fired = pad_script_poll(&s, now, &m, ax, &ax_set);
    return m | (ax_set && ax[1] < 64 ? 0x10000u : 0u);   /* bit 16: left stick up held */
}

static int pad_script_poll_quiet(PadScript* p, double now)   /* the events fired (their log lines still print) */
{
    unsigned m = 0; unsigned char ax[6] = {0}; int ax_set = 0;
    return pad_script_poll(p, now, &m, ax, &ax_set);
}

int main(int argc, char** argv)
{
    static const char* LVL = "/dev_hdd0/game/BCUS98127/USRDIR/built/levels/metropolis/streaming_sound.dat";
    /* 1. parse */
    memset(&s, 0, sizeof s);
    pad_script_parse(&s, "20:0x0008 120:0x4000  # menu\n@fs:levels/metropolis/streaming_sound.dat\n"
                         "0:0x0800 5:0,-1,0,0/2 10:0x8000");
    CHECK(s.n == 5 && s.bad == 0, "parsed %d events, %d bad (want 5, 0)", s.n, s.bad);
    CHECK(s.anchor.set && !strcmp(s.anchor.text, "levels/metropolis/streaming_sound.dat"), "anchor text '%s'", s.anchor.text);
    CHECK(!s.ev[0].anchored && !s.ev[1].anchored && s.ev[2].anchored && s.ev[3].anchored && s.ev[4].anchored,
          "anchored flags %d %d %d %d %d (want 0 0 1 1 1)", s.ev[0].anchored, s.ev[1].anchored, s.ev[2].anchored,
          s.ev[3].anchored, s.ev[4].anchored);
    {   /* 7133: the second anchor starts part 2 (it was unparsable before); an unknown kind and an empty text still are */
        static PadScript b; memset(&b, 0, sizeof b);
        pad_script_parse(&b, "@fs:a.dat,1:0x1 @fs:b.dat 2:0x2 @xx:c 3:0x4 @fs: 4:0x8");
        CHECK(b.n == 4 && b.bad == 2 && b.anchor.set == 2 && !strcmp(b.anchor.text, "a.dat") &&
              !strcmp(b.anchor.part[1].text, "b.dat"), "second/unknown/empty anchor: n %d bad %d set %d texts '%s' '%s'",
              b.n, b.bad, b.anchor.set, b.anchor.text, b.anchor.part[1].text);
        CHECK(b.ev[0].anchored == 1 && b.ev[1].anchored == 2 && b.ev[2].anchored == 2 && b.ev[3].anchored == 2,
              "part numbers %d %d %d %d (want 1 2 2 2)", b.ev[0].anchored, b.ev[1].anchored, b.ev[2].anchored, b.ev[3].anchored);
    }
    pad_script_anchor_report("PAD_SCRIPT", &s);   /* one-anchor load line: run_pad_anchor_test.sh checks it is 7062's */
    /* 2. play */
    int f = 0; unsigned m;
    m = poll_at(20.0, &f);  CHECK(f == 1 && (m & 0x0008), "START at 20 s: fired %d mask 0x%X", f, m);
    m = poll_at(120.0, &f); CHECK(f == 1 && (m & 0x4000), "CROSS at 120 s: fired %d", f);
    m = poll_at(600.0, &f); CHECK(f == 0 && !(m & 0x0800), "an anchored event fired before the anchor (at 600 s)");
    CHECK(pad_anchor_note(&s.anchor, "/dev_hdd0/game/BCUS98127/USRDIR/built/levels/metropolis/level_cached.dat") == 0,
          "another path fired the anchor");
    m = poll_at(601.0, &f); CHECK(f == 0, "fired %d without the anchor", f);
    CHECK(pad_anchor_note(&s.anchor, LVL) == 1, "the level path did not fire the anchor");
    m = poll_at(610.0, &f);
    CHECK(s.anchor.resolved && s.anchor.at == 610.0, "anchor at %.1f (want 610.0, the first poll after the open)", s.anchor.at);
    CHECK(f == 1 && (m & 0x0800), "@+0 event at the anchor poll: fired %d mask 0x%X", f, m);
    CHECK(pad_anchor_note(&s.anchor, LVL) == 0, "a second open fired the anchor again");
    m = poll_at(614.9, &f); CHECK(f == 0 && !(m & 0x10000u), "@+5 stick fired early at 614.9");
    m = poll_at(615.0, &f); CHECK(f == 1 && (m & 0x10000u), "@+5 stick at 615.0: fired %d", f);
    CHECK(s.anchor.at == 610.0, "the anchor moved to %.1f", s.anchor.at);
    m = poll_at(620.0, &f); CHECK(f == 1 && (m & 0x8000), "@+10 SQUARE at 620.0: fired %d", f);
    /* 3. control: the same in-level events without the anchor fire at their absolute seconds (0, 5, 10) */
    memset(&s, 0, sizeof s);
    pad_script_parse(&s, "0:0x0800 5:0,-1,0,0/2 10:0x8000");
    m = poll_at(600.0, &f);   /* 7136: the stick and one digital press at the first late poll, the other press next */
    CHECK(f == 2, "without the anchor %d of 3 in-level events fired at 600 s (want 2: 7136 one digital per poll)", f);
    m = poll_at(600.016, &f);
    CHECK(f == 1 && (m & 0x8000) && (m & 0x0800), "the second digital press at the next poll: fired %d mask 0x%X", f, m);

    /* 8. R&C patch 7136: presses due together after a polling gap stay separate presses */
    {
        int edges = 0, down = 0; double t;
        memset(&s, 0, sizeof s);   /* an A4O location-1 run (2026-11-30): DOWN +12 and +16 both fired at 287.5 s */
        pad_script_parse(&s, "4:0x0040/0.15 8:0x0040/0.15 12:0x0040/0.15 16:0x0040/0.15");
        m = poll_at(4.0, &f); m = poll_at(4.2, &f); m = poll_at(8.0, &f); m = poll_at(8.2, &f);   /* two on time */
        for (t = 18.0; t < 19.0; t += 1.0 / 60) {   /* the game polls again at 18 s: both late presses are due */
            m = poll_at(t, &f);
            if ((m & 0x0040) && !down) edges++;
            down = (m & 0x0040) != 0;
        }
        CHECK(edges == 2, "two overdue DOWNs gave %d separate presses (want 2)", edges);
        memset(&s, 0, sizeof s);   /* different buttons due together: one per poll, both held then */
        pad_script_parse(&s, "1:0x4000 2:0x8000");
        m = poll_at(10.0, &f);  CHECK(f == 1 && (m & 0x4000) && !(m & 0x8000), "first poll: fired %d mask 0x%X", f, m);
        m = poll_at(10.016, &f); CHECK(f == 1 && (m & 0xC000) == 0xC000, "next poll: fired %d mask 0x%X", f, m);
        memset(&s, 0, sizeof s);   /* a stick event is not held back by a digital one */
        pad_script_parse(&s, "1:0x4000 1:0,-1,0,0/2");
        m = poll_at(5.0, &f);   CHECK(f == 2 && (m & 0x4000) && (m & 0x10000u), "digital + stick: fired %d mask 0x%X", f, m);
        memset(&s, 0, sizeof s);   /* the same button held 40 polls: the second press waits for a poll with it up */
        pad_script_parse(&s, "1:0x4000 1.1:0x4000");
        int n, up = 0, second = -1;
        for (n = 0; n < 60; n++) {
            m = poll_at(1.0 + n / 60.0, &f);
            if (!(m & 0x4000)) up = 1;
            if (f && n > 0 && second < 0) second = n;
        }
        CHECK(up && second == 41, "second CROSS fired at poll %d after a release (want 41: 40 held, 1 up)", second);
    }

    /* 4. the ToD script */
    if (argc > 1) {
        char* txt = pad_script_read_file(argv[1]);
        CHECK(txt != NULL, "cannot read %s", argv[1]);
        if (txt) {
            memset(&s, 0, sizeof s);
            pad_script_parse(&s, txt); free(txt);
            int na = 0; for (int i = 0; i < s.n; i++) na += s.ev[i].anchored;
            printf("%s: %d events, %d anchored, %d bad, anchor '%s'\n", argv[1], s.n, na, s.bad, s.anchor.text);
            CHECK(s.bad == 0 && s.dropped == 0 && s.n - na == 6 && na > 300 &&
                  !strcmp(s.anchor.text, "levels/metropolis/streaming_sound.dat"), "the ToD anchored script");
        }
    }

    /* 5. the frame clock (R&C patch 7064) */
    memset(&s, 0, sizeof s);
    pad_script_parse(&s, "20:0x0008 @fs:levels/metropolis/streaming_sound.dat 0:0x0800 5:0,-1,0,0/2 10:0x8000");
    pad_anchor_frame_clock(&s.anchor, 60.0);
    pad_anchor_frames(&s.anchor, 900);  m = poll_at(20.0, &f);   CHECK(f == 1 && (m & 0x0008), "fclock: START on the pad clock");
    pad_anchor_note(&s.anchor, LVL);
    pad_anchor_frames(&s.anchor, 1000); m = poll_at(610.0, &f);
    CHECK(s.anchor.resolved && s.anchor.at_f == 1000 && f == 1 && (m & 0x0800), "fclock: anchor at flip %.0f, fired %d",
          s.anchor.at_f, f);
    pad_anchor_frames(&s.anchor, 1299); m = poll_at(700.0, &f);  /* 90 wall s later but 299 flips: not yet 5 s */
    CHECK(f == 0 && !(m & 0x10000u), "fclock: @+5 stick fired at 299 flips (wall clock leaked in)");
    pad_anchor_frames(&s.anchor, 1300); m = poll_at(700.0, &f);
    CHECK(f == 1 && (m & 0x10000u), "fclock: @+5 stick at 300 flips: fired %d", f);
    pad_anchor_frames(&s.anchor, 1419); m = poll_at(900.0, &f);  /* hold /2 = 120 flips, wall time irrelevant */
    CHECK(f == 0 && (m & 0x10000u), "fclock: the 2 s hold ended before 120 flips");
    pad_anchor_frames(&s.anchor, 1421); m = poll_at(900.0, &f);
    CHECK(!(m & 0x10000u), "fclock: the 2 s hold outlived 121 flips");
    pad_anchor_frames(&s.anchor, 1599); m = poll_at(5000.0, &f); CHECK(f == 0, "fclock: @+10 fired at 599 flips");
    pad_anchor_frames(&s.anchor, 1600); m = poll_at(5000.0, &f);
    CHECK(f == 1 && (m & 0x8000), "fclock: @+10 SQUARE at 600 flips: fired %d", f);

    /* 6. chained anchors (R&C patch 7133) */
    {
        static const char* A = "/dev_hdd0/game/X/USRDIR/built/movies/lob_start_fmv/lob_start_fmv.bik";
        static const char* B = "/dev_hdd0/game/X/USRDIR/built/sound/bank/d7/d7bec9c0/resident_sound.dat";
        static const char* C = "/dev_bdvd/PS3_GAME/USRDIR/packed/levels/nest/level_uncached.psarc";
        memset(&s, 0, sizeof s);
        pad_script_parse(&s, "1:0x0008\n@fs:movies/lob_start_fmv/ 2:0x4000 30:0x0080\n"
                             "@fs:bank/d7/d7bec9c0/ 3:0x0010\n@fs:bank/d7/d7bec9c0/ 4:0x0040\n@fs:/level_uncached.psarc 5:0x8000");
        CHECK(s.n == 6 && s.bad == 0 && s.anchor.set == 4, "chain parse: n %d bad %d set %d", s.n, s.bad, s.anchor.set);
        pad_script_anchor_report("PAD_SCRIPT", &s);   /* chain load lines: "anchor k/N" (checked by the runner) */
        m = poll_at(1.0, &f); CHECK(f == 1 && (m & 0x0008), "chain: unanchored START at 1 s");
        /* part 2's and part 4's texts opened before their anchors are armed: ignored */
        CHECK(pad_anchor_note(&s.anchor, B) == 0 && pad_anchor_note(&s.anchor, C) == 0, "an unarmed anchor took an open");
        m = poll_at(5.0, &f); CHECK(f == 0 && s.anchor.armed == 0, "chain: fired %d before anchor 1, armed %d", f, s.anchor.armed);
        CHECK(pad_anchor_note(&s.anchor, A) == 1, "anchor 1 missed its open");
        /* the same poll interval: part 2's text opens again before the pad thread resolved anchor 1 -> not for part 2 */
        CHECK(pad_anchor_note(&s.anchor, B) == 0, "anchor 2 took an open noted before anchor 1 resolved");
        m = poll_at(10.0, &f);
        CHECK(s.anchor.part[0].resolved && s.anchor.part[0].at == 10.0 && s.anchor.armed == 1 && f == 0,
              "anchor 1 at %.1f armed %d fired %d", s.anchor.part[0].at, s.anchor.armed, f);
        m = poll_at(12.0, &f); CHECK(f == 1 && (m & 0x4000), "part 1 @+2 at 12 s: fired %d", f);
        CHECK(pad_anchor_note(&s.anchor, C) == 0, "anchor 4 fired while anchor 2 was armed");
        CHECK(pad_anchor_note(&s.anchor, B) == 1, "anchor 2 missed the first d7 open after anchor 1");
        CHECK(pad_anchor_note(&s.anchor, B) == 0, "a second open in the same interval counted twice");
        m = poll_at(20.0, &f);
        CHECK(s.anchor.part[1].at == 20.0 && s.anchor.armed == 2 && !s.anchor.part[2].hit, "anchor 2 at %.1f, armed %d, 3 hit %d",
              s.anchor.part[1].at, s.anchor.armed, s.anchor.part[2].hit);
        m = poll_at(22.9, &f); CHECK(f == 0, "part 2 @+3 fired early (22.9 s)");
        m = poll_at(23.0, &f); CHECK(f == 1 && (m & 0x0010), "part 2 @+3 at 23 s: fired %d", f);
        /* anchor 3 (same text as 2) has not fired: part 3 and part 4 wait however long; part 1 still plays (parallel) */
        m = poll_at(40.0, &f); CHECK(f == 1 && (m & 0x0080), "part 1 @+30 at 40 s (parallel to part 2): fired %d", f);
        CHECK(pad_anchor_note(&s.anchor, C) == 0, "anchor 4 fired while anchor 3 waits");
        m = poll_at(500.0, &f); CHECK(f == 0 && !s.anchor.part[2].resolved && !s.anchor.part[3].resolved,
                                      "an unfired anchor 3 let part 3/4 fire (fired %d)", f);
        CHECK(pad_anchor_note(&s.anchor, B) == 1, "anchor 3 missed the next d7 open");
        m = poll_at(501.0, &f);
        CHECK(s.anchor.part[2].at == 501.0 && s.anchor.armed == 3 && s.anchor.part[1].at == 20.0, "anchor 3 at %.1f (2 at %.1f)",
              s.anchor.part[2].at, s.anchor.part[1].at);
        CHECK(pad_anchor_note(&s.anchor, C) == 1, "anchor 4 missed its open");
        m = poll_at(502.0, &f); CHECK(s.anchor.part[3].at == 502.0 && s.anchor.armed == 4, "anchor 4 at %.1f", s.anchor.part[3].at);
        m = poll_at(505.0, &f); CHECK(f == 1 && (m & 0x0040), "part 3 @+4 at 505 s: fired %d", f);
        m = poll_at(507.0, &f); CHECK(f == 1 && (m & 0x8000), "part 4 @+5 at 507 s: fired %d", f);
        CHECK(pad_anchor_note(&s.anchor, B) == 0 && pad_anchor_poll(&s.anchor, 600.0) == 0, "an open after the last anchor fired");
        /* per-part frame clock */
        memset(&s, 0, sizeof s);
        pad_script_parse(&s, "@fs:a.dat 1:0x1 @fs:b.dat 2:0x2");
        pad_anchor_frame_clock(&s.anchor, 60.0);
        pad_anchor_frames(&s.anchor, 100); pad_anchor_note(&s.anchor, "/x/a.dat"); m = poll_at(1.0, &f);
        pad_anchor_frames(&s.anchor, 130); pad_anchor_note(&s.anchor, "/x/b.dat"); m = poll_at(2.0, &f);
        CHECK(s.anchor.part[0].at_f == 100 && s.anchor.part[1].at_f == 130, "fclock chain: anchors at flips %.0f %.0f",
              s.anchor.part[0].at_f, s.anchor.part[1].at_f);
        pad_anchor_frames(&s.anchor, 159); m = poll_at(99.0, &f); CHECK(f == 0, "fclock chain: an event fired before its flips");
        pad_anchor_frames(&s.anchor, 160); m = poll_at(99.0, &f); CHECK(f == 1 && (m & 0x1), "fclock chain: part 1 @+1 at flip 160");
        pad_anchor_frames(&s.anchor, 249); m = poll_at(99.0, &f); CHECK(f == 0, "fclock chain: part 2 timed from anchor 1");
        pad_anchor_frames(&s.anchor, 250); m = poll_at(99.0, &f); CHECK(f == 1 && (m & 0x2), "fclock chain: part 2 @+2 at flip 250");
        /* PAD_ANCHOR_PARTS anchors parse, one more is unparsable */
        {
            static char big[PAD_ANCHOR_PARTS * 16 + 64]; char* w = big; int k;
            for (k = 0; k <= PAD_ANCHOR_PARTS; k++) w += sprintf(w, "@fs:p%d 1:0x1 ", k);
            memset(&s, 0, sizeof s); pad_script_parse(&s, big);
            CHECK(s.anchor.set == PAD_ANCHOR_PARTS && s.bad == 1 && s.ev[s.n - 1].anchored == PAD_ANCHOR_PARTS,
                  "%d anchors: set %d bad %d", PAD_ANCHOR_PARTS + 1, s.anchor.set, s.bad);
        }
    }

    /* 7. the chained A4O pads against the port's open order; 9. the QfB / RC2 newgame pads (2026-12-09) */
    for (int a = 2; a < argc; a++) {
        const char* name = strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a];
        if (!strncmp(name, "qfb-", 4) || !strncmp(name, "rc2-", 4)) {
            /* 9. qfb-newgame-play: A = the USRDIR/game.psarc probe after the install (not the install copy of
             * packed/game/game.psarc), B = the prologue level_textures open after A (not the install copy before A);
             * rc2-newgame-play: one anchor on level0/sound.bnk (not global/boot/sound.bnk). Opens in qfb-s1 / rc2-play3
             * order and seconds. */
            int qfb = !strncmp(name, "qfb-", 4), i;
            char* txt = pad_script_read_file(argv[a]);
            CHECK(txt != NULL, "cannot read %s", argv[a]);
            if (!txt) continue;
            memset(&s, 0, sizeof s);
            pad_script_parse(&s, txt); free(txt);
            int nw = qfb ? 2 : 1;
            CHECK(s.bad == 0 && s.dropped == 0 && s.anchor.set == nw, "%s: %d events, %d bad, %d dropped, %d anchors (want %d)",
                  name, s.n, s.bad, s.dropped, s.anchor.set, nw);
            struct { double t; const char* path; const char* role; } fx[16]; int nf = 0;
#define FX(t_, p_, r_) do { fx[nf].t = (t_); fx[nf].path = (p_); fx[nf].role = (r_); nf++; } while (0)
#define QH "/dev_hdd0/game/BCES00301/USRDIR/"
            if (qfb) {
                FX(45.0, "/dev_bdvd/PS3_GAME/USRDIR/packed/game/game.psarc", "-");
                FX(45.1, QH "packed/game/game.psarc", "-");
                FX(60.0, "/dev_bdvd/PS3_GAME/USRDIR/packed/levels/prologue/level_textures.psarc", "-");
                FX(60.1, QH "packed/levels/prologue/level_textures.psarc", "-");
                FX(70.0, QH "game_data_installed.txt", "-");
                FX(72.8, QH "game.psarc", "A");
                FX(72.9, QH "packed/game/game.psarc", "-");
                FX(120.0, QH "packed/levels/level_transitions/level_textures.psarc", "-");
                FX(120.6, QH "packed/levels/prologue/level_textures.psarc", "B");
            } else {
                FX(10.0, "/dev_bdvd/PS3_GAME/USRDIR/rc2/ps3data/global/boot/sound.bnk", "-");
                FX(204.0, "/dev_bdvd/PS3_GAME/USRDIR/rc2/ps3data/level0/engine.ps3", "-");
                FX(223.1, "/dev_bdvd/PS3_GAME/USRDIR/rc2/ps3data/level0/sound.bnk", "B");
                FX(230.0, "/dev_bdvd/PS3_GAME/USRDIR/rc2/ps3data/level0/sound.bnk", "-");
            }
#undef QH
#undef FX
            const char* want[2] = {qfb ? "A" : "B", "B"};
            const char* got[2] = {0}; int j = 0, nfired = 0;
            double first_b = -1;
            for (double now = 0.05; now < 1200.0; now += 0.05) {
                while (j < nf && fx[j].t <= now) {
                    int k = s.anchor.armed;
                    if (k < 2 && pad_anchor_note(&s.anchor, fx[j].path)) got[k] = fx[j].role;
                    j++;
                }
                int f = pad_script_poll_quiet(&s, now);
                if (f && first_b < 0 && s.anchor.armed == nw) {
                    for (i = 0; i < s.n; i++) if (s.ev[i].anchored == nw && s.ev[i].fired) { first_b = now; break; }
                }
                nfired += f;
            }
            int ok = s.anchor.armed == nw;
            for (i = 0; i < nw; i++) if (!got[i] || strcmp(got[i], want[i])) ok = 0;
            CHECK(ok, "%s: anchors fired on the wrong opens (armed %d of %d; got %s/%s)", name, s.anchor.armed, nw,
                  got[0] ? got[0] : "-", got[1] ? got[1] : "-");
            CHECK(nfired == s.n, "%s: %d of %d events fired", name, nfired, s.n);
            /* the first event of the level part fires at its own second after B (qfb: CROSS B+30, rc2: CROSS B+4) */
            double want_b = qfb ? 120.6 + 30.0 : 223.1 + 4.0;
            CHECK(first_b > want_b - 0.2 && first_b < want_b + 0.3, "%s: first level-part event at %.2f s, want %.2f",
                  name, first_b, want_b);
            printf("%s: %d events, %d anchors fired on their opens, %d events fired, level part from %.2f s\n", name, s.n,
                   s.anchor.armed, nfired, first_b);
            continue;
        }
        int loc = 0; const char* q = strstr(name, "loc-");
        if (q) loc = atoi(q + 4);
        int pause = strstr(name, "-pause") != NULL;
        /* co-op pads (7132 + 7133): a4o-coop-p1 = loc-1 with 8 UP (Luminopolis, "loc 0" here); a4o-coop-p2 walks the same
         * chain with no menu events and no CONTINUE (player 1 answers the install notice) */
        int coop = strstr(name, "coop-p") != NULL, coop2 = strstr(name, "coop-p2") != NULL;
        int lo = coop ? 0 : 1;
        char* txt = pad_script_read_file(argv[a]);
        CHECK(txt != NULL && loc >= lo && loc <= 7, "cannot read %s or no loc-N in its name", argv[a]);
        if (!txt || loc < lo || loc > 7) { free(txt); continue; }
        memset(&s, 0, sizeof s);
        pad_script_parse(&s, txt); free(txt);
        int chained7 = s.anchor.set == (pause ? 13 : 14);
        /* the fixture: (second, guest path, role); roles of anchors in a twin-shaped pad, decoys "-" */
        enum { NF = 64 };
        struct { double t; const char* path; const char* role; } fx[NF]; int nf = 0;
#define FX(t_, p_, r_) do { fx[nf].t = (t_); fx[nf].path = (p_); fx[nf].role = (r_); nf++; } while (0)
#define BANK(h) "/dev_hdd0/game/BCUS98175/USRDIR/built/sound/bank/" h "/resident_sound.dat"
#define MOVIE(m, dev) dev "/built/movies/" m "/" m ".bik"
        FX(1.0, "/dev_bdvd/PS3_GAME/USRDIR/ui/screens/legal.gfx", "-");
        FX(40.0, BANK("cf/cfff19b1"), "-"); FX(41.0, BANK("d7/d7bec9c0"), "-"); FX(46.0, BANK("f9/f9aaf109"), "-");
        FX(64.0, BANK("ff/ffffc54a"), "copy_end");
        FX(177.0, "/dev_bdvd/PS3_GAME/USRDIR/packed/levels/lobby/level_uncached.psarc", "-");
        FX(183.0, "/dev_bdvd/PS3_GAME/USRDIR/ui/screens/frontend.gfx", "-");
        FX(185.0, MOVIE("lob_start_fmv", "/dev_hdd0/game/BCUS98175/USRDIR"), "start");
        FX(185.1, MOVIE("lob_start_fmv", "/dev_bdvd/PS3_GAME/USRDIR"), "-");
        FX(191.2, BANK("d7/d7bec9c0"), "-");
        FX(191.3, MOVIE("lob_mmenu_fmv", "/dev_hdd0/game/BCUS98175/USRDIR"), "mmenu");
        FX(191.4, MOVIE("lob_mmenu_fmv", "/dev_bdvd/PS3_GAME/USRDIR"), "-");
        FX(236.4, BANK("d7/d7bec9c0"), "-");
        FX(236.5, MOVIE("lob_optio_fmv", "/dev_hdd0/game/BCUS98175/USRDIR"), "optio");
        FX(236.6, MOVIE("lob_optio_fmv", "/dev_bdvd/PS3_GAME/USRDIR"), "-");
        FX(256.7, BANK("d7/d7bec9c0"), "list_open");
        static const char* up_role[8] = {"list_up1", "list_up2", "list_up3", "list_up4", "list_up5", "list_up6", "list_up7", "list_up8"};
        int ups = 8 - loc, i;
        for (i = 0; i < ups; i++) FX(259.9 + i, BANK("f9/f9aaf109"), up_role[i]);   /* UP +3.. one per second */
        FX(270.0, BANK("cf/cfff19b1"), "list_confirm");
        static const char* cd_role[4] = {"col_down1", "col_down2", "col_down3", "col_down4"};
        for (i = 0; i < 4; i++) FX(274.2 + 4 * i, BANK("f9/f9aaf109"), cd_role[i]);
        FX(291.5, BANK("d7/d7bec9c0"), "create");
        FX(307.6, BANK("f9/f9aaf109"), "-");   /* character select CROSS +16 */
        FX(367.7, BANK("f9/f9aaf109"), "-");   /* launch START +76 */
        FX(369.0, "/dev_bdvd/PS3_GAME/USRDIR/packed/levels/polar_sea/level_cached.psarc", "-");
        FX(369.5, "/dev_bdvd/PS3_GAME/USRDIR/packed/levels/polar_sea/level_uncached.psarc", "level");
        FX(386.0, "/dev_bdvd/PS3_GAME/USRDIR/ui/screens/hud_global.gfx", "hud");
        FX(390.0, "/dev_bdvd/PS3_GAME/USRDIR/ui/screens/hud_global.gfx", "-");
#undef FX
#undef BANK
#undef MOVIE
        const char* want[20]; int nw = 0;
        want[nw++] = "copy_end"; want[nw++] = "start"; want[nw++] = "mmenu"; want[nw++] = "optio"; want[nw++] = "list_open";
        if (chained7) want[nw++] = "list_up1";
        want[nw++] = "list_confirm";
        if (chained7) for (i = 0; i < 4; i++) want[nw++] = cd_role[i];
        want[nw++] = "create";
        if (!pause) want[nw++] = "level";
        want[nw++] = "hud";
        CHECK(s.bad == 0 && s.dropped == 0 && s.anchor.set == nw, "%s: %d events, %d bad, %d dropped, %d anchors (want %d)",
              name, s.n, s.bad, s.dropped, s.anchor.set, nw);
        CHECK(coop2 || (s.n > 0 && !s.ev[0].anchored && s.ev[0].t == 50.0 && s.ev[0].mask == 0x4000),
              "%s: the first event is not the unanchored CONTINUE at 50 s", name);
        /* replay: polls every 50 ms; before each poll, the fixture opens up to then (hook order) */
        const char* got[PAD_ANCHOR_PARTS] = {0}; int j = 0, nfired = 0;
        for (double now = 0.05; now < 1200.0; now += 0.05) {
            while (j < nf && fx[j].t <= now) {
                int k = s.anchor.armed;
                if (pad_anchor_note(&s.anchor, fx[j].path)) got[k] = fx[j].role;
                j++;
            }
            nfired += pad_script_poll_quiet(&s, now);
        }
        int ok = 1;
        for (i = 0; i < nw && i < PAD_ANCHOR_PARTS; i++) if (!got[i] || strcmp(got[i], want[i])) ok = 0;
        CHECK(ok && s.anchor.armed == nw, "%s: anchors fired on the wrong opens (armed %d of %d; first: %s want %s)", name,
              s.anchor.armed, nw, got[0] ? got[0] : "-", want[0]);
        for (i = 0; i < nw && i < PAD_ANCHOR_PARTS; i++)
            if (!got[i] || strcmp(got[i], want[i]))
                printf("  %s anchor %d '@fs:%s': got %s, want %s\n", name, i + 1, s.anchor.part[i].text, got[i] ? got[i] : "none", want[i]);
        CHECK(nfired == s.n, "%s: %d of %d events fired", name, nfired, s.n);
        printf("%s: %d events, %d anchors fired on their screens' opens, %d events fired\n", name, s.n, s.anchor.armed, nfired);
    }

    if (fails) { printf("%d FAILED\n", fails); return 1; }
    printf("test_pad_anchor: all checks pass\n");
    return 0;
}
