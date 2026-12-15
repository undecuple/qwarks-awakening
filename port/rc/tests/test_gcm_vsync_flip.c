/* Host test for R&C patch 7150 (libs/video/cellGcmSys.c: the VSYNC flip gate, GCM_VSYNC_GATE=1, opt-in).
 *
 * Builds the real walker (cellGcmSys.c included, as test_gcm_put_snap.c and the upstream libs/video/tests do) on a title
 * context with its own buffer-full callback, and queues frames the way a title does: probe methods (the frame's
 * commands), the flip (_cellGcmSetFlipCommand, which writes the runtime's flip marker), then a probe standing for the
 * frame's SET_REFERENCE and the next frame's head. A guest flip handler is registered (calls counted: arg 0 = at
 * request time, arg 1 = on completion). beat() is port/rc/main.cpp's rc_frame_tick_one: cellGcmTickVBlank,
 * cellGcmTickFlip, (a guest pump, when asked), the present's take of the pending flip, the drain; then a pump.
 * drain4ms() is rc_frame_drain, the 4 ms outer drain.
 *
 * argv[1]:
 *   trace -- the off-path scenario, printed one "T ..." line per step (get, published get, put, probes, flips executed,
 *            flip status, handler calls, vblank count, pending flip). The runner diffs it between the tree WITHOUT 7150
 *            (reverse-applied), this tree with GCM_VSYNC_GATE unset and with GCM_VSYNC_GATE=0: identical = the off path
 *            is the old behaviour step for step. With GCM_VSYNC_GATE=1 it must differ.
 *   off   -- GCM_VSYNC_GATE unset or 0: the old behaviour (a second flip on one beat executes, the handler also fires
 *            at request time, 12 queued flips go in 12 passes).
 *   on    -- GCM_VSYNC_GATE=1 (the runner sets it):
 *     1. the first flip executes at once and the pass stops after it; no handler call at request time; status WAITING;
 *     2. a second flip on the same beat is held: get (and the published control-register get) stays ON the flip word,
 *        the probe behind it is not walked, 20 more passes, 4 ms drains and vblank-count queries do not release it;
 *     3. the next beat: TickFlip completes flip 1 (status stays WAITING: flip 2 is its own request), the beat's drain
 *        releases flip 2 and completes it in the same beat (status DONE, 2 completion calls); the probe behind it runs
 *        on the following pass;
 *     4. 12 frames queued at once, 6 passes and 2 4 ms drains per beat for 8 beats: exactly one flip per beat, and every
 *        beat completes one;
 *     5. HSYNC (cellGcmSetFlipMode(1)) is never held;
 *     6. a walker more than GCM_FIFO_CATCHUP_BYTES behind put goes on after an executed flip (the catch-up rule) but
 *        still parks on a second flip on the same beat, however large the backlog; the beat releases it;
 *     7. flips the guest makes outside the stream (cellGcmSetFlipCommand) are not gated. */
