#!/usr/bin/env bash
# Lavapipe test for the Vulkan hook vk_eng_color_copy_rect (R&C patch 8080; recorded into the open batch by 8094):
# test_vk_copy_rect.c copies a sub-rectangle between two RGBA8 colour targets with both offsets, reads it back pixel by
# pixel, checks the refusals, then 8 presented frames each rewriting the source and copying it into a rectangle of its
# own. Runs with batching off and with VK_DRAW_BATCH=1 and two frames in flight (no copy may take a submission and
# wait of its own there). RC_VK_VALIDATION_LAYERS=<explicit_layer.d of vulkan-validation-layers>: both runs under
# VK_LAYER_KHRONOS_validation with synchronization validation; the run fails unless the layer reports Synchronization
# enabled, and on any error, warning or SYNC-HAZARD it logs (as run_rsx_rgba16f_test.sh). Needs the Linux shell
# (`nix develop .#linux`: RC_LVP_ICD, Vulkan, SDL2, glslang). Usage: port/rc/tests/run_vk_copy_rect_test.sh
# Then mutants of rsx_vulkan_backend.c, each of which must fail: the destination offset dropped, the source offset
# dropped, the copy one row high, the destination bounds check dropped, the copy back on a submission and wait of its
# own (8094 undone). Negative control: red on a tree without 8080 (no hook in the table).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
TREE="${RC_P3R_TREE:-$ROOT/work/ps3recomp-patched}"
VIDEO="$(cd "$TREE/libs/video" && pwd)"
[[ -r "${RC_LVP_ICD:-}" && "${RC_LVP_ICD##*/}" == lvp_icd*.json ]] || {
    echo "FAIL: RC_LVP_ICD must point to the lavapipe ICD manifest" >&2
    exit 1
}
grep -q 'vk_eng_color_copy_rect' "$VIDEO/rsx_vulkan_backend.c" || { echo "FAIL rsx_vulkan_backend.c has no patch 8080 hook"; exit 1; }
TMP="$(mktemp -d "${TMPDIR:-/tmp}/rc-vk-copy-rect.XXXXXX")"
trap 'rm -rf -- "$TMP"' EXIT
read -ra vk_cflags <<< "$(pkg-config --cflags sdl2 vulkan)"
read -ra sdl_libs <<< "$(pkg-config --libs sdl2)"
sources=(rsx_draw_engine.c rsx_dispatch.c rsx_vertex_compact.c rsx_vertex_fetch.c rsx_texture_layout.c
         rsx_vp_decompiler.c rsx_fp_decompiler.c)
[[ -f "$VIDEO/rsx_tiling.c" ]] && sources+=(rsx_tiling.c)
mkdir -p "$TMP/o"
( cd "$TMP/o" && "${CC:-cc}" -std=gnu17 -O1 -w -pthread -I "$VIDEO/../../include" -I "$VIDEO" "${vk_cflags[@]}" \
    -c "${sources[@]/#/$VIDEO/}" )
"${CXX:-c++}" -std=c++17 -O1 -pthread -DPS3RECOMP_HAVE_SPIRV_TRANSLATION=1 -I "$VIDEO/../../include" \
    -c "$VIDEO/rsx_shader_spirv.cpp" -o "$TMP/o/spirv.o"
