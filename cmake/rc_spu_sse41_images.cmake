# Which lifted SPU images build with -msse4.1 (RC_SPU_SSE41_IMAGES in port/rc/CMakeLists.txt), and with what.
# Kept apart from the CMakeLists so port/rc/tests/run_spu_sse41_list_test.sh can check the per-title defaults and the
# flags with cmake -P (no configure, no lift needed).
#
# rc_spu_sse41_default(GAME OUT): the default image list for title GAME (dir names under SPU_DIR). Since 2026-12-01
#   (0.4.2) only these two: SSE4.1 job images are a default for A4O alone until each other
#   family passes its own checks (jobreplay equality, a WAV compare for audio jobs, an A/B run).
#   dlhd: elf_008e3500, the Edge LZMA task (the RE notes s.39, 2026-11-23; no fma op in it; default since 0.4.1).
#   a4o:  RC_A4O_IGJOB_IMAGES (below).
#   every other title: none.
#   Flipping a family on: copy its branch from rc_spu_sse41_candidate into rc_spu_sse41_default (an elseif and its
#   set line; for dlhd add ${RC_BRB_AUDIO_IMAGES} to its set line) and update run_spu_sse41_list_test.sh.
# rc_spu_sse41_candidate(GAME OUT): the opt-in candidate set of title GAME (the 2026-11-30 lists of 84eb465c, the
#   defaults from 2026-11-30 to 2026-12-01). Not used by the build; select one by hand with
#   -DRC_SPU_SSE41_IMAGES=<its images> (or RC_SPU_SSE41_IMAGES=... for tools/build-rc.sh) for an A/B.
#   dlhd: elf_008e3500 + RC_BRB_AUDIO_IMAGES (below).
#   a4o:  the 27 lifted ig job images and the ig job kernel (data/titles/a4o_igjobs.json; the RE notes s.39,
#         2026-11-25): their byte permutes (shufb, rotqby, ...) were byte loops; 25 of them use spu_fma/fms/fnms, which
#         R&C patch 7127 (SPU_FMA_BASE, below) keeps bit-identical to the plain build
#         (port/rc/tests/run_spu_isa_diff_test.sh).
#   2026-11-30 (the same images for the other families, chosen by a read-only review of their lifted job code; no
#   title A/B of these lists yet; candidates only since 2026-12-01, until each family is measured):
#   nexus101, ffa: their 27 ig job images and the ig kernel (data/titles/{nexus101,ffa}_igjobs.json; the same ig kernel
#         as A4O, fnv 599e8c31345059aa, and the same job layout; candidate N1). Both titles wait on ig jobs in igJobWait
#         (FFA phoenix_ph1 695-707 ms/s, Nexus newgame 514-528 ms/s). The images with unsupported SPU words (FFA
#         igjob_00d67e00, Nexus igjob_00cc0180, ...) take the interpreter for those words with or without this list.
#   tods, qfb: every lifted image (21 WWS job modules, the policy module, the Edge zlib task, the raw igcollspu and
#         igCollBroadSpu programs; candidate tods-qfb-spu-sse41). The 2026-11-11 ToD pair built all lifted SPU TUs
#         with -msse4.1 -ffp-contract=off (branch rc-sse41 / ac89, exe e58eacfb vs 318c2fc5, Metropolis t>=300 s):
#         fps mean 47.0 vs 35.7, SPURS worker CPU 1225 vs 2740 ms/s, audio holes 0 vs 442 (one pair). Its regression
#         gate fails were the old fixed-time pad drifting (base arm failed the same way) and, in the reverse pair, the
#         PhysColl host-depth leak fixed by R&C 7120 (porting-status 2026-11-11 07:47, 12:16, 12:21). That build
#         predates SPU_FMA_BASE, which now keeps the fma family on the plain path. QfB: the same engine and image
#         set (its own hashes); not measured.
#   collection_rc1/rc2/rc3: the Edge LZMA task (elf_006be100 / elf_0124a280 / elf_00b35800: the lift is DLHD's
#         elf_008e3500 but for the image name; candidate coll-lzma-sse41) and the Boomrang audio job modules below.
#   RC_BRB_AUDIO_IMAGES (dlhd and collection_rc1/rc2/rc3; candidate brb-audio-sse41): the four shufb-heavy Boomrang
#         audio job modules (1463 / 1382 / 1029 / 755 shufb; same lift in all four titles), all with fma-family ops
#         that SPU_FMA_BASE keeps bit-identical to the plain build.
#   every other title (acit, acit120, nexus, the collection launcher, which lifts no SPU image): none.
# rc_spu_sse41_cache_follow(GAME DEFAULT): a cached RC_SPU_SSE41_IMAGES equal to the default it was last given
#   (RC_SPU_SSE41_IMAGES_AUTO; without it, the 2026-11-23 default) is set to DEFAULT (FORCE); a hand-set list stays.
#   NONE is always hand-set: it never follows.
# rc_spu_sse41_selected(VALUE OUT): the image list a cached VALUE selects. NONE = no image (the plain baseline of an
#   A/B, 2026-11-25): an empty value on a fresh a4o build dir is read as the pre-AUTO default and follows the 28 images,
#   so `-DRC_SPU_SSE41_IMAGES=` cannot select the plain build there; `-DRC_SPU_SSE41_IMAGES=NONE` can, in any build dir.
#   ALL stays ALL (every image); anything else is the list itself.
# rc_spu_sse41_flags(OPTS DEFS): the COMPILE_OPTIONS and COMPILE_DEFINITIONS of a listed image's TU. SPU_FMA_BASE
#   (R&C patch 7127) keeps the fma family on the plain path; SPU_USE_DISPATCH_MT as every lifted SPU TU.
set(RC_A4O_IGJOB_IMAGES
    igkernel_00c82f80
    igjob_00c8b400 igjob_00c8dd80 igjob_00c8ea00 igjob_00cac780 igjob_00cb0100 igjob_00cb5f80 igjob_00cc9080
    igjob_00ce2e00 igjob_00cf8000 igjob_00d05200 igjob_00d08700 igjob_00d09100 igjob_00d0a980 igjob_00d0c800
    igjob_00d0e180 igjob_00d0ec80 igjob_00d28d80 igjob_00d2a700 igjob_00d2b800 igjob_00d3c580 igjob_00d48880
    igjob_00d49380 igjob_00d4a100 igjob_00d4cf00 igjob_00d51c80 igjob_00d7fe00 igjob_00d87e80)