#include "cellGcmSys.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
uint8_t* vm_base;
uint32_t ppu_vm_size;
int g_resv_store_active;
uint32_t g_ww_lo, g_ww_hi;
void ppu_resv_break_store(uint64_t ea) { (void)ea; }
void ps3_ww_report_inline(uint32_t a, uint64_t v, int w) { (void)a; (void)v; (void)w; }
int spu_coh_is_reserved(uint32_t a) { (void)a; return 0; }
void spu_coh_notify_write(uint32_t a) { (void)a; }
void spu_lockline_lock(void) {}
void spu_lockline_unlock(void) {}
int spu_taskset_round_busy(uint32_t* taskset, uint32_t* task) { (void)taskset; (void)task; return 0; }
ps3_guest_caller_fn g_ps3_guest_caller;   /* set to test_caller in main */
PPU_THREAD_LOCAL ppu_context* g_active_ctx;
u32 g_rsx_last_reference;
void (*g_spu_put_hook)(uint32_t ea, uint32_t size);
void ppu_dump_bctrl_ring(uint32_t n, const char* why) { (void)n; (void)why; }
void ppu_dump_guest_stack(ppu_context* c, const char* why) { (void)c; (void)why; }
void rsx_state_init(rsx_state* state) { (void)state; }
#define PROBE_METHOD 0x1EE0u
static u32 probes;   /* probe methods walked: the commands the walker has executed */
int  rsx_process_method(rsx_state* state, u32 method, u32 data)
{
    (void)state; (void)data;
    if (method == PROBE_METHOD) probes++;
    return 0;
}
int  rsx_draw_engine_enabled(void) { return 0; }
int  rsx_process_vp_run(rsx_state* state, u32 method, const u8* src, u32 count)
{ (void)state; (void)method; (void)src; (void)count; return 0; }
rsx_backend* rsx_get_backend(void) { return NULL; }
void rsx_draw_engine_method(u32 method, u32 arg) { (void)method; (void)arg; }
u32  rsx_draw_engine_report_value(u32 off, u32 dflt) { (void)off; return dflt; }
void rsx_draw_engine_note_flip(u32 buffer_id) { (void)buffer_id; }
void rsx_draw_engine_guest_read(u32 l, u32 o, u32 p, u32 w, u32 h) { (void)l; (void)o; (void)p; (void)w; (void)h; }
void rsx_draw_engine_guest_wrote(u32 l, u32 o, u32 p, u32 w, u32 h) { (void)l; (void)o; (void)p; (void)w; (void)h; }
#ifdef __linux__
u32 rsx_draw_engine_before_guest_sync(void) { return 0; }
u32 rsx_draw_engine_writeback_range(u32 l, u32 o, u32 b) { (void)l; (void)o; (void)b; return 0; }
void rsx_draw_engine_guest_changed(u32 l, u32 o, u32 b) { (void)l; (void)o; (void)b; }
#endif
int  rsx_live_draw_enabled(void) { return 0; }
void rsx_live_draw_method(u32 method, u32 arg) { (void)method; (void)arg; }
int  rsx_live_draw_blit(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 w, u32 h)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)w; (void)h; return 0; }
void rsx_live_draw_note_resolve(u32 a, u32 b, u32 c, u32 d) { (void)a; (void)b; (void)c; (void)d; }
int  rsx_live_draw_resolve_blit(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h,
                                u32 i, u32 j, u32 k, u32 l)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; (void)k; (void)l; return 0; }
void rsx_raise_user_cmd(uint32_t arg) { (void)arg; }
int g_kz3_wacct;
void (*g_kz3_wtrace)(const char*, int, uint32_t, uint64_t, uint64_t);
volatile u32 g_rsx_game_frame_marks;
void kz3_wacct_flip(void) {}
void kz3_wacct_note(int k, uint32_t a, uint64_t ns) { (void)k; (void)a; (void)ns; }
uint64_t kz3_wacct_now(void) { return 0; }
void kz3_wacct_trace(int k, uint32_t a, uint64_t b, uint64_t c) { (void)k; (void)a; (void)b; (void)c; }
u32  rsx_live_draw_before_guest_sync(void) { return 0; }
void rsx_live_draw_debug_cond_render_stats(u64 out[6]) { memset(out, 0, 6 * sizeof(u64)); }
void rsx_live_draw_debug_report_readback_stats(u64 out[6]) { memset(out, 0, 6 * sizeof(u64)); }
u32  rsx_live_draw_note_guest_write(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; return 0; }
void rsx_live_draw_note_guest_write_pages(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; }
void rsx_live_draw_note_guest_write_async(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; }
void rsx_live_draw_note_spu_read(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; }
void ppu_set_store_note_hook(void (*hook)(uint32_t, uint32_t)) { (void)hook; }
int  ppu_store_note_pages(uint32_t ea, uint32_t size, int on) { (void)ea; (void)size; (void)on; return 0; }
void fs_set_guest_write_hook(void (*hook)(uint32_t, uint32_t)) { (void)hook; }
void spu_set_guest_write_hook(void (*hook)(uint32_t, uint32_t)) { (void)hook; }
void spu_set_guest_read_hook(void (*hook)(uint32_t, uint32_t)) { (void)hook; }
u32  rsx_live_draw_report_value(u32 off, u32 dflt) { (void)off; return dflt; }
void rsx_live_draw_set_write_source(u32 src) { (void)src; }
void rsx_live_draw_submit_pending(void) {}
void rsx_live_draw_watch_copy(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; }
u32  rsx_live_draw_writeback_range(u32 l, u32 o, u32 s) { (void)l; (void)o; (void)s; return 0; }

#define IO_ADDR   0x00100000u
#define IO_SIZE   0x00400000u
#define CMD_SIZE  0x00080000u
#define TITLE_CB  0x012D6A78u      /* a title function: its own buffer-full callback (the flip never wraps it) */
#define FLIP_OPD  0x00700000u      /* the guest flip handler's OPD */

