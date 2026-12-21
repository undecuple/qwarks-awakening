# Requirements

What you need to build and run the port, kept current as the port changes. The port is moving to a new route: the games'
recompiled code will run in the Godot engine, built on your PC from your own disc dump and your own decrypted
executable; the design goal is no emulation. *Ratchet & Clank*, from the PS3 *Ratchet & Clank Collection*, comes first; the route is
work in progress, not public yet, and has no playable build or release, so what it needs is marked planned where it was not checked. The earlier Windows
builds, made with the previous approach, are frozen (launcher 0.4.3 was the last release, with no more releases or
fixes; every existing release stays downloadable); their requirements are
the ones measured on *Tools of Destruction* below. The project tested those Windows programs under Proton on Linux. A
contributor reported a native Windows source build and *Tools of Destruction* boot ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)). Nothing below is a promise of a playable game.

## What you need from your own copy of the game

| Item | Required | Details |
|---|---|---|
| **Ratchet & Clank Collection disc, US release, for the Godot route** | yes (planned) | Title ID **BCUS98282**, disc version 02.00, as a decrypted folder that holds `PS3_GAME/`. *Ratchet & Clank* is the first game on the Godot route. Other regions and IDs are untested. You make your own dump; the port ships none of the game. |
| **Ratchet & Clank Future: Tools of Destruction disc, US release, for the earlier Windows builds** | yes | Title ID **BCUS98127** (disc version, no update), as a decrypted folder that holds `PS3_GAME/`. Other regions and IDs are untested. You make your own dump; the port ships none of the game. The other games those builds accept are listed in the [README](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#what-you-need). |
| **Decrypted executable** | yes | The game's executable on the disc is encrypted; the port needs its decrypted form, made from your own copy: `RC1.ppu.elf` for *Ratchet & Clank* on the Godot route (the build checks it by its hash), `EBOOT.elf` for *Tools of Destruction*. This project gives no decryption tools or instructions; [RPCS3](https://rpcs3.net) and its documentation are the place to start for dumping questions. |
| **PS3 system firmware** | no | Not needed. The earlier Windows builds reimplement the PS3 system libraries in their runtime; on the Godot route they become native services of the port (planned). |
| **PlayStation Network account** | no | Online play is not supported yet; see [ONLINE.md](ONLINE.md). |

## Hardware

**Godot route:** not measured yet. So far its library has been built and loaded on Linux only; which systems, GPUs and
how much memory it needs will be listed here once a level boots. The table is for the earlier Windows builds.

| | Needed | Basis |
|---|---|---|
| **OS** | Windows 10/11 x64 or Linux x86-64 | Build with the launcher on either OS or follow [BUILDING.md](BUILDING.md) for source builds. The Linux release runs the Windows program through Proton. macOS is untested |
| **GPU** | Direct3D 12 support | Project tests under Proton include the NVIDIA GeForce RTX 4060. A contributor reported a native Windows ToD boot on a GeForce RTX 5070 ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)). Minimum GPU requirements are unmeasured |
| **Input** | A gamepad or keyboard | Tested with a DualShock 4, read through SDL3. Keyboard: default keys for every pad button, played by hand on *Tools of Destruction* (2026-11-03). Mouse look: opt-in, checked only in scripted runs |
| **RAM** | 16 GB or more to build | Each lifted source chunk can take 1 to 2 GB to compile; the build script picks the number of parallel jobs from free memory. Memory needed to play: not measured |
| **Disk** | The game dump plus several GB for the lifted sources and build | One Linux launcher build used about 0.7 GB ([Linux builds](https://github.com/undecuple/qwarks-awakening/blob/main/docs/LINUX.md#building-games-on-linux)) |
| **CPU** | x86-64 with SSE4.1 for every game | If SSE4.1 is missing, the Windows program shows a processor warning and exits with code 3 before opening the game log. |

**Frame rate (earlier Windows builds).** One October 2026 hand-play session averaged about 37 frames per second over
147 seconds on the planet Fastoon, fights included. Scripted runs: not measured on that build. Minimum and recommended
hardware for playing are not measured; they will be listed here once a game is playable.

## Distribution

The Godot route has no release yet. It is planned as a build you make on your own PC from your own copy, with nothing
of the game shipped.

The earlier Windows builds: launcher releases are full releases and game releases are pre-releases on this
repository's [GitHub Releases](https://github.com/undecuple/qwarks-awakening/releases) page; since v0.2.0 they have a
launcher preview for Windows (since 0.3.0 in its own release, `launcher-v0.3.0`, beside notes-only releases per game),
and since 0.3.0 it builds a game from your own copy. The Windows 0.4.0 launcher build attempt exposed missing kit
files, which 0.4.1 restored. The launcher ships as a Windows installer or zip and as a Linux tarball or AppImage.
It builds the game on your machine from your own copy ([BUILDING.md](BUILDING.md)). Every existing release stays
downloadable, but launcher 0.4.3 was the last: there will be no more releases or fixes for these builds.
