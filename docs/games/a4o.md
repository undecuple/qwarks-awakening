<!-- Made by tools/release/game_guides.py from data/titles/catalog.json; edit those, not this page. -->

# Installing Ratchet & Clank: All 4 One

Status in port 0.4.2: **boots**: reaches its first level in colour; the characters fall through the floor (hand play) (checked 2026-11-14). [What the states mean](../RELEASE-CRITERIA.md#playability-states).

Qwark's Awakening builds this game on your PC from your own copy; nothing of the game is downloaded. Install the launcher first ([Install](../../README.md#install), [Linux](../LINUX.md)).

## What you need

| | |
|---|---|
| Your game | BCAS20200 (AS disc), BCES01141 (EU disc), BCES01142 (EU disc), BCJS30081 (JP disc), BCUS98175 (US disc), NPEA00356 (EU PSN), NPUA80695 (US PSN) |
| Update | 01.03, installed (the folder `game/<title ID>`, for BCUS98175, BCES01141, BCES01142, BCAS20200, BCJS30081, NPUA80695, NPEA00356); a .pkg file is refused because its files are still encrypted |
| Program | The decrypted `EBOOT.elf` made from the update's `EBOOT.BIN`. This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start. |
| Build | Not measured yet; plan for several GB and a few minutes on a recent CPU |
| PSN copies not supported yet | NPUA80695, NPEA00356: no Build yet; use the disc with update 01.03 for now |

### Programs the launcher knows

The launcher compares your `EBOOT.elf` with these by hash, so the file's name does not matter.

| Title ID | Region | Made from | Source file | The launcher |
|---|---|---|---|---|
| BCUS98175 | US | update 01.03 | `EBOOT.BIN` | accepted (tested) |
| BCES01141 | EU | update 01.03 | `EBOOT.BIN` | accepted (tested) |
| BCES01142 | EU | update 01.03 | `EBOOT.BIN` | accepted (tested) |
| BCJS30081 | JP | update 01.03 | `EBOOT.BIN` | accepted (tested) |
| BCAS20200 | AS | update 01.03 | `EBOOT.BIN` | accepted (tested) |

## Steps

1. Start the launcher. On its first start it looks for your games in RPCS3's usual folders (reading only).
2. Select the game and choose **Add game**. Give the folder that holds `PS3_GAME`, or the decrypted ISO (a PSN game: its installed folder, which holds `PARAM.SFO` and `USRDIR`).
3. Give the installed update folder (`game/<title ID>`) when the launcher asks for it.
4. Choose the decrypted program on the **Files** page if the launcher did not find it.
5. Choose **Build**. When it ends the launcher says "Finished: ... is built and ready to play."
6. Choose **Play**. To start it without opening the launcher next time: **Manage**, then **Add to Start menu** (Windows) or **Add to applications menu** (Linux).

## If the launcher warns about or refuses the program

| It says | What it means |
|---|---|
| Encrypted | You chose the encrypted file itself; the port needs the decrypted program made from it. |
| Other game | The program belongs to another game of the series; choose the one for this game. |
| Wrong version | The program comes from the disc or an older update; make it from the update's file. |
| Other region | A warning: the program is another region's build of this game. It may work; if not, make the program from the same copy as your game files. |
| Not supported yet | A different program for another region or version, listed above as refused. |
| Unknown build, may still work | No record matches; it may build. If the build or game fails, make the program again from your own copy. |

More: [Known issues](../KNOWN_ISSUES.md) · [If something goes wrong](../../README.md#if-something-goes-wrong) · [Report an issue](https://github.com/undecuple/qwarks-awakening/issues/new/choose)
