# Requirements

What you need to build and run the port of *Ratchet & Clank Future: Tools of Destruction*. Kept current as the port
changes. The game starts and can be played by hand from its first level, with known bugs; it has not been played
through and is not playable yet. The project tested the Windows program under Proton on Linux. A contributor reported a native Windows
source build and *Tools of Destruction* boot ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)). Nothing below is a promise of a playable game.

## What you need from your own copy of the game

| Item | Required | Details |
|---|---|---|
| **Ratchet & Clank Future: Tools of Destruction disc, US release** | yes | Title ID **BCUS98127** (disc version, no update), as a decrypted folder that holds `PS3_GAME/`. Other regions and IDs are untested. You make your own dump; the port ships none of the game. |
| **Decrypted executable** | yes | The game's `EBOOT.BIN` is encrypted; the port needs `EBOOT.elf`, its decrypted form, made from your own copy. This project gives no decryption tools or instructions; [RPCS3](https://rpcs3.net) and its documentation are the place to start for dumping questions. |
| **PS3 system firmware** | no | Not needed; the PS3 system libraries are reimplemented by the runtime. |
| **PlayStation Network account** | no | Online play is not supported yet; see [ONLINE.md](ONLINE.md). |

## Hardware

| | Needed | Basis |
|---|---|---|
| **OS** | Windows 10/11 x64 or Linux x86-64 | Build with the launcher on either OS or follow [BUILDING.md](BUILDING.md) for source builds. The Linux release runs the Windows program through Proton. macOS is untested |
| **GPU** | Direct3D 12 support | Project tests under Proton include the NVIDIA GeForce RTX 4060. A contributor reported a native Windows ToD boot on a GeForce RTX 5070 ([README status](https://github.com/undecuple/qwarks-awakening/blob/main/README.md#status)). Minimum GPU requirements are unmeasured |
| **Input** | A gamepad or keyboard | Tested with a DualShock 4, read through SDL3. Keyboard: default keys for every pad button, played by hand on *Tools of Destruction* (2026-11-03). Mouse look: opt-in, checked only in scripted runs |
| **RAM** | 16 GB or more to build | Each lifted source chunk can take 1 to 2 GB to compile; the build script picks the number of parallel jobs from free memory. Memory needed to play: not measured |
| **Disk** | The game dump plus several GB for the lifted sources and build | One Linux launcher build used about 0.7 GB ([Linux builds](https://github.com/undecuple/qwarks-awakening/blob/main/docs/LINUX.md#building-games-on-linux)) |
| **CPU** | x86-64 with SSE4.1 for every game | If SSE4.1 is missing, the Windows program shows a processor warning and exits with code 3 before opening the game log. |

**Frame rate.** One October 2026 hand-play session averaged about 37 frames per second over 147 seconds
on the planet Fastoon, fights included. Scripted runs: not measured on that build. Minimum and recommended hardware for
playing are not measured; they will be listed here once the game is playable.

## Distribution

Launcher releases are full releases and game releases are pre-releases on this repository's
[GitHub Releases](https://github.com/undecuple/qwarks-awakening/releases) page; since v0.2.0 they have a launcher
preview for Windows (since 0.3.0 in its own release, `launcher-v0.3.0`, beside notes-only releases per game), and since
0.3.0 it builds a game from your own copy. The Windows 0.4.0 launcher build attempt exposed missing kit files,
which 0.4.1 restored. The launcher ships as a Windows installer or zip and as a Linux tarball or AppImage.
It builds the game on your machine from your own copy ([BUILDING.md](BUILDING.md)).
