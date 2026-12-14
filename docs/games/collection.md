<!-- Made by tools/release/game_guides.py from data/titles/catalog.json; edit those, not this page. -->

# Installing Ratchet & Clank Collection

Status in port 0.4.2: **in game**: each of its games reaches its first level with scripted input (checked 2026-11-10). [What the states mean](../RELEASE-CRITERIA.md#playability-states).

Qwark's Awakening builds this game on your PC from your own copy; nothing of the game is downloaded. Install the launcher first ([Install](../../README.md#install), [Linux](../LINUX.md)).

The Collection's disc holds 3 games, and each one is built as its own program: Ratchet & Clank 1, Ratchet & Clank 2, Ratchet & Clank 3. The disc's own `EBOOT.BIN` only starts the Collection's menu, so a program made from it is refused. Each game needs the decrypted program made from its own file on the disc (the table under each game).

## Ratchet & Clank 1

Status: **in game**: reaches its first level with scripted input (checked 2026-11-10).

### What you need

| | |
|---|---|
| Your game | BCUS98282 (US disc), NPEA00385 (EU PSN), NPUA80643 (US PSN) |
| Update | none |
| Program | The decrypted `EBOOT.elf` made from your copy's `RC1.ppu.self`. This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start. |
| Build | Not measured yet; plan for several GB and a few minutes on a recent CPU |
| Recognised, not tested | BCES01503 (EU disc): the launcher names these copies but offers no Build until one has been built and run |
| PSN copies not supported yet | NPUA80643, NPEA00385: no Build yet; use the disc for now |

#### Programs the launcher knows

The launcher compares your `EBOOT.elf` with these by hash, so the file's name does not matter.

| Title ID | Region | Made from | Source file | The launcher |
|---|---|---|---|---|
| BCUS98282 | US | disc 01.00 | `RC1.ppu.self` | accepted (not tested yet) |

## Ratchet & Clank 2

Status: **in game**: reaches its first level with scripted input (checked 2026-11-10).

### What you need

| | |
|---|---|
| Your game | BCUS98282 (US disc), NPEA00386 (EU PSN) |
| Update | none |
| Program | The decrypted `EBOOT.elf` made from your copy's `RC2.ppu.self`. This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start. |
| Build | Not measured yet; plan for several GB and a few minutes on a recent CPU |
| Recognised, not tested | BCES01503 (EU disc), NPUA80644 (US PSN): the launcher names these copies but offers no Build until one has been built and run |
| PSN copies not supported yet | NPEA00386: no Build yet; use the disc for now |

#### Programs the launcher knows

The launcher compares your `EBOOT.elf` with these by hash, so the file's name does not matter.

| Title ID | Region | Made from | Source file | The launcher |
|---|---|---|---|---|
| BCUS98282 | US | disc 01.00 | `RC2.ppu.self` | accepted (not tested yet) |

## Ratchet & Clank 3

Status: **in game**: reaches its first level with scripted input (checked 2026-11-10).

### What you need

| | |
|---|---|
| Your game | BCUS98282 (US disc), NPEA00387 (EU PSN) |
| Update | none |
| Program | The decrypted `EBOOT.elf` made from your copy's `RC3.ppu.self`. This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start. |
| Build | Not measured yet; plan for several GB and a few minutes on a recent CPU |
| Recognised, not tested | BCES01503 (EU disc), NPUA80645 (US PSN): the launcher names these copies but offers no Build until one has been built and run |
| PSN copies not supported yet | NPEA00387: no Build yet; use the disc for now |

#### Programs the launcher knows

The launcher compares your `EBOOT.elf` with these by hash, so the file's name does not matter.

| Title ID | Region | Made from | Source file | The launcher |
|---|---|---|---|---|
| BCUS98282 | US | disc 01.00 | `RC3.ppu.self` | accepted (not tested yet) |

## Steps

1. Start the launcher. On its first start it looks for your games in RPCS3's usual folders (reading only).
2. Select the game and choose **Add game**. Give the folder that holds `PS3_GAME`, or the decrypted ISO (a PSN game: its installed folder, which holds `PARAM.SFO` and `USRDIR`).
3. Choose the decrypted program on the **Files** page if the launcher did not find it (one per game; the launcher matches each to its game).
4. Choose **Build**. When it ends the launcher says "Finished: ... is built and ready to play."
5. Choose **Play**. To start it without opening the launcher next time: **Manage**, then **Add to Start menu** (Windows) or **Add to applications menu** (Linux).

## If the launcher warns about or refuses the program

| It says | What it means |
|---|---|
| Encrypted | You chose the encrypted file itself; the port needs the decrypted program made from it. |
| Other game | The program belongs to another game of the series; choose the one for this game. |
| Other region | A warning: the program is another region's build of this game. It may work; if not, make the program from the same copy as your game files. |
| Not supported yet | A different program for another region or version, listed above as refused. |
| Unknown build, may still work | No record matches; it may build. If the build or game fails, make the program again from your own copy. |

More: [Known issues](../KNOWN_ISSUES.md) · [If something goes wrong](../../README.md#if-something-goes-wrong) · [Report an issue](https://github.com/undecuple/qwarks-awakening/issues/new/choose)
