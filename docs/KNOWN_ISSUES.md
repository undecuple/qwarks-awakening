# Known issues

Known problems of the current release, as measured. No game is playable from start to finish yet; see
[RELEASE-CRITERIA.md](RELEASE-CRITERIA.md) for what the states mean.

How the runs were made:

| | |
|---|---|
| Where | The Windows program under Proton on Linux, in every run named here |
| Hardware (2026-11-12 and 2026-11-13) | NVIDIA GeForce RTX 4060, driver 595.112.07, Intel Core i7-12700KF, GE-Proton11-7 |
| Scripted run | A script presses the pad's buttons at set times; the level runs below had no input at all |
| Hand play | A person with a pad; named as such |
| Frame rate | Frames presented to the screen per second |

## Installing and starting

### "Windows protected your PC"

The setup and the programs are not signed, so Windows SmartScreen may stop them on
the first start. Choose "More info", then "Run anyway".

### Antivirus warnings

Some antivirus programs flag new programs that have no signature. Compare the file with
`SHA256SUMS` on the release page. If it matches, restore the file or allow it.
From 0.4.3 on, each downloaded file also has a signed build record: with the GitHub CLI,
`gh attestation verify FILE -R undecuple/qwarks-awakening` checks that this project's release workflow built it.

### Windows game test coverage

The installer and programs target Windows 10 and 11. The project tested the Windows game programs under Proton
on Linux. A contributor reported a native Windows source build and *Tools of Destruction* boot ([README status](../README.md#status)).
Release CI built the launcher and installer on Windows.

### Exit code 3 on Linux with a headless X server

On a bare X server without GLX, such as headless Xvfb, the NVIDIA Vulkan driver can crash while creating the
swap chain (the images used to display the game). Wine then ends the game with exit code 3. This was measured
on a second test PC on 2026-11-26: GeForce RTX 2060, NVIDIA driver 620.70, CachyOS, GE-Proton11-7.

A normal desktop using Xorg, XWayland or gamescope with GLX available is not affected by this missing-GLX problem.
For headless use, give the X server a GL driver; for example, set `LIBGL_DRIVERS_PATH` to Mesa's `dri` folder
when starting the X server. Exit code 3 has other causes too; see the README's
[troubleshooting table](../README.md#if-something-goes-wrong) and check the last game log lines.

## All games

### Sound barely checked

Most scripted test runs have sound output turned off. In a *Tools of Destruction* hand-play session (2026-11-13),
sound stuttered or repeated in the first menus. A scripted *All 4 One* diagnostic (2026-11-30) captured 590 seconds
of stereo output. The mix has yet to be listened to or compared with RPCS3.

### No in-game settings menu yet

Settings are in the `.ini` files described in the README.

## *Tools of Destruction*

### Not played through

It can be played by hand from its first level (an earlier build, 2026-10-22). A scripted
new game plays about 11 minutes in Metropolis without a crash (2026-11-10). Nobody has played it to the end, so
later levels are untested as play.

### Frame rate below the 60 the game's display mode asks for

The game's code sets a display mode that shows up to
60 frames per second. In scripted runs with no input, the port started directly in each of 17 levels
(2026-11-12 and 2026-11-13, 300 seconds each). Over the last two minutes it showed about 12 to 59 frames per
second, counted each second, depending on the level. 11 of the 17 were under 30. Hand play of an earlier build ran
at about 37 frames per second in Fastoon (2026-10-22).

### Stalls at level loads

The first time a level loads, it stops while graphics pipelines are built. Metropolis's
first frame came after about 24 s in a scripted run with an empty shader cache (2026-11-14), while 181 pipelines were
built one after another. With the pipeline look-ahead on (`LD_PSO_AHEAD=1`, which hung the pause menu in earlier tests) it came after
12.6 and 15.8 s in two runs (2026-11-12). The game's own
graphics-stall notice can show during them. Shorter pauses follow after the level starts. Three scripted runs of an
earlier build (2026-11-11) had three each: eight of them 3.2 to 3.7 s and one 8.4 s. A second start with the cache
of the first is much shorter (1.3 s in one run).

### Two script errors in the log

The game's scripts report two caught errors when its settings tables are read,
and again at each respawn. Both come from the game's data. The first is an empty row in one of its tables, which
gives the same error on the console. The second names a setting the game does not have; it is believed to fail the
same way on the console (not proven). Neither stops the game.

### Flicker in one cave

The picture flickers inside one cave on Fastoon.

### Pipeline look-ahead and the pause menu

With `LD_PSO_AHEAD=1`, the game hung when the pause menu opened in four scripted runs (2026-11-13).
Look-ahead has been off by default since 0.3.1 (see [CHANGELOG.md](../CHANGELOG.md)). In one scripted direct
start on the ps3recomp 0.19.0 development build (2026-11-27), with look-ahead enabled, pause opened twice and
the game drew to the end of the run. Switch it on only to test it.

### Smoke drawn as dark patches

In hand play (2026-11-13 and 2026-11-14) smoke near Ratchet in Metropolis is drawn as flat, dark brown patches with
hard edges. Fire looks right.

### Pause menu quit entries

The quit entries of the pause menu are off unless `RC_PAUSE_QUIT=1`. They are drawn
below the menu's box, and QUIT TO MAIN MENU loads the last save again.

## Other games

None of the other games is playable yet. Each one's furthest point and where it stops are in the README's status
table and in [CHANGELOG.md](../CHANGELOG.md).

### *All 4 One*: a dark smear and violet glass in location 1

In location 1, Aldaros Plains (crumbler), a dark smear shows near the hero and the glass in the light shaft is dark
violet. The PS3 and the RPCS3 emulator show neither. Seen in scripted runs from a save (2026-11-25 to 2026-12-01), on
the main test PC and on a laptop with a GeForce GTX 1050; the cause is not found yet.

### *All 4 One*: earlier Luminopolis fall and respawn loop

In hand play on 2026-11-14, the characters fell through the floor of Luminopolis's first arena. A later fix ended
the fall and respawn loop in scripted regression runs. In a scripted save run on 2026-11-24, the character moved
on five of seven probes over 683 seconds in Luminopolis. Combat completion and hand play on the newer build still
need checking.