static unsigned h_req, h_done;     /* flip handler calls: at request time (arg 0), on completion (arg 1) */
static void test_caller(uint32_t opd, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                        uint64_t a6, uint64_t a7)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    if (opd == FLIP_OPD) { if (a0) h_done++; else h_req++; }
}

static uint32_t g_heap = 0x00800000u;
static u32 host_alloc(u32 size, u32 align)
{
    if (!align) align = 4;
    g_heap = (g_heap + align - 1u) & ~(align - 1u);
    u32 r = g_heap;
    g_heap += size;
    return r;
}
static void host_w32(u32 ea, u32 v) { vm_write32(ea, v); }

static int fails;
static void check(int ok, const char* what)
{
    printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    fails += !ok;
}

static u32 ctx;
static u32 cur(void) { return vm_read32(ctx + 8); }
static void emit_probes(u32 n)
{
    u32 c = cur();
    for (u32 i = 0; i < n; i++) { vm_write32(c, (1u << 18) | PROBE_METHOD); vm_write32(c + 4, i); c += 8; }
    vm_write32(ctx + 8, c);
}
static void emit_nops(u32 bytes) { const u32 c = cur(); for (u32 i = 0; i < bytes; i += 4) vm_write32(c + i, 0); vm_write32(ctx + 8, c + bytes); }
/* A frame: 2 probes, the flip, 1 probe behind it. Returns the IO offset of the flip word. */
static u32 emit_frame(void)
{
    emit_probes(2);
    const u32 flip_io = gcm_ea2io(cur());
    if (!(_cellGcmSetFlipCommand((void*)(uintptr_t)ctx, 1) == CELL_OK && vm_read32(gcm_io2ea(flip_io)) == (GCM_FLIP_MARKER | 1u)))
        check(0, "the flip is queued as a marker in the context");
    emit_probes(1);
    return flip_io;
}
static void flush(void) { vm_write32(GCM_CONTROL_GUEST_ADDR + 0, gcm_ea2io(cur())); }
static u32 put_io(void) { return vm_read32(GCM_CONTROL_GUEST_ADDR + 0); }
static u32 pub_get(void) { return vm_read32(GCM_CONTROL_GUEST_ADDR + 4); }
static void drain(int n) { for (int i = 0; i < n; i++) cellGcm_rsx_process_fifo(); }
static int pending_seen;
static void drain4ms(int n) { for (int i = 0; i < n; i++) { pending_seen |= cellGcm_take_flip_pending(); cellGcm_rsx_process_fifo(); } }
static void beat(int pump_mid)
{
    cellGcmTickVBlank();
    cellGcmTickFlip();
    if (pump_mid) ppu_gcm_pump();
    pending_seen |= cellGcm_take_flip_pending();
    cellGcm_rsx_process_fifo();
    ppu_gcm_pump();
}
static u32 flips(void) { return cellGcm_flip_request_count(); }
static u32 status(void) { return cellGcmGetFlipStatus(); }

static int tn;
static void T(const char* step)
{
    printf("T %02d %-22s get=%08X pub=%08X put=%08X probes=%u flips=%u status=%u hreq=%u hdone=%u vbl=%u pend=%d\n",
           ++tn, step, s_fifo_getoff, pub_get(), put_io(), probes, flips(), status(), h_req, h_done, s_vblank_count,
           pending_seen);
    pending_seen = 0;
}

static void setup(void)
{
    const uint32_t vm_size = ppu_hle_inject_base + 0x10000u;
    vm_base = (uint8_t*)calloc(1, vm_size);
    if (!vm_base) { puts("FAIL: guest VM alloc"); exit(1); }
    ppu_vm_size = vm_size;
    g_ps3_guest_caller = test_caller;
    u32 ctx_out = host_alloc(4, 4);
    (void)cellGcmSetupContext(ctx_out, CMD_SIZE, IO_SIZE, IO_ADDR, host_alloc, host_w32);
    s_display_buffer_set[1] = 1;
    vm_write32(FLIP_OPD, 0x00710000u);
    cellGcmSetFlipHandler((CellGcmFlipHandler)(uintptr_t)FLIP_OPD);
    ctx = host_alloc(0x18, 16);
    const u32 buf = IO_ADDR + 0x200000u;
    vm_write32(ctx + 0x0, buf);
    vm_write32(ctx + 0x4, buf + 0x100000u);
    vm_write32(ctx + 0x8, buf);
    vm_write32(ctx + 0xC, ctx + 0x10);
    vm_write32(ctx + 0x10, TITLE_CB);
    vm_write32(ctx + 0x14, 0);
    s_fifo_getoff = gcm_ea2io(buf);
    vm_write32(GCM_CONTROL_GUEST_ADDR + 0, s_fifo_getoff);
    cellGcmTickVBlank();
    ppu_gcm_pump();
}

