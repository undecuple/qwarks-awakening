# Building the port

The port's program is generated from **your own copy** of the game. The game's code is lifted to C from your
decrypted EBOOT and compiled on your machine. Nothing of the game is in this repository, and nothing is downloaded.
The steps below are written for *Ratchet & Clank Future: Tools of Destruction* as a worked example. How far each other
game gets is in the README's status table.

Status: early work. The game starts and can be played by hand from its first level, with known bugs. It has not
been played through and is not playable yet. The project tested the Windows program under Proton on Linux. A contributor reported a native Windows source build and *Tools of Destruction* boot ([README status](../README.md#status)).

| Way to build | Who it is for | State |
|---|---|---|
| The launcher (installer or zip from the releases) | Players | Builds a game from your own copy since v0.3.0. Checked on Linux. A Windows 11 launcher build attempt found missing kit files in 0.4.0, which 0.4.1 restored. A successful Windows launcher build of a game remains unverified. |
| From source on native Windows, below | Developers | PowerShell entry point, pinned native tools; no WSL, Bash or Nix. A contributor reports that this path builds and boots the game natively on Windows (their own hardware); the project has not run it on Windows itself. |
| From source with [Nix](https://nixos.org/), below | Developers | The project used this route to build Windows game programs for Proton testing |

The releases carry no game program.

## What you need

You need two things from your own copy of the game.

| Item | Notes |
|---|---|
| Ratchet & Clank Future: Tools of Destruction, US disc **BCUS98127**, as a decrypted folder | The folder that holds `PS3_GAME/`. Other regions are untested. |
| The **decrypted EBOOT** | `EBOOT.elf`, made from your own copy of the game. This project provides no decryption tools or instructions; [RPCS3](https://rpcs3.net) and its documentation are the place to start for dumping questions. |

| To build on Windows | To build on Linux | To run |
|---|---|---|
| Windows 10 or 11 x64, PowerShell, Git for Windows, Python 3.10 or newer, 16 GB of memory or more, plenty of free disk | Linux with Nix (flakes enabled), 16 GB of memory or more, plenty of free disk | A GPU with Direct3D 12 support |

## Toolchain

On Windows, `tools\build-windows.ps1` downloads the pinned native llvm-mingw, CMake, Ninja and SDL3 archives listed
in `tools\release\toolchain.json`, verifies their SHA-256 hashes and keeps them under `work\`. Git and Python are the
only tools installed separately.

On Linux, everything comes from the Nix flake; nothing needs to be installed system-wide.

```sh
nix develop .#re     # analysis and lifting: Python with capstone and pyelftools, bubblewrap
nix develop .#win    # Windows x64 cross build: MinGW-w64, CMake, Ninja, SDL3 for Windows
nix develop          # everything, plus Xvfb and steam-run for test runs under Proton
```

`tools/sandbox.sh [--gpu] -- CMD` runs a command with the game and the repository read-only, only `work/` and
`build/` writable, and no network. Use it for the Linux game-data steps below. The Proton test wrapper handles
its own sandbox.

## Building on native Windows

The native path uses Windows PowerShell, Python and Windows executables throughout. It does not use WSL, Bash, Nix
or a Unix-hosted cross compiler.

```powershell
git clone --recursive https://github.com/undecuple/qwarks-awakening
Set-Location qwarks-awakening
.\tools\build-windows.ps1 -Game tods -Eboot 'D:\Games\ToD\EBOOT.elf' -Disc 'D:\Games\ToD'
```

`-Disc` accepts the decrypted game folder or decrypted ISO and is optional for the build, but the game files are
needed to play. The script initializes the pinned ps3recomp submodule when needed, prepares its patched copy without
changing the submodule, fetches the pinned native toolchain, lifts the PPU and SPU programs, builds the game and
stages it under `games\tods\`. Generated files stay under ignored `work\`, `build\` and `games\` paths.

The default build is `RelWithDebInfo`, matching development and test builds. Pass `-Configuration Release` for the
player build flags, `-Jobs N` to override the memory-based job count, or `-Build` and `-Stage` to choose generated
output folders. After one successful toolchain download, `-SkipToolchainDownload` keeps the existing pinned tools.

CI prepares the complete patched toolkit on a Windows runner with a CRLF checkout and parses the PowerShell entry
point. A complete game build cannot run in public CI because it requires the player's game.

## Building with Nix

**Status on Linux (2026-11-03, ps3recomp v0.18.0).** Steps 1 to 3b were run on NixOS in a fresh clone. They gave the
same lifted code as the developer's checkout. That checkout's build (steps 4 and 5) was run under Proton (step 6).

```sh
git clone --recursive https://github.com/undecuple/qwarks-awakening
cd qwarks-awakening
git submodule update --init                          # third_party/ps3recomp, pinned

# 1. Put your decrypted EBOOT in place (it stays outside git)
mkdir -p work/bin/tods && cp /path/to/decrypted/EBOOT.elf work/bin/tods/EBOOT.elf

# 2. Patched recompiler: a fresh copy of the pinned ps3recomp with port/patches/*.patch applied
nix develop .#re --command tools/sandbox.sh -- tools/ps3recomp-patched.sh

# 3. Lift the PPU code to C (work/recomp/tods)
nix develop .#re --command tools/sandbox.sh -- tools/lift.sh tods

# 3b. Lift the SPU programs (job modules, EDGE inflate ELF, policy module, raw SPU programs) to work/spu/tods/lift
nix develop .#re --command tools/sandbox.sh -- tools/spu/lift_spu.sh tods

# 4. Configure and build tods.exe (with the SPU programs from step 3b) (build-rc.sh caps the compiler jobs by free memory)
nix develop .#win --command tools/sandbox.sh -- tools/build-rc.sh build/rc-tods-win

# 5. The result is staged with SDL3.dll in work/stage/tods

# 6. Run it under Proton (hidden Xvfb display, audio drivers off; output in work/proton/NAME/)
nix develop --command tools/proton-test.sh --seconds 60 --name boot work/stage/tods/tods.exe /path/to/PS3_GAME/USRDIR/EBOOT.elf
```

Pass the decrypted EBOOT path to the program. By default it derives the game root from
`<root>/PS3_GAME/USRDIR/EBOOT.elf` (or `<root>/USRDIR/EBOOT.elf`; from any other folder it uses that folder and logs a
warning). The launcher can set `PS3_VFS_ROOT` to supply a different game root.

The lift and the build are the slow parts. Each lifted source chunk can take 1 to 2 GB of memory to compile.
`build-rc.sh` picks the number of compiler jobs from the free memory (override with `RC_BUILD_JOBS_MAX`). On the
developer machine the lift takes about half a minute and a warm build about twelve minutes. Without a shared
build-slot helper, `lift.sh` prints a warning about it. That warning is harmless on a machine that runs nothing else.

`tools/proton-test.sh` uses GE-Proton from Steam's `compatibilitytools.d` by default (`--proton DIR` picks another).
The program's output is in `work/proton/NAME/app/app_stdout.txt` and a screenshot in `work/shots/NAME.png`.

## Building on macOS

**Status: not run.** Nobody has built or run the port on a Mac. The macOS Nix shells of this flake have not been
tested. Reports are welcome (open an issue).

- What you would need: a Mac with Apple silicon, 16 GB of memory or more, and Nix with flakes enabled
  (`experimental-features = nix-command flakes` in `~/.config/nix/nix.conf`).
- Steps: the same as [Building with Nix](#building-with-nix), steps 1 to 5. `tools/sandbox.sh` relies on bubblewrap,
  which is Linux-only. On
  macOS, run the commands without it (untested).
- Running: `tods.exe` is a Windows program, and Proton does not run on macOS. The untested option is to copy
  `work/stage/tods/` to a Windows PC and run it there.
