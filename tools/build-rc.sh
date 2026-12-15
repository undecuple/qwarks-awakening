#!/usr/bin/env bash
# Memory-safe Windows build of one R&C game (port/rc, RC_TITLE, default tods) on the machine shared with the other ports.
# From the Toro Lets Party port's tools/build-tlp.sh at a46f947 (itself KZ2 bffa40a / KZ3 78bf574 tools/build-kz3.sh;
# RC_* -> RC_*). Take a build slot outside the sandbox (shared-docs/locks.md; the lock directory is not mounted inside):
#   LOCK_EST_MIN=25 "$LOCK_SH" build -- nix develop .#win --command tools/sandbox.sh -- env RC_HELD_LOCKS=build tools/build-rc.sh build/rc-tods-win
# ($LOCK_SH: the machine's shared lock helper, the Killzone 3 port's tools/agents/lock.sh here.)
# Inputs: $RC_OUT/ps3recomp-patched (tools/ps3recomp-patched.sh) and $RC_OUT/recomp/<game> (tools/lift.sh); RC_OUT
# defaults to work. RC_CCACHE_DIR (default $RC_OUT/ccache) moves the compiler cache (the remote build: /work/ccache).
# Memory (KZ3's measurements, 2026-10-08..11): a cc1plus on a 64-chunk lifted file peaks at 0.7-1.3 GB (up to 5.3 GB on
# some); -j8/-j20 next to Proton ran the 31 GB machine out of memory three times. So: jobs = (MemAvailable - 8 GB
# reserve) / RC_BUILD_JOB_MB (default 2048) / build slots in use, 1..RC_BUILD_JOBS_MAX (default 6); oom_score_adj 1000.
set -euo pipefail
DIR="${1:?usage: build-rc.sh BUILD_DIR [cmake --build args]}"; shift
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GAME="${RC_TITLE:-tods}"   # RC_GAME is the sandbox's game-disc path, not a title
EXE="$GAME"   # the exe's name: the title, except update lifts (acit120 -> acit.exe, nexus101 -> nexus.exe)
case "$GAME" in acit120) EXE=acit ;; nexus101) EXE=nexus ;; collection_rc[123]) EXE="${GAME#collection_}" ;; esac   # the Collection's games: rc1.exe..rc3.exe (build_profiles.json)
OUT="${RC_OUT:-work}"; case "$OUT" in /*) ;; *) OUT="$ROOT/$OUT" ;; esac
PT="$OUT/ps3recomp-patched"
MAINC="$ROOT"; [[ -f "$ROOT/.rc-main" ]] && MAINC="$(cat "$ROOT/.rc-main")"
LOCKS="${RC_LOCK_DIR:-$(cat "$MAINC/.rc-lockdir" 2>/dev/null || echo "$MAINC/work/locks")}"
[[ "$LOCKS" == "$MAINC/work/locks" ]] && mkdir -p "$LOCKS"   # only the repo's own lock dir is created
[[ -d "$LOCKS" ]] || { echo "build-rc: $LOCKS missing (lock directory from .rc-lockdir)" >&2; exit 2; }
# Refuse a patched toolkit older than the patch set (RC_ALLOW_STALE_PATCHES=1 overrides).
[[ -f "$PT/CMakeLists.txt" ]] || { echo "build-rc: no $PT: run tools/ps3recomp-patched.sh first" >&2; exit 3; }
if [[ "${RC_ALLOW_STALE_PATCHES:-0}" != 1 ]]; then
  want="$(cat "$ROOT"/port/patches/*.patch | sha256sum | cut -c1-16)-$(git -C "$ROOT/third_party/ps3recomp" rev-parse --short HEAD 2>/dev/null)"
  have="$(cat "$PT/.rc-patchset" 2>/dev/null || true)"
  [[ "$have" == "$want" ]] || { echo "build-rc: $PT is stale ($have, want $want): run tools/ps3recomp-patched.sh first" >&2; exit 3; }
fi
# Release builds (the version comes from the tag): RC_RELEASE_TAG must be a release tag, launcher-vMAJOR.MINOR.PATCH
# or <game id>-vMAJOR.MINOR.PATCH (a plain vX.Y.Z, the tags before is still read), and its version must equal the exe's version, the project VERSION in port/rc/CMakeLists.txt (tools/release/bump_version.py keeps it
# equal to names.VERSION). Unset (every dev build) = no check.
if [[ -n "${RC_RELEASE_TAG:-}" ]]; then
  [[ "$RC_RELEASE_TAG" =~ ^([a-z0-9]+-)?v([0-9]+\.[0-9]+\.[0-9]+)$ ]] || { echo "build-rc: RC_RELEASE_TAG '$RC_RELEASE_TAG' is not launcher-vMAJOR.MINOR.PATCH or <game id>-vMAJOR.MINOR.PATCH" >&2; exit 3; }
  tagv="${BASH_REMATCH[2]}"
  exev="$(sed -nE 's/^[[:space:]]+VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+)[[:space:]]*$/\1/p' "$ROOT/port/rc/CMakeLists.txt" | head -1)"
  [[ "$tagv" == "$exev" ]] || { echo "build-rc: tag $RC_RELEASE_TAG but port/rc/CMakeLists.txt VERSION is ${exev:-none}" >&2; exit 3; }
fi
GO="${RC_BUILD_GUARDS_ONLY:-0}"   # guards only: check, never configure (the remote client runs this outside the nix shell)
pt_stamp="$(cat "$PT/.rc-patchset" 2>/dev/null || true)"
# Lifted SPU images (tools/spu/lift_spu.sh): point the cache at $OUT/spu/lift when it has a registration TU
# (the CMake default port/rc/spu does not exist). RC_SPU=0 builds without them.
SPU_LIFT="$OUT/spu/$GAME/lift"
# A missing lift is refused (2026-11-11): the fallback directory does not exist, so the build used to succeed silently
# and the exe stalled once the game started its raw SPUs (a fresh worktree without the work/spu link).
if [[ "${RC_SPU:-1}" != 0 && ! -f "$SPU_LIFT/spu_workloads.c" ]]; then
  echo "build-rc: no lifted SPU images at $SPU_LIFT (spu_workloads.c): run tools/spu/lift_spu.sh, link work/spu/$GAME in a worktree (tools/worktree-setup.sh), or set RC_SPU=0 to build without them" >&2
  exit 5
fi
if [[ "${RC_SPU:-1}" != 0 ]]; then want_spu="$SPU_LIFT"; else want_spu="$ROOT/port/rc/$GAME/spu"; fi
# The lift must announce exactly the overrides of the game's list port/rc/<game>/ppu_overrides.txt (a host override is
# compiled only when the lift announced PPU_OVERRIDE_<addr>); RC_ALLOW_STALE_LIFT=1 overrides.
recomp_l="$(sed -n 's/^RECOMP_DIR:[A-Z]*=//p' "$DIR/CMakeCache.txt" 2>/dev/null || true)"; recomp_l="${recomp_l:-$OUT/recomp/$GAME}"
ann="$recomp_l/ppu_overrides.h"; [[ -f "$ann" ]] || ann="$recomp_l/ppu_recomp.h"
ovr_list="$ROOT/port/rc/$GAME/ppu_overrides.txt"; [[ -f "$ovr_list" ]] || ovr_list=/dev/null
if [[ -f "$ann" && "${RC_ALLOW_STALE_LIFT:-0}" != 1 ]]; then
  want="$( (grep -oE '^[[:space:]]*[0-9A-Fa-f]{8}' "$ovr_list" || true) | tr -d ' \t' | tr a-f A-F | sort -u)"
  have="$( (grep -oE 'PPU_OVERRIDE_[0-9A-Fa-f]{8}' "$ann" || true) | cut -c14- | tr a-f A-F | sort -u)"
  [[ "$want" == "$have" ]] || { echo "build-rc: the lift in $recomp_l does not match ${ovr_list#$ROOT/}: run tools/lift.sh" >&2; exit 3; }
fi
# RC_SPU_SSE41_IMAGES (2026-11-30; the two arms of an SPU SSE4.1 A/B from one commit, tools/remote/rcremote.py
# --spu-sse41): unset = the build dir's cache as it is (cmake/rc_spu_sse41_images.cmake: a hand-set list stays);
# default = the title default again (the cache entry is removed, so a hand-set list or NONE does not stay);
# NONE, ALL or image names (',' or ';' between them) = that value (-D). The cached value is printed in every build
# log, and a requested value the cache does not hold after configure stops the build.
sse41_re='^(default|NONE|ALL|[A-Za-z0-9_]+([,;][A-Za-z0-9_]+)*)$'
if [[ -n "${RC_SPU_SSE41_IMAGES+x}" && ! "${RC_SPU_SSE41_IMAGES}" =~ $sse41_re ]]; then
  echo "build-rc: RC_SPU_SSE41_IMAGES '$RC_SPU_SSE41_IMAGES' is not default, NONE, ALL or image names" >&2; exit 3
fi
# Guards only: the checks above passed, build nothing here.
[[ "$GO" == 1 ]] && { echo "build-rc: guards ok" >&2; exit 0; }
cache_val() { sed -n "s/^$1:[A-Z]*=//p" "$DIR/CMakeCache.txt" 2>/dev/null | head -1 || true; }
cache_has() { grep -q "^$1:" "$DIR/CMakeCache.txt" 2>/dev/null; }
# Configure at most once per build (2026-12-07; a fresh dir used to configure three times: the first configure, the
# toolkit-stamp block, the SPU_DIR block, then once more for the ccache launchers, which re-wrote every rule).
# One argument list, one cmake call when the cache is missing or any input differs: the patched toolkit
# (.rc-configured-stamp; ps3recomp collects its sources with file(GLOB_RECURSE) without CONFIGURE_DEPENDS, so a patch
# that adds a source file, 6003's cellSpursLFQueue.c, is not linked from an old cache: undefined
# _cellSpursLFQueuePushBody), SPU_DIR, the ccache launchers and RC_SPU_SSE41_IMAGES.
cfg=(); why=()
if [[ ! -f "$DIR/CMakeCache.txt" ]]; then
  cfg+=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64.cmake" -DCMAKE_BUILD_TYPE=RelWithDebInfo
        -DPython3_EXECUTABLE="$(command -v python3)" -DRC_GAME="$GAME" -DRC_EXE="$EXE" -DPS3RECOMP_DIR="$PT"
        -DRECOMP_DIR="$OUT/recomp/$GAME")
  why+=("no cache")
fi
# Dirs from before 2026-12-07 have no .rc-configured-stamp: their .rc-toolkit-stamp was written at configure.
cfg_have="$(cat "$DIR/.rc-configured-stamp" 2>/dev/null || cat "$DIR/.rc-toolkit-stamp" 2>/dev/null || true)"
[[ "$cfg_have" == "$pt_stamp" ]] || why+=("toolkit ${cfg_have:-none} -> $pt_stamp")
[[ "$(cache_val SPU_DIR)" == "$want_spu" ]] || why+=("SPU_DIR")
cfg+=(-DSPU_DIR="$want_spu")
if command -v ccache >/dev/null && [[ "${RC_CCACHE:-1}" != 0 ]]; then
  export CCACHE_DIR="${RC_CCACHE_DIR:-$OUT/ccache}" CCACHE_BASEDIR="$ROOT" CCACHE_MAXSIZE=20G CCACHE_COMPRESS=1
  cfg+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
  [[ "$(cache_val CMAKE_CXX_COMPILER_LAUNCHER)" == ccache && "$(cache_val CMAKE_C_COMPILER_LAUNCHER)" == ccache ]] || why+=("ccache")
fi
if [[ -n "${RC_SPU_SSE41_IMAGES+x}" ]]; then
  if [[ "$RC_SPU_SSE41_IMAGES" == default ]]; then
    cfg+=(-U RC_SPU_SSE41_IMAGES)
    if ! cache_has RC_SPU_SSE41_IMAGES_AUTO || [[ "$(cache_val RC_SPU_SSE41_IMAGES)" != "$(cache_val RC_SPU_SSE41_IMAGES_AUTO)" ]]; then
      why+=("RC_SPU_SSE41_IMAGES=default")
    fi
  else
    cfg+=("-DRC_SPU_SSE41_IMAGES=${RC_SPU_SSE41_IMAGES//,/;}")
    [[ "$(cache_val RC_SPU_SSE41_IMAGES)" == "${RC_SPU_SSE41_IMAGES//,/;}" ]] || why+=("RC_SPU_SSE41_IMAGES")
  fi
fi
if (( ${#why[@]} )); then
  echo "build-rc: configure ($(IFS=,; echo "${why[*]}"))" >&2
  rm -f "$DIR/.rc-configured-stamp"
  cmake -S "$ROOT/port/rc" -B "$DIR" "${cfg[@]}" >>"$DIR.configure.log" 2>&1 || { tail -20 "$DIR.configure.log" >&2; exit 4; }
  echo "$pt_stamp" > "$DIR/.rc-configured-stamp"
fi
# .rc-toolkit-stamp names the patch set of the exe in this dir (tools/level_sweep.py exe_status trusts it), so it is
# written only after a build that returned 0 (2026-12-07: it was written at configure, and a compile that failed after
# a re-configure left the old exe labelled with the new patch set). A stamp of another patch set goes before compiling.
[[ "$(cat "$DIR/.rc-toolkit-stamp" 2>/dev/null || true)" == "$pt_stamp" ]] || rm -f "$DIR/.rc-toolkit-stamp"
sse41_have="$(cache_val RC_SPU_SSE41_IMAGES)"; sse41_kind="no cache entry"
if cache_has RC_SPU_SSE41_IMAGES; then
  sse41_kind=hand-set
  cache_has RC_SPU_SSE41_IMAGES_AUTO && [[ "$sse41_have" == "$(cache_val RC_SPU_SSE41_IMAGES_AUTO)" ]] && sse41_kind=default
fi
echo "build-rc: RC_SPU_SSE41_IMAGES=${sse41_have//;/,} ($sse41_kind)" >&2
if [[ -n "${RC_SPU_SSE41_IMAGES+x}" ]]; then
  if [[ "$RC_SPU_SSE41_IMAGES" == default && "$sse41_kind" != default ]] \
     || [[ "$RC_SPU_SSE41_IMAGES" != default && "$sse41_have" != "${RC_SPU_SSE41_IMAGES//,/;}" ]]; then
    echo "build-rc: RC_SPU_SSE41_IMAGES=$RC_SPU_SSE41_IMAGES requested, but the cache holds the above" >&2; exit 4
  fi
fi
# Build slots across checkouts (tools/agents/slotlock.sh, private tooling): skipped when it is not there.
SLOTS="${RC_BUILD_SLOTS:-1}"; [[ "$SLOTS" =~ ^[1-9][0-9]*$ ]] || SLOTS=1; SLOT=none; in_use=1
if [[ -f "$ROOT/tools/agents/slotlock.sh" ]]; then
  # shellcheck source=agents/slotlock.sh
  source "$ROOT/tools/agents/slotlock.sh"
  if [[ " ${RC_HELD_LOCKS:-} " == *" build "* ]]; then SLOT=held   # run under the build lock
  else slot_take "$LOCKS" build "$SLOTS"; fi
  in_use=$(slot_held "$LOCKS" build "$SLOTS"); (( in_use < 1 )) && in_use=1
elif [[ " ${RC_HELD_LOCKS:-} " != *" build "* ]]; then
  # R&C has no slotlock.sh and the shared lock dir is not mounted in the sandbox: the slot is taken outside it
  # (2026-10-19: builds ran without one, unseen). Wrap the whole command, see the header.
  echo "build-rc: WARNING: no shared build slot held (run under KZ3's tools/agents/lock.sh build, see header)" >&2
fi
echo 1000 > /proc/self/oom_score_adj 2>/dev/null || true
avail_mb=$(( $(awk '/MemAvailable/{print $2}' /proc/meminfo) / 1024 ))
job_mb="${RC_BUILD_JOB_MB:-2048}"; jobs_max="${RC_BUILD_JOBS_MAX:-6}"
jobs=$(( (avail_mb - 8192) / job_mb / in_use )); (( jobs < 1 )) && jobs=1; (( jobs > jobs_max )) && jobs=$jobs_max
# Optional temporary cap in the lock directory (build-cap = "EXPIRY_EPOCH MAXJOBS").
if read -r cap_until cap_jobs < "$LOCKS/build-cap" 2>/dev/null && (( $(date +%s) < cap_until )); then
  (( jobs > cap_jobs )) && jobs=$cap_jobs; renice -n 10 -p $$ >/dev/null 2>&1 || true
fi
echo "build-rc: $DIR with -j$jobs ($(( avail_mb / 1024 )) GB available; build slot $SLOT)" >&2
t0=$(date +%s); rc=0
cmake --build "$DIR" -j"$jobs" "$@" || rc=$?
echo "build-rc: done in $(( $(date +%s) - t0 )) s (-j$jobs, exit $rc)" >&2
(( rc == 0 )) && echo "$pt_stamp" > "$DIR/.rc-toolkit-stamp"
# Stage the exe alone with SDL3.dll and its zlib licence in work/stage/<game>:
# proton-test.sh copies the exe's whole directory, and the build dir's read-only CMake files broke that copy (2026-10-19).
# RC_STAGE=0 skips it (the remote build, tools/remote/image/build.sh: the client stages the fetched exe here instead).
if (( rc == 0 )) && [[ -f "$DIR/$EXE.exe" && "${RC_STAGE:-1}" != 0 ]]; then
  STAGE="$OUT/stage/$GAME"; mkdir -p "$STAGE"
  # Copy to a temporary name in the stage folder, then rename over the old exe (2026-12-07): a plain cp wrote into the
  # staged file in place, so a killed copy left a partial exe (the 0-byte-exe case of tools/stage-exe.sh) and a run
  # that had the old exe open saw it change under it.
  stage_tmp="$(mktemp "$STAGE/.$EXE.exe.XXXXXX")"
  trap 'rm -f "$stage_tmp"' EXIT
  cp "$DIR/$EXE.exe" "$stage_tmp"
  chmod --reference="$DIR/$EXE.exe" "$stage_tmp"
  cmp -s "$DIR/$EXE.exe" "$stage_tmp" || { echo "build-rc: the staging copy of $EXE.exe differs from the build" >&2; exit 6; }
  mv -f "$stage_tmp" "$STAGE/$EXE.exe"
  trap - EXIT
  if python3 "$ROOT/tools/release/stage_sdl3.py" --out "$STAGE" >&2; then
    mv -f "$STAGE/LICENSE.txt" "$STAGE/SDL3-LICENSE.txt"
  else
    echo "build-rc: SDL3.dll not staged: pads fall back to XInput" >&2
  fi
  echo "build-rc: staged $STAGE" >&2
fi
exit $rc