/* The trace scenario: every case of the on/off modes, observed only through what both trees have. */
static void run_trace(void)
{
    T("start");
    emit_frame(); emit_frame(); flush(); T("2 frames queued");
    drain(1); T("drain 1");
    drain(1); T("drain 2");
    for (int i = 0; i < 5; i++) (void)cellGcmGetVBlankCount();
    drain(20); drain4ms(4); T("drain 20 + 4x4ms");
    beat(1); T("beat (pump mid)");
    drain(1); T("drain");
    beat(0); T("beat");
    for (int i = 0; i < 12; i++) (void)emit_frame();
    flush(); T("12 frames queued");
    for (int b = 0; b < 8; b++) { drain(6); T("6 passes"); beat(b & 1); T("beat"); }
    for (int b = 0; b < 8; b++) { drain(6); beat(0); }
    T("drained");
    cellGcmSetFlipMode(1); beat(0);
    for (int i = 0; i < 4; i++) (void)emit_frame();
    flush(); drain(5); T("HSYNC 4 frames");
    cellGcmSetFlipMode(CELL_GCM_DISPLAY_VSYNC); beat(0); T("VSYNC again");
    emit_frame(); emit_frame(); emit_nops(GCM_FIFO_CATCHUP_BYTES + 0x1000u); emit_probes(1); flush(); T("backlog queued");
    drain(1); T("backlog drain 1");
    drain(3); T("backlog drain 3");
    beat(1); T("backlog beat");
    drain(2); T("backlog drained");
    beat(0); (void)cellGcmSetFlipCommand(1); (void)cellGcmSetFlipCommand(1); T("2 direct flips");
    beat(0); T("beat");
    beat(0); T("beat");
}

