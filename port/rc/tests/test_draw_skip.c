/* Host test for R&C patch 7135 (libs/video/rsx_draw_skip.h): build-stable draw selectors for the live-draw skip.
 * 1. Parsing: LD_SKIP_TEX / LD_SKIP_FP lists (hex, "0x", "P_", a P_ file name's "_<length>" tail, malformed lists
 *    off) and LD_SKIP_NTH ranges.
 * 2. Matching: a texture offset on any ENABLED unit (unit 7 too, not only unit 0); an fp value against the ucode or
 *    the HLSL hash, an unknown (0) hash never matches.
 * 3. LD_SKIP_NTH: the a..b-th match (0-based) of each frame, the count restarts every frame.
 * 4. The report: one line per matched value for the first 3 frames with a match, the requested format.
 * 5. The A4O location 1 blob window of drawdump-2 (frame 12951, draws 22507-22531, units as in its table):
 *    LD_SKIP_TEX=7347E80 drops the two smoke draws 22507 and 22523, with LD_SKIP_NTH=1 only 22523.
 * No game data (the offsets are the drawdump-2 numbers). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_draw_skip.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void test_parse(void)
{
    uint64_t v[RSX_SKIP_MAX];
    CHECK(rsx_skip_parse_list(NULL, v, RSX_SKIP_MAX) == 0, "NULL list is unset");
    CHECK(rsx_skip_parse_list("", v, RSX_SKIP_MAX) == 0, "empty list is unset");
    CHECK(rsx_skip_parse_list("7347E80", v, RSX_SKIP_MAX) == 1 && v[0] == 0x7347E80ull, "one offset");
    CHECK(rsx_skip_parse_list("0x7347e80, 9E1E280,9E1F800", v, RSX_SKIP_MAX) == 3 && v[0] == 0x7347E80ull &&
          v[1] == 0x9E1E280ull && v[2] == 0x9E1F800ull, "three offsets, 0x and spaces");
    CHECK(rsx_skip_parse_list("P_F0841015020E9293,83E4CD173EE23103", v, RSX_SKIP_MAX) == 2 &&
          v[0] == 0xF0841015020E9293ull && v[1] == 0x83E4CD173EE23103ull, "P_ names and bare 64-bit hashes");
    CHECK(rsx_skip_parse_list("P_83E4CD173EE23103_00001A2B", v, RSX_SKIP_MAX) == 1 && v[0] == 0x83E4CD173EE23103ull,
          "a shader-cache file name's _<length> tail is dropped");
    CHECK(rsx_skip_parse_list("zz", v, RSX_SKIP_MAX) == -1, "non-hex token");
    CHECK(rsx_skip_parse_list("7347E80;1", v, RSX_SKIP_MAX) == -1, "bad separator");
    CHECK(rsx_skip_parse_list("12345678901234567", v, RSX_SKIP_MAX) == -1, "17 digits overflow");
    CHECK(rsx_skip_parse_list("-5", v, RSX_SKIP_MAX) == -1, "a sign is not hex");
    CHECK(rsx_skip_parse_list("1,2,3,4,5,6,7,8,9,A,B,C,D,E,F,10", v, RSX_SKIP_MAX) == 16, "16 values fit");
    CHECK(rsx_skip_parse_list("1,2,3,4,5,6,7,8,9,A,B,C,D,E,F,10,11", v, RSX_SKIP_MAX) == -1, "17 values do not");

    uint32_t lo = 99, hi = 99;
    CHECK(rsx_skip_parse_range(NULL, &lo, &hi) == 0, "NTH unset");
    CHECK(rsx_skip_parse_range("", &lo, &hi) == 0, "NTH empty");
    CHECK(rsx_skip_parse_range("3", &lo, &hi) == 1 && lo == 3 && hi == 3, "NTH single");
    CHECK(rsx_skip_parse_range("0-31", &lo, &hi) == 1 && lo == 0 && hi == 31, "NTH range");
    CHECK(rsx_skip_parse_range("5-2", &lo, &hi) == -1, "NTH reversed");
    CHECK(rsx_skip_parse_range("a", &lo, &hi) == -1, "NTH non-decimal");
    CHECK(rsx_skip_parse_range("1-", &lo, &hi) == -1, "NTH open end");
    CHECK(rsx_skip_parse_range("1-2x", &lo, &hi) == -1, "NTH trailing junk");

    rsx_skip_sel s;
    FILE* log = tmpfile();
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80,q", NULL, log);
    CHECK(s.n == 0, "a malformed list leaves the selector off");
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80", "x", log);
    CHECK(s.n == 0, "a malformed NTH leaves the selector off");
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", NULL, "0-3", log);
    CHECK(s.n == 0, "NTH alone arms nothing");
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80", "0-3", log);
    CHECK(s.n == 1 && s.nth_on && s.nth_lo == 0 && s.nth_hi == 3, "armed with NTH");
    char buf[2048] = {0};
    rewind(log);
    size_t got = fread(buf, 1, sizeof buf - 1, log);
    buf[got] = 0;
    CHECK(strstr(buf, "[skip] LD_SKIP_TEX='7347E80,q' cannot be parsed") != NULL, "bad list says so: %s", buf);
    CHECK(strstr(buf, "[skip] LD_SKIP_TEX armed (debug): 7347E80, matches 0-3 of each frame") != NULL,
          "armed line: %s", buf);
    fclose(log);
}

static void test_match(void)
{
    rsx_skip_sel s;
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80,9E1E280", NULL, NULL);
    uint32_t off[16] = {0};
    off[0] = 0x5016A80; off[7] = 0x7347E80;
    CHECK(rsx_skip_tex_match(&s, off, (1u << 0) | (1u << 7)) == 0, "offset on enabled unit 7");
    CHECK(rsx_skip_tex_match(&s, off, 1u << 0) == -1, "the same offset on a disabled unit does not match");
    off[3] = 0x9E1E280;
    CHECK(rsx_skip_tex_match(&s, off, 1u << 3) == 1, "second value, unit 3");
    CHECK(rsx_skip_tex_match(&s, off, 0) == -1, "nothing enabled");

    rsx_skip_init(&s, "fp", "LD_SKIP_FP", "P_F0841015020E9293,1234,0", NULL, NULL);
    uint32_t how = 0;
    CHECK(rsx_skip_fp_match(&s, 0x1234, 0xAAAA, &how) == 1 && how == RSX_SKIP_BY_UCODE, "ucode hash");
    how = 0;
    CHECK(rsx_skip_fp_match(&s, 0x9999, 0xF0841015020E9293ull, &how) == 0 && how == RSX_SKIP_BY_HLSL, "P_ hash");
    CHECK(rsx_skip_fp_match(&s, 0, 0, &how) == -1, "an unknown (0) hash never matches, even a listed 0");
    CHECK(rsx_skip_fp_match(&s, 0x9999, 0x8888, &how) == -1, "no match");
}

static void test_nth_and_report(void)
{
    rsx_skip_sel s;
    FILE* log = tmpfile();
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80", "1-2", NULL);
    const uint32_t off[16] = {[0] = 0x7347E80, [2] = 0x7347E80};
    int dropped_at[5];
    rsx_skip_frame(&s, 100, log);
    for (int k = 0; k < 5; k++) dropped_at[k] = rsx_skip_take(&s, rsx_skip_tex_match(&s, off, 0x5u), 0);
    CHECK(!dropped_at[0] && dropped_at[1] && dropped_at[2] && !dropped_at[3] && !dropped_at[4],
          "NTH 1-2 drops the 2nd and 3rd match only (%d%d%d%d%d)", dropped_at[0], dropped_at[1], dropped_at[2],
          dropped_at[3], dropped_at[4]);
    CHECK(rsx_skip_take(&s, -1, 0) == 0 && s.matches == 5, "a non-match is not counted");
    rsx_skip_frame(&s, 100, log);   /* same frame: nothing reset */
    CHECK(s.matches == 5, "same frame keeps the count");
    rsx_skip_frame(&s, 101, log);
    CHECK(s.matches == 0, "a new frame restarts the count");
    CHECK(!rsx_skip_take(&s, 0, 0) && rsx_skip_take(&s, 0, 0), "frame 101: the 1st match kept, the 2nd dropped");
    rsx_skip_frame(&s, 102, log);   /* reports 101 */
    rsx_skip_frame(&s, 103, log);   /* 102 had no match: no line, not counted */
    for (uint32_t f = 103; f < 108; f++) {   /* 103, 104 reported; 105.. not */
        for (int k = 0; k < 4; k++) rsx_skip_take(&s, 0, 0);
        rsx_skip_frame(&s, f + 1, log);
    }
    char buf[4096] = {0};
    rewind(log);
    size_t got = fread(buf, 1, sizeof buf - 1, log);
    buf[got] = 0;
    CHECK(strstr(buf, "[skip] tex 0x07347E80: 5 draws in frame 100 (dropped 2)\n") != NULL, "frame 100 line: %s", buf);
    CHECK(strstr(buf, "[skip] tex 0x07347E80: 2 draws in frame 101 (dropped 1)\n") != NULL, "frame 101 line: %s", buf);
    CHECK(strstr(buf, "frame 102") == NULL, "a frame without a match has no line");
    CHECK(strstr(buf, "[skip] tex 0x07347E80: 4 draws in frame 103 (dropped 2)\n") != NULL, "frame 103 line: %s", buf);
    CHECK(strstr(buf, "frame 104") == NULL, "only the first 3 frames with a match are reported: %s", buf);
    int lines = 0;
    for (const char* p = buf; *p; p++) lines += *p == '\n';
    CHECK(lines == 3, "three report lines, got %d: %s", lines, buf);
    fclose(log);

    log = tmpfile();
    rsx_skip_init(&s, "fp", "LD_SKIP_FP", "83E4CD173EE23103", NULL, NULL);
    rsx_skip_frame(&s, 7, log);
    uint32_t how = 0;
    const int fi = rsx_skip_fp_match(&s, 0, 0x83E4CD173EE23103ull, &how);
    CHECK(rsx_skip_take(&s, fi, how), "fp drop");
    rsx_skip_frame(&s, 8, log);
    memset(buf, 0, sizeof buf);
    rewind(log);
    got = fread(buf, 1, sizeof buf - 1, log);
    buf[got] = 0;
    CHECK(strstr(buf, "[skip] fp 83E4CD173EE23103 (P_ hlsl): 1 draws in frame 7 (dropped 1)\n") != NULL,
          "fp line names the identity that matched: %s", buf);
    fclose(log);
}

