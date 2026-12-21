# Roadmap

What is planned, in rough order. Done, in progress, planned. No dates: the order is firm, the timing is not.
The port is early work and is moving to a new route: the games' recompiled code will run in the Godot engine, built on
your PC from your own disc dump and your own decrypted executable; the design goal is no emulation. The Godot route is not public yet and has no date. The earlier Windows builds, made with
the previous approach, are frozen: launcher 0.4.3 was the last release, there will be no more releases or fixes for
them, and every existing release stays downloadable.

## 1. Ratchet & Clank on the Godot route (first target)

*Ratchet & Clank*, the first game of the PS3 *Ratchet & Clank Collection* (BCUS98282), comes first.

| | |
|---|---|
| Done | The game's main-CPU (PPU) code is lifted ahead of time from the decrypted executable: 11,739 main-CPU functions lifted (December 2026), none left unresolved; a second lift gave an identical result |
| Done | The library built from the lifted code loads in Godot, which finds all 11,739 functions (December 2026; a check without a window, no picture) |
| Planned | The parts the first boot needs, as native code: the PS3 system services the game calls, its data decoder and its SPU jobs |
| Planned | The first level boots in Godot through the recompiled code, without audio or online |
| Planned | The game's own pictures drawn with Godot's renderer, then audio and saves |
| Planned | Play by hand, and a build you make on your own PC from your own copy |

No release of the Godot route exists yet, and nothing of it has been played.

## 2. The other games on the Godot route

After *Ratchet & Clank*, the other games follow on the same route, starting with *Ratchet & Clank 2* and *3* from the
same Collection. How far each got with the earlier Windows builds is recorded below and in
[FEATURE-PARITY.md](FEATURE-PARITY.md).

## 3. PC options

Planned for the Godot route once the first game is playable: display settings (resolution, widescreen), rebindable
controls in a menu, gamepad prompts. Gameplay changes stay optional.

## 4. Online play

Planned, not started in any game. Online play is planned on the Godot route as part of the port's own services, once
the route reaches the games with online modes on the console: *All 4 One*, *Full Frontal Assault* and *Deadlocked HD*.
Off by default, one online method at a time, and nothing connects unless you choose it: [ONLINE.md](ONLINE.md).

## 5. Co-op for the single-player games (optional)

If it proves possible: an optional co-op mode in the style of *All 4 One* for the single-player games, where a second
player takes a second character. It would be opt-in, a change to the game that is off by default, and is only a plan
until the first prototype shows it can work.

## 6. The earlier Windows builds (frozen)

The launcher and its releases built each game into a native Windows program with the ps3recomp recompiler. Every
existing release stays on the releases page, but launcher 0.4.3 was the last release: there will be no more releases
or fixes for them, and the native Linux build with Vulkan planned for them is dropped. What they reached:

### Ratchet & Clank: All 4 One (their last focus)

| | |
|---|---|
| Done | Builds from the 1.03 update and starts as a Windows program (tested under Proton on Linux only) |
| Done | A scripted new game from the menus reaches the first level, luminopolis (scripted run, 2026-11-18) |
| Done | Luminopolis runs to the end of a 600-second scripted run; the stop about 468 seconds in is fixed (scripted runs, 2026-11-19 and 2026-11-20) |
| Done | Scripted movement in Luminopolis (2026-11-24). Scripted save starts reached locations 1–8 (2026-11-25 to 2026-11-30) |
| Done | A port-written save was reloaded into Luminopolis on a development build (scripted, 2026-12-02) |

Combat, play by hand and campaign completion were not verified.

### Ratchet & Clank Future: Tools of Destruction (earlier work)

The work on *Tools of Destruction* continues in another port effort. What was done here stays recorded:

- The project tested the Windows program under Proton on Linux. A new game reaches Metropolis, where it was played
  by hand with a DualShock 4. Saving in game and travel to later planets were observed. A contributor reported a native
  Windows source build and *Tools of Destruction* boot ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)).
- A scripted new game from an empty install plays about 11 minutes in Metropolis without a crash (scripted, 2026-11-10).
- Known bugs left: picture flicker in one cave, stalls during level loads. Not played through.
- A launcher that builds the program on your machine from your own copy of the game, nothing of the game shipped:
  *Tools of Destruction* and *Ratchet & Clank 2* built from a decrypted EBOOT on Linux, 2026-11-10 (not tried on
  Windows). One full download with everything the build needs, and a first-start download of the build files that asks
  first: in v0.3.0, built by the release workflow (not tried on Windows).

### PC options of the earlier builds

Checked in *Tools of Destruction*: the game window remembers its place and size, and the game keeps running while the
window is moved or resized; display and control settings can be set once for all games, with per-game exceptions;
FSR 1 upscaling is a setting.

### The other games

| Game | PS3 release | State |
|---|---|---|
| Ratchet & Clank Future: Quest for Booty | 2008 | builds; a scripted new game from a fresh install reaches the ship deck, with about 90 seconds of scripted play without errors (one run); not playable |
| Ratchet & Clank Future: A Crack in Time | 2009 | builds (1.20 update); Clank moved in the first level, great_clock_a, in a scripted new game with ps3recomp 0.19.0 (2026-11-27); not playable yet |
| Ratchet & Clank: Full Frontal Assault | 2012 | builds and installs its data (1.05 update); a scripted new game passes the title screen and reaches the level phoenix_ph1, and keeps drawing there to the end of a 420-second run, as does a run from a campaign save (scripted runs, 2026-11-24); not playable |
| Ratchet & Clank: Into the Nexus | 2013 | builds (1.01 update); Ratchet stood and walked in prison_transport (scripted new game, 2026-11-20); leaving the first room is unverified; not playable yet |
| Ratchet & Clank Collection: Ratchet & Clank 1, 2 and 3 (PS2 remasters) | 2012 | each game builds into its own program; a scripted new game reaches its first level with the player under scripted control; not playable |
| Ratchet: Deadlocked HD (PS2 remaster) | 2013 | builds; a scripted new game reached level 1 and drew to the end of the run (2026-11-24); movement was not tested; not playable yet |

What works in each game, feature by feature: [FEATURE-PARITY.md](FEATURE-PARITY.md).

## Not planned

- Distributing the game or any part of it: you always bring your own copy.