set(RC_NEXUS101_IGJOB_IMAGES
    igkernel_00c16800
    igjob_00c16e80 igjob_00c1ad00 igjob_00c1fb80 igjob_00c20900 igjob_00c21400 igjob_00c2d800 igjob_00c3e580
    igjob_00c3f780 igjob_00c41200 igjob_00c5b680 igjob_00c5c280 igjob_00c5dc00 igjob_00c5fc00 igjob_00c61580
    igjob_00c61f80 igjob_00c65600 igjob_00c7c200 igjob_00c7e780 igjob_00c82100 igjob_00c9a080 igjob_00c9ad00
    igjob_00cab100 igjob_00cc0180 igjob_00cce300 igjob_00ce3500 igjob_00d10900 igjob_00d11c00)
set(RC_FFA_IGJOB_IMAGES
    igkernel_00cf2d80
    igjob_00cfb200 igjob_00cfdb80 igjob_00cfe800 igjob_00d1c580 igjob_00d1ff00 igjob_00d25d80 igjob_00d38e80
    igjob_00d52c00 igjob_00d67e00 igjob_00d75000 igjob_00d78580 igjob_00d78f80 igjob_00d7a800 igjob_00d7c680
    igjob_00d7e000 igjob_00d7eb00 igjob_00d98e80 igjob_00d9a800 igjob_00d9b900 igjob_00dac680 igjob_00db8980
    igjob_00db9480 igjob_00dba200 igjob_00dbd000 igjob_00dc1d80 igjob_00df0100 igjob_00df8180)
set(RC_TODS_SPU_IMAGES
    elf_008ea200 pm_10053d00 igcollspu igcollbroadspu
    jobmod_22b3ce7d624a_e0998 jobmod_2af693e56f11_e0D38 jobmod_2b7a294e0762_eA5E0 jobmod_382119295702_e0080
    jobmod_4128b8eb7daa_e0080 jobmod_4f4008d7a725_e15A0 jobmod_5a45bddbf9dd_e2F88 jobmod_5c9062ea153f_eDFF8
    jobmod_77cddf6be2dd_e2718 jobmod_7800ff9ed86f_e13728 jobmod_789578166ce8_e31F0 jobmod_887900578a93_e1CD8
    jobmod_896397a01fab_e0960 jobmod_bfa5e6f76c84_e1DF0 jobmod_cb40272b86d1_e09B0 jobmod_d28aaa1cc322_e18F0
    jobmod_d3185a89fb89_e1BDE8 jobmod_e1b49d38291b_e2A70 jobmod_e77845f96f57_e7A60 jobmod_e8294dcd1f1b_e16F0
    jobmod_f2a2b6b89610_e1730)
