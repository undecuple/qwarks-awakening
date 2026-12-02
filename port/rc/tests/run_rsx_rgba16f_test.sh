#!/usr/bin/env bash
# Run the synthetic Vulkan draw-engine fixture on lavapipe in the Linux shell.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
TREE="${RC_P3R_TREE:-$ROOT/work/ps3recomp-patched}"
VIDEO="$(cd "$TREE/libs/video" && pwd)"
case ${1:-rgba16f} in
    rgba16f) fixture=rsx_rgba16f; label=RGBA16F; vk_libs=() ;;
    float32) fixture=rsx_float32; label=FP32; vk_libs=(-lvulkan) ;;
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
for batch in 0 1; do
    echo "$label draw engine (VK_DRAW_BATCH=$batch)"
    env -u VK_ADD_DRIVER_FILES -u VK_DRIVER_FILES VK_ICD_FILENAMES="$RC_LVP_ICD" \
        LP_NUM_THREADS=2 PS3RECOMP_VK_WINDOW=0 PS3RECOMP_VK_GUEST_PROGRAMS=1 \
        PS3RECOMP_RSX_ENGINE=dispatch PS3RECOMP_SPIRV_CACHE= VK_DRAW_BATCH="$batch" ./test
done