/* Drawdump-2, frame 12951, sidx 10900-10924 (draws 22507-22531): the texture offsets each draw binds (enabled units
 * only; every row also binds unit 10 = 0x1BA9180, unit 11, 13, 14 left out as they do not matter here). */
typedef struct { uint32_t draw; uint32_t unit_off[16]; uint32_t en; } draw_row;

static void test_drawdump2_window(void)
{
    draw_row rows[25];
    memset(rows, 0, sizeof rows);
    for (uint32_t k = 0; k < 25; k++) {
        rows[k].draw = 22507 + k;
        rows[k].unit_off[10] = 0x1BA9180;
        rows[k].en = 1u << 10;
    }
    /* 22507 and 22523: smoke, units 0 = 2 = 0x7347E80, 7 = cube (offset 0x9A0000 as a stand-in) */
    for (uint32_t d = 0; d < 2; d++) {
        draw_row* r = &rows[d ? 22523 - 22507 : 0];
        r->unit_off[0] = r->unit_off[2] = 0x7347E80; r->unit_off[1] = 0x5B0100; r->unit_off[7] = 0x9A0000;
        r->en |= (1u << 0) | (1u << 1) | (1u << 2) | (1u << 7);
    }
    /* glass 22508-22509: 9E1E280 etc.; beams: 9041700 on 0 and 2 */
    for (uint32_t d = 22508; d <= 22509; d++) { draw_row* r = &rows[d - 22507]; r->unit_off[0] = 0x9E1E280; r->en |= 1u; }
    for (uint32_t d = 22513; d <= 22527; d++) {
        if (d == 22514 || d == 22523) continue;
        draw_row* r = &rows[d - 22507]; r->unit_off[0] = r->unit_off[2] = 0x9041700; r->en |= 5u;
    }

    for (int nth = 0; nth < 2; nth++) {
        rsx_skip_sel s;
        rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "7347E80", nth ? "1" : NULL, NULL);
        rsx_skip_frame(&s, 12951, NULL);
        uint32_t dropped[25], nd = 0;
        for (uint32_t k = 0; k < 25; k++)
            if (rsx_skip_take(&s, rsx_skip_tex_match(&s, rows[k].unit_off, rows[k].en), 0)) dropped[nd++] = rows[k].draw;
        if (!nth)
            CHECK(nd == 2 && dropped[0] == 22507 && dropped[1] == 22523, "LD_SKIP_TEX=7347E80 drops 22507 and 22523 (%u)", nd);
        else
            CHECK(nd == 1 && dropped[0] == 22523, "with LD_SKIP_NTH=1 only 22523 (%u)", nd);
        CHECK(s.hits[0] == 2, "two matches counted");
    }
    rsx_skip_sel s;
    rsx_skip_init(&s, "tex", "LD_SKIP_TEX", "1BA9180", NULL, NULL);
    rsx_skip_frame(&s, 12951, NULL);
    uint32_t nd = 0;
    for (uint32_t k = 0; k < 25; k++) nd += (uint32_t)rsx_skip_take(&s, rsx_skip_tex_match(&s, rows[k].unit_off, rows[k].en), 0);
    CHECK(nd == 25, "texture C (unit 10 of every row) drops the whole window (%u)", nd);
}

int main(void)
{
    test_parse();
    test_match();
    test_nth_and_report();
    test_drawdump2_window();
    if (fails) { printf("test_draw_skip: %d FAIL\n", fails); return 1; }
    printf("test_draw_skip: PASS\n");
    return 0;
}