set(RC_QFB_SPU_IMAGES
    elf_007c3980 pm_7dd800 igcollspu igcollbroadspu
    jobmod_06220b29770c_e1CD8 jobmod_1265d9f4f3aa_e16C0 jobmod_235a6a4ab0d3_e1DE0 jobmod_382119295702_e0080
    jobmod_4128b8eb7daa_e0080 jobmod_576998e24a1d_e7A70 jobmod_5a107a70517f_eA5E0 jobmod_5e80aa0df6ad_e2AA0
    jobmod_6375e9725f99_e0950 jobmod_68bf3dfc374d_e31E0 jobmod_68c81e3fe922_e2F78 jobmod_6c70eaf02b0f_e0D38
    jobmod_70cd38fc7709_e18E8 jobmod_73a4cc83a74e_e13728 jobmod_88c47ff35dc0_e2700 jobmod_88d0c07ed7ba_e1728
    jobmod_986721d6c9e7_e0998 jobmod_aec99e77980c_e1590 jobmod_c5ebf6aaee69_e1BCF0 jobmod_d8b20cc4e77a_eDEA0
    jobmod_f8fea0114374_e09B8)
set(RC_BRB_AUDIO_IMAGES
    jobmod_0417fb7918e0_e0080 jobmod_75a815b8c089_e0080 jobmod_d1e42528bc79_e0080 jobmod_559b1c254c74_e0080)

function(rc_spu_sse41_default game out)
    set(list "")
    if(game STREQUAL "dlhd")
        set(list elf_008e3500)
    elseif(game STREQUAL "a4o")
        set(list ${RC_A4O_IGJOB_IMAGES})
    endif()
    set(${out} "${list}" PARENT_SCOPE)
endfunction()

function(rc_spu_sse41_candidate game out)
    set(list "")
    if(game STREQUAL "dlhd")
        set(list elf_008e3500 ${RC_BRB_AUDIO_IMAGES})
    elseif(game STREQUAL "a4o")
        set(list ${RC_A4O_IGJOB_IMAGES})
    elseif(game STREQUAL "nexus101")
        set(list ${RC_NEXUS101_IGJOB_IMAGES})
    elseif(game STREQUAL "ffa")
        set(list ${RC_FFA_IGJOB_IMAGES})
    elseif(game STREQUAL "tods")
        set(list ${RC_TODS_SPU_IMAGES})
    elseif(game STREQUAL "qfb")
        set(list ${RC_QFB_SPU_IMAGES})
    elseif(game STREQUAL "collection_rc1")
        set(list elf_006be100 ${RC_BRB_AUDIO_IMAGES})
    elseif(game STREQUAL "collection_rc2")
        set(list elf_0124a280 ${RC_BRB_AUDIO_IMAGES})
    elseif(game STREQUAL "collection_rc3")
        set(list elf_00b35800 ${RC_BRB_AUDIO_IMAGES})
    endif()
    set(${out} "${list}" PARENT_SCOPE)
endfunction()

function(rc_spu_sse41_flags opts defs)
    set(${opts} "-O2;-msse4.1;-ffp-contract=off" PARENT_SCOPE)
    set(${defs} "SPU_USE_DISPATCH_MT;SPU_FMA_BASE" PARENT_SCOPE)
endfunction()

function(rc_spu_sse41_cache_follow game default)
    if(NOT DEFINED CACHE{RC_SPU_SSE41_IMAGES} OR "$CACHE{RC_SPU_SSE41_IMAGES}" STREQUAL "NONE")
        return()
    endif()
    if(DEFINED CACHE{RC_SPU_SSE41_IMAGES_AUTO})
        set(prev "$CACHE{RC_SPU_SSE41_IMAGES_AUTO}")
    elseif(game STREQUAL "dlhd")
        set(prev "elf_008e3500")
    else()
        set(prev "")
    endif()
    if("$CACHE{RC_SPU_SSE41_IMAGES}" STREQUAL "${prev}" AND NOT "${prev}" STREQUAL "${default}")
        set(RC_SPU_SSE41_IMAGES "${default}" CACHE STRING
            "lifted SPU images (dir names under SPU_DIR, ;-separated, ALL, or NONE) built with -msse4.1 -ffp-contract=off -DSPU_FMA_BASE"
            FORCE)
        message(STATUS "RC_SPU_SSE41_IMAGES follows the new default for ${game}")
    endif()
endfunction()

function(rc_spu_sse41_selected value out)
    if("${value}" STREQUAL "NONE")
        set(${out} "" PARENT_SCOPE)
    else()
        set(${out} "${value}" PARENT_SCOPE)
    endif()
endfunction()