build() {   # out, directory holding the rsx_vulkan_backend.c to test
    "${CC:-cc}" -std=gnu17 -O1 -w -pthread -I "$2" -I "$VIDEO/../../include" -I "$VIDEO" "${vk_cflags[@]}" \
        -c "$ROOT/port/rc/tests/test_vk_copy_rect.c" -o "$1.o" &&
    "${CXX:-c++}" -pthread "$1.o" "$TMP"/o/*.o -lglslang -lSPIRV -lglslang-default-resource-limits "${sdl_libs[@]}" \
        -lvulkan -ldl -lm -o "$1"
}
val_env=()
if [[ -n "${RC_VK_VALIDATION_LAYERS:-}" ]]; then
    val_env=(VK_LAYER_PATH="$RC_VK_VALIDATION_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
             VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn,info
             VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG)
fi
run() {   # binary, log: batching off, then VK_DRAW_BATCH=1 with two frames in flight
    : > "$2"
    for batch in 0 1; do
        echo "copy_rect (VK_DRAW_BATCH=$batch VK_DRAW_BATCH_INFLIGHT=2)" >> "$2"
        env -u VK_ADD_DRIVER_FILES -u VK_DRIVER_FILES VK_ICD_FILENAMES="$RC_LVP_ICD" LP_NUM_THREADS=2 \
            PS3RECOMP_VK_WINDOW=0 PS3RECOMP_VK_GUEST_PROGRAMS=1 PS3RECOMP_RSX_ENGINE=dispatch PS3RECOMP_SPIRV_CACHE= \
            VK_DRAW_BATCH="$batch" VK_DRAW_BATCH_INFLIGHT=2 "${val_env[@]}" "$1" > "$2.one" 2>&1 || { cat "$2.one" >> "$2"; return 1; }
        cat "$2.one" >> "$2"
        if (( ${#val_env[@]} )); then
            if ! grep -q "CURRENT-VALIDATION-ENABLED" "$2.one" ||
               ! grep -A8 "CURRENT-VALIDATION-ENABLED" "$2.one" | grep -q "  - Synchronization"; then
                echo "FAIL: the validation layer did not load with synchronization validation" >> "$2"; return 1
            fi
            if grep -E "Validation (Error|Warning)|SYNC-HAZARD" "$2.one" >> "$2"; then
                echo "FAIL: the validation layer reported the lines above" >> "$2"; return 1
            fi
            echo "validation: no error or warning (sync validation on, VK_DRAW_BATCH=$batch)" >> "$2"
        fi
    done
}
build "$TMP/t" "$VIDEO"
run "$TMP/t" "$TMP/out" || { grep -E 'FAIL|  |Validation|SYNC' "$TMP/out" | head -30; echo "FAIL test_vk_copy_rect"; exit 1; }
grep -E 'all passed|^validation:' "$TMP/out"
mutant() {   # name, sed expression on rsx_vulkan_backend.c
    mkdir -p "$TMP/m/$1"
    sed -e "$2" "$VIDEO/rsx_vulkan_backend.c" > "$TMP/m/$1/rsx_vulkan_backend.c"
    if cmp -s "$VIDEO/rsx_vulkan_backend.c" "$TMP/m/$1/rsx_vulkan_backend.c"; then echo "FAIL mutant $1 did not change the file"; exit 1; fi
    if build "$TMP/m/$1/t" "$TMP/m/$1" 2>/dev/null && run "$TMP/m/$1/t" "$TMP/m/$1/out"; then
        echo "FAIL mutant $1 passed"; exit 1
    fi
    echo "mutant $1: caught"
}
mutant dst-offset-dropped 's/        .dstOffset = { (int32_t)dx, (int32_t)dy, 0 },/        .dstOffset = { 0, 0, 0 },/'
mutant src-offset-dropped 's/        .srcOffset = { (int32_t)sx, (int32_t)sy, 0 },/        .srcOffset = { 0, 0, 0 },/'
mutant one-row-high 's/        .extent = { w, h, 1 },/        .extent = { w, 1, 1 },/'
mutant dst-bounds-dropped 's/        dx >= d->w || dy >= d->h || w > d->w - dx || h > d->h - dy) return 0;/        0) return 0;/'
mutant copy-waits-on-its-own 's/    const int op = vk_op_begin();   \/\* R&C patch 8094 \*\//    const int op = 0; if (vk_begin()) return 0;/;s/    return vk_op_end(op) ? 0 : 1;   \/\* R&C patch 8094 \*\//    (void)op; return vk_submit_and_wait() ? 0 : 1;/'
echo "run_vk_copy_rect_test: PASS"
