# Roadmap

What is planned, in rough order. Done, in progress, planned. No dates: the order is firm, the timing is not.
The port is early work. Launcher releases are full GitHub releases marked Latest. Notes-only game releases
are prereleases.

## 1. Ratchet & Clank: All 4 One (first target)

| | |
|---|---|
| Done | Builds from the 1.03 update and starts as a Windows program (tested under Proton on Linux only) |
| Done | A scripted new game from the menus reaches the first level, luminopolis (scripted run, 2026-11-18) |
| Done | Luminopolis runs to the end of a 600-second scripted run; the stop about 468 seconds in is fixed (scripted runs, 2026-11-19 and 2026-11-20) |
| Done | Scripted movement in Luminopolis (2026-11-24). Scripted save starts reached locations 1–8 (2026-11-25 to 2026-11-30) |
| Done | A port-written save was reloaded into Luminopolis on a development build (scripted, 2026-12-02) |
| Planned | Verify combat in Luminopolis and play the current build by hand |
| Planned | A full run through the game by hand, with save, audio and input checks |
| Planned | Testing on real Windows (not run so far) and on macOS (not run so far) |

Campaign completion is still unverified.

## 1b. Ratchet & Clank Future: Tools of Destruction (earlier work)

The work on *Tools of Destruction* continues in another port effort; this project's focus moved to *All 4 One*. What
was done here stays recorded, and the program still builds from the same code:

- The project tested the Windows program under Proton on Linux. A new game reaches Metropolis, where it was played
  by hand with a DualShock 4. Saving in game and travel to later planets were observed. A contributor reported a native
  Windows source build and *Tools of Destruction* boot ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)).
- A scripted new game from an empty install plays about 11 minutes in Metropolis without a crash (scripted, 2026-11-10).
- Known bugs left: picture flicker in one cave, stalls during level loads. Not played through.
- A launcher that builds the program on your machine from your own copy of the game, nothing of the game shipped:
  *Tools of Destruction* and *Ratchet & Clank 2* built from a decrypted EBOOT on Linux, 2026-11-10 (not tried on
  Windows). One full download with everything the build needs, and a first-start download of the build files that asks
  first: in v0.3.0, built by the release workflow (not tried on Windows).

## 2. PC options

Started (checked in *Tools of Destruction*, earlier): the game window remembers its place and size, and the game keeps running
while the window is moved or resized; display and control settings can be set once for all games, with per-game
exceptions; FSR 1 upscaling is a setting. Planned after the first game is playable: more display settings (resolution, widescreen), rebindable controls in a
menu, gamepad prompts. Gameplay changes stay optional.

## 3. The other games

*All 4 One* is the priority for feature parity. Work on gaps in the other games can proceed alongside it.
*Tools of Destruction* and *Ratchet & Clank 3* are last in that work because separate port efforts exist. The same tools lift
their main-CPU (PPU) code to C, and every game builds into its own program, including each of the three Collection
games. See the table below and [FEATURE-PARITY.md](FEATURE-PARITY.md).

| Game | PS3 release | State |
|---|---|---|
| Ratchet & Clank Future: Quest for Booty | 2008 | builds; a scripted new game from a fresh install reaches the ship deck, with about 90 seconds of scripted play without errors (one run); not playable |
| Ratchet & Clank Future: A Crack in Time | 2009 | builds (1.20 update); Clank moved in the first level, great_clock_a, in a scripted new game with ps3recomp 0.19.0 (2026-11-27); not playable yet |
| Ratchet & Clank: All 4 One | 2011 | first target: builds (1.03 update); scripted input moved the character in Luminopolis (2026-11-24), and scripted save starts reached locations 1–8 by 2026-11-30; not playable yet |
| Ratchet & Clank: Full Frontal Assault | 2012 | builds and installs its data (1.05 update); a scripted new game passes the title screen and reaches the level phoenix_ph1, and keeps drawing there to the end of a 420-second run, as does a run from a campaign save (scripted runs, 2026-11-24); not playable |
| Ratchet & Clank: Into the Nexus | 2013 | builds (1.01 update); Ratchet stood and walked in prison_transport (scripted new game, 2026-11-20); leaving the first room is unverified; not playable yet |
| Ratchet & Clank Collection: Ratchet & Clank 1, 2 and 3 (PS2 remasters) | 2012 | each game builds into its own program; a scripted new game reaches its first level with the player under scripted control; not playable |
| Ratchet: Deadlocked HD (PS2 remaster) | 2013 | builds; a scripted new game reached level 1 and drew to the end of the run (2026-11-24); movement was not tested; not playable yet |

What works in each game, feature by feature: [FEATURE-PARITY.md](FEATURE-PARITY.md).

## 4. Native Linux build with Vulkan

The Linux player release builds Windows game programs and runs them through Proton. The goal is a native Linux
program for every game from the same ported code, using Vulkan. Windows with Direct3D 12 stays the first target.

## 5. Online play through re-psn

Planned, not started in any game: [ONLINE.md](ONLINE.md). The games with online modes on the console are *All 4 One*,
*Full Frontal Assault* and *Deadlocked HD*; the order is not set. Off by default, one online method at a time, and
nothing connects unless you choose it.

## 6. Co-op for the single-player games (optional)

If it proves possible: an optional co-op mode in the style of *All 4 One* for the single-player games, where a second
player takes a second character. It would be opt-in, a change to the game that is off by default, and is only a plan
until the first prototype shows it can work.

## Not planned

- Distributing the game or any part of it: you always bring your own copy.