int main(int argc, char** argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char* mode = argc > 1 ? argv[1] : "on";
    setup();
    if (!strcmp(mode, "trace")) { run_trace(); free(vm_base); return 0; }
    const int on = !strcmp(mode, "on");
    printf("[gcm_vsync_flip] mode %s (GCM_VSYNC_GATE=%s)\n", mode, getenv("GCM_VSYNC_GATE") ? getenv("GCM_VSYNC_GATE") : "unset");
    check(s_flip_mode == CELL_GCM_DISPLAY_VSYNC, "the default flip mode is VSYNC");

    /* 1 */
    const u32 f1 = emit_frame();
    const u32 f2 = emit_frame();
    flush();
    probes = 0;
    const u32 flips0 = flips();
    check(on ? h_req == 0 : h_req == 2, on ? "1: no handler call at request time" : "1 (off): the handler fires at request time, as before");
    check(status() == CELL_GCM_FLIP_STATUS_WAITING, "1: status WAITING after the requests");
    drain(1);
    check(flips() == flips0 + 1 && s_fifo_getoff == f1 + 4 && probes == 2, "1: the first flip executes at once and the pass stops after it");
    check(cellGcm_take_flip_pending() == 1, "1: and leaves it pending for the present");

    /* 2 */
    drain(1);
    if (on) {
        check(s_fifo_getoff == f2 && pub_get() == f2 && probes == 5,
              "2: a second flip on the same beat is held: get and the published get stay on the flip word");
        check(flips() == flips0 + 1 && !cellGcm_take_flip_pending(), "2: it is not executed");
        for (int i = 0; i < 5; i++) (void)cellGcmGetVBlankCount();
        drain(20); drain4ms(4);
        check(s_fifo_getoff == f2 && probes == 5 && flips() == flips0 + 1 && !pending_seen,
              "2: 20 more passes, 4 ms drains and vblank-count queries on the same beat do not release it");
        check(status() == CELL_GCM_FLIP_STATUS_WAITING && h_done == 0, "2: nothing completed yet");
        /* 3 */
        const u32 vb = s_vblank_count;
        cellGcmTickVBlank();
        cellGcmTickFlip();
        ppu_gcm_pump();
        check(h_done == 1 && status() == CELL_GCM_FLIP_STATUS_WAITING,
              "3: the beat's TickFlip completes flip 1; status stays WAITING (flip 2 is its own request)");
        (void)cellGcm_take_flip_pending();
        cellGcm_rsx_process_fifo();
        ppu_gcm_pump();
        check(flips() == flips0 + 2 && s_fifo_getoff == f2 + 4 && probes == 5,
              "3: the beat's drain releases flip 2; the pass stops after it");
        check(h_done == 2 && status() == CELL_GCM_FLIP_STATUS_DONE && s_vblank_count == vb + 1,
              "3: flip 2 completes on the beat that released it (DONE, its handler call), not one beat later");
        drain(1);
        check(probes == 6 && s_fifo_getoff == put_io(), "3: the command behind it runs on the following pass");
        beat(0);
        check(h_done == 2, "3: the next beat completes nothing more");
    } else {
        check(flips() == flips0 + 2 && s_fifo_getoff == f2 + 4, "2 (off): the second flip executes on the same beat, as before");
        drain(1);
        check(probes == 6 && s_fifo_getoff == put_io(), "2 (off): the stream drains to put");
        beat(0);
        check(status() == CELL_GCM_FLIP_STATUS_DONE && h_done == 1, "2 (off): one completion on the beat, as before");
    }
    (void)cellGcm_take_flip_pending();

    /* 4 */
    beat(0);
    for (int i = 0; i < 12; i++) (void)emit_frame();
    flush();
    u32 base = flips();
    if (on) {
        /* The flips executed on beat k: those of beat k's own drain and of the passes before beat k+1. */
        int per_beat_ok = 1, done_ok = 1;
        u32 prev = flips();
        for (int b = 0; b < 8; b++) {
            drain(6); drain4ms(2);
            if (flips() != prev + 1) per_beat_ok = 0;
            prev = flips();
            const unsigned d0 = h_done;
            beat(b & 1);
            if (h_done == d0) done_ok = 0;
        }
        check(per_beat_ok, "4: 8 beats x (6 passes + 2 4 ms drains): exactly one flip per beat");
        check(done_ok, "4: every beat completes a flip");
        for (int b = 0; b < 8; b++) { drain(6); beat(0); }
    } else {
        drain(12);
        check(flips() == base + 12, "4 (off): all 12 flips in 12 passes on one beat");
    }
    drain(2);
    check(s_fifo_getoff == put_io(), "4: the stream ends drained");

    /* 5 */
    cellGcmSetFlipMode(1);   /* HSYNC */
    beat(0);
    for (int i = 0; i < 4; i++) (void)emit_frame();
    flush();
    base = flips();
    drain(5);
    check(flips() == base + 4 && s_fifo_getoff == put_io(), "5: HSYNC: 4 flips on one beat, never held");
    cellGcmSetFlipMode(CELL_GCM_DISPLAY_VSYNC);

    /* 6: two flips, then more than GCM_FIFO_CATCHUP_BYTES behind the second one. */
    beat(0);
    const u32 g1 = emit_frame();
    const u32 g2 = emit_frame();
    emit_nops(GCM_FIFO_CATCHUP_BYTES + 0x1000u);
    emit_probes(1);
    flush();
    base = flips();
    drain(1);
    if (on) {
        check(flips() == base + 1 && s_fifo_getoff == g2 && pub_get() == g2,
              "6: the catch-up rule goes on past the first flip, the second one parks the walker");
        drain(3); drain4ms(2);
        check(flips() == base + 1 && s_fifo_getoff == g2, "6: a backlog past GCM_FIFO_CATCHUP_BYTES does not release it");
        const unsigned d0 = h_done;
        beat(1);
        check(flips() == base + 2 && s_fifo_getoff == put_io() && h_done > d0,
              "6: the beat releases it (and completes it); the catch-up rule then drains to put");
    } else {
        check(s_fifo_getoff == g1 + 4 || s_fifo_getoff > g2, "6 (off): the first flip executes");
        drain(3);
        check(flips() == base + 2 && s_fifo_getoff == put_io(), "6 (off): a walker past the catch-up threshold drains to put");
    }

    /* 7 */
    beat(0);
    base = flips();
    (void)cellGcmSetFlipCommand(1);
    (void)cellGcmSetFlipCommand(1);
    check(flips() == base + 2, "7: two flips outside the stream on one beat are not gated");

    printf("[gcm_vsync_flip] %s: %s (%d failed)\n", mode, fails ? "FAIL" : "PASS", fails);
    free(vm_base);
    return fails ? 1 : 0;
}
