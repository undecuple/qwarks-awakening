#!/usr/bin/env bash
# Run the synthetic Vulkan draw-engine fixture on lavapipe in the Linux shell.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
TREE="${RC_P3R_TREE:-$ROOT/work/ps3recomp-patched}"
VIDEO="$(cd "$TREE/libs/video" && pwd)"
case ${1:-rgba16f} in
    rgba16f) fixture=rsx_rgba16f; label=RGBA16F; vk_libs=() ;;
    float32) fixture=rsx_float32; label=FP32; vk_libs=(-lvulkan) ;;
    fif) fixture=rsx_frames_in_flight; label=FIF; vk_libs=() ;;   # R&C 8090-8093
    *) echo "unknown Vulkan colour fixture: $1" >&2; exit 2 ;;
esac
[[ -r "${RC_LVP_ICD:-}" && "${RC_LVP_ICD##*/}" == lvp_icd*.json ]] || {
    echo "FAIL: RC_LVP_ICD must point to the lavapipe ICD manifest" >&2
    exit 1
}
TMP="$(mktemp -d "${TMPDIR:-/tmp}/rc-rsx-colour.XXXXXX")"
trap 'rm -rf -- "$TMP"' EXIT
read -ra vk_cflags <<< "$(pkg-config --cflags sdl2 vulkan)"
read -ra sdl_libs <<< "$(pkg-config --libs sdl2)"
sources=(rsx_vulkan_backend.c rsx_draw_engine.c rsx_dispatch.c rsx_vertex_compact.c
         rsx_vertex_fetch.c rsx_texture_layout.c rsx_vp_decompiler.c rsx_fp_decompiler.c)
# v0.19.0 split surface tiling into rsx_tiling.c; older trees do not have it.
[[ -f "$VIDEO/rsx_tiling.c" ]] && sources+=(rsx_tiling.c)
cd "$TMP"
"${CC:-cc}" -std=gnu17 -O1 -pthread -I "$VIDEO/../../include" -I "$VIDEO" "${vk_cflags[@]}" \
    -c "$ROOT/tools/smoke/test_$fixture.c" "${sources[@]/#/$VIDEO/}"
"${CXX:-c++}" -std=c++17 -O1 -pthread -DPS3RECOMP_HAVE_SPIRV_TRANSLATION=1 \
    -I "$VIDEO/../../include" "$VIDEO/rsx_shader_spirv.cpp" ./*.o \
    -lglslang -lSPIRV -lglslang-default-resource-limits "${sdl_libs[@]}" "${vk_libs[@]}" -ldl -lm -o test
# RC_VK_VALIDATION_LAYERS=<explicit_layer.d of vulkan-validation-layers>: every run under VK_LAYER_KHRONOS_validation
# with synchronization validation; any error or warning the layer logs fails the run (3B refuter ).
val_env=()
if [[ -n "${RC_VK_VALIDATION_LAYERS:-}" ]]; then
    val_env=(VK_LAYER_PATH="$RC_VK_VALIDATION_LAYERS" VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
             VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn,info
             VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG)
fi
# batching off, and on with one or two batches in flight (VK_DRAW_BATCH_INFLIGHT; the frames-in-flight fixture
# checks that two overlap and one never does)
for run in "0 2 -" "1 1 0" "1 2 1"; do
    read -r batch inflight expect <<< "$run"
    bmax=512; [[ $fixture == rsx_frames_in_flight ]] && bmax=${RC_FIF_BATCH_MAX:-8}   # several batches a frame
    [[ $fixture != rsx_frames_in_flight && $inflight == 1 ]] && continue
    echo "$label draw engine (VK_DRAW_BATCH=$batch VK_DRAW_BATCH_INFLIGHT=$inflight)"
    env -u VK_ADD_DRIVER_FILES -u VK_DRIVER_FILES VK_ICD_FILENAMES="$RC_LVP_ICD" \
        LP_NUM_THREADS=2 PS3RECOMP_VK_WINDOW=0 PS3RECOMP_VK_GUEST_PROGRAMS=1 \
        PS3RECOMP_RSX_ENGINE=dispatch PS3RECOMP_SPIRV_CACHE= VK_DRAW_BATCH="$batch" \
        VK_DRAW_BATCH_INFLIGHT="$inflight" VK_DRAW_BATCH_MAX="$bmax" \
        FIF_EXPECT_OVERLAP="${expect/-/}" "${val_env[@]}" ./test 2>&1 | tee run.log
    [[ ${PIPESTATUS[0]} -eq 0 ]] || exit 1
    if (( ${#val_env[@]} )); then
        # the layer's own info line proves it loaded with synchronization validation on
        if ! grep -q "CURRENT-VALIDATION-ENABLED" run.log ||
           ! grep -A8 "CURRENT-VALIDATION-ENABLED" run.log | grep -q "  - Synchronization"; then
            echo "FAIL: the validation layer did not load with synchronization validation" >&2; exit 1
        fi
        if grep -E "Validation (Error|Warning)|SYNC-HAZARD" run.log; then
            echo "FAIL: the validation layer reported the lines above" >&2; exit 1
        fi
        echo "validation: no error or warning (sync validation on)"
    fi
done
