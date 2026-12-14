#!/usr/bin/env python3
"""Per-game install guides: docs/games/<id>.md, one page per game of data/titles/catalog.json (the Collection's
three games on one page), made from the catalogue alone so a page never disagrees with what the launcher accepts.
Each page says which copies the launcher takes, which update, which program file each build is made from (the
Collection's three, not the disc's menu), what it refuses by name, how much space and time the build takes, and the
steps in the launcher. docs/games/README.md lists the pages.

Public wording rules (AGENTS.md): no decryption tools, keys, procedures or links to them; the one pointer is the
README's ("RPCS3 and its documentation are the place to start"). Numbers, names and title IDs only.

    python3 tools/release/game_guides.py            write docs/games/ (after a catalogue change)
    python3 tools/release/game_guides.py --check    exit 1 when docs/games/ differs from the catalogue (CI)
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import badges  # noqa: E402
import catalog  # noqa: E402  (the same version rule as the launcher's check)
import names  # noqa: E402

CATALOG = os.path.join(ROOT, "data", "titles", "catalog.json")
OUT = os.path.join(ROOT, "docs", "games")
MARK = "<!-- Made by tools/release/game_guides.py from data/titles/catalog.json; edit those, not this page. -->"
DOCS_HINT = "This project gives no decryption tools or instructions. [RPCS3](https://rpcs3.net) and its documentation are the place to start."
MEDIA = {"disc": "disc", "update": "update", "digital": "PSN game", "digital-patched": "PSN game with its update"}


def short(title):
    t = title.rsplit(" (", 1)[0] if title.endswith(")") else title
    return t


def ids_line(ids):
    """{'disc': {'US': [...]}, 'digital': {...}} -> 'BCUS98127 (US disc), NPUA80965 (US PSN)'."""
    out = []
    for media in ("disc", "digital"):
        for region, lst in sorted(((ids or {}).get(media) or {}).items()):
            out += [f"{t} ({region} {'disc' if media == 'disc' else 'PSN'})" for t in lst]
    return ", ".join(out) or "none"


def program_rows(entry):
    """Table rows for each known program: which copy, version, file it is made from, and what the launcher says."""
    rows = []
    need = (entry.get("update") or {}).get("version")
    for r in entry.get("eboots", []):
        media = MEDIA.get(r.get("media"), r.get("media") or "?")
        ver = f" {r['app_ver']}" if r.get("app_ver") else ""
        status = r.get("status")
        if status == "unsupported":
            says = "refused: \"Not supported yet\" (a different program)"
        elif need and (r.get("media") not in catalog.DIGITAL_MEDIA + ("update",)
                       or catalog._vkey(r.get("app_ver") or "") < catalog._vkey(need)):
            says = f"refused: \"Wrong version\" (needs update {need})"
        elif status == "tested":
            says = "accepted (tested)"
        else:
            says = "accepted (not tested yet)"
        rows.append(f"| {r.get('title_id', '?')} | {r.get('region') or '?'} | {media}{ver} | `{r.get('file') or 'EBOOT.BIN'}` | {says} |")
    return rows


def status_line(e):
    lab = badges.LABEL.get(e.get("playability"), e.get("playability") or "unknown")
    note = e.get("playability_note")
    when = e.get("playability_checked")
    return f"**{lab}**" + (f": {note}" if note else "") + (f" (checked {when})" if when else "")


def game_block(e, heading="##"):
    lines = []
    need = e.get("update") or {}
    lines.append(f"{heading} What you need")
    lines.append("")
    lines.append("| | |")
    lines.append("|---|---|")
    lines.append(f"| Your game | {ids_line(e.get('title_ids'))} |")
    if need.get("version"):
        upd_ids = ", ".join(need.get("title_ids") or []) or "your copy's title ID"
        lines.append(f"| Update | {need['version']}, installed (the folder `game/<title ID>`, for {upd_ids}); a .pkg file is "
                     "refused because its files are still encrypted |")
    else:
        lines.append("| Update | none |")
    prog = sorted({r.get("file") or "EBOOT.BIN" for r in e.get("eboots", [])}) or ["EBOOT.BIN"]
    src = "the update's " if need.get("version") else "your copy's "
    lines.append(f"| Program | The decrypted `EBOOT.elf` made from {src}{' or '.join(f'`{p}`' for p in prog)}. {DOCS_HINT} |")
    est = e.get("estimate") or {}
    if est.get("minutes") or est.get("disk_gb"):
        lines.append(f"| Build | About {est.get('minutes', '?')} minutes and {est.get('disk_gb', '?')} GB (one measured "
                     "build; fewer CPU cores take longer) |")
    else:
        lines.append("| Build | Not measured yet; plan for several GB and a few minutes on a recent CPU |")
    unt = ids_line(e.get("untested_title_ids"))
    if unt != "none":
        lines.append(f"| Recognised, not tested | {unt}: the launcher names these copies but offers no Build until "
                     "one has been built and run |")
    rec = {r.get("title_id") for r in e.get("eboots", [])}
    psn = [t for t in catalog._tested_ids(e) if t.startswith("NP") and t not in rec]   # catalog.digital_reason
    if psn:
        use = f"the disc with update {need['version']}" if need.get("version") else "the disc"
        lines.append(f"| PSN copies not supported yet | {', '.join(psn)}: no Build yet; use {use} for now |")
    lines.append("")
    rows = program_rows(e)
    if rows:
        lines.append(f"{heading}# Programs the launcher knows")
        lines.append("")
        lines.append("The launcher compares your `EBOOT.elf` with these by hash, so the file's name does not matter.")
        lines.append("")
        lines.append("| Title ID | Region | Made from | Source file | The launcher |")
        lines.append("|---|---|---|---|---|")
        lines += rows
        lines.append("")
    return lines


def page(entry, cat):
    t = entry["title"]
    kids = entry.get("children") or []
    L = [MARK, "", f"# Installing {t}", ""]
    L.append(f"Status in port {cat.get('port_version', '?')}: {status_line(entry)}. "
             "[What the states mean](../RELEASE-CRITERIA.md#playability-states).")
    L.append("")
    L.append(f"{names.PRODUCT} builds this game on your PC from your own copy; nothing of the game is downloaded. "
             "Install the launcher first ([Install](../../README.md#install), [Linux](../LINUX.md)).")
    L.append("")
    if kids:
        L.append(f"The Collection's disc holds {len(kids)} games, and each one is built as its own program: "
                 + ", ".join(short(k["title"]) for k in kids) + ". The disc's own `EBOOT.BIN` only starts the "
                 "Collection's menu, so a program made from it is refused. Each game needs the decrypted program made "
                 "from its own file on the disc (the table under each game).")
        L.append("")
        for k in kids:
            L.append(f"## {short(k['title'])}")
            L.append("")
            L.append(f"Status: {status_line(k)}.")
            L.append("")
            L += game_block(k, "###")
    else:
        L += game_block(entry)
    L.append("## Steps")
    L.append("")
    step = ["Start the launcher. On its first start it looks for your games in RPCS3's usual folders (reading only).",
            "Select the game and choose **Add game**. Give the folder that holds `PS3_GAME`, or the decrypted ISO "
            "(a PSN game: its installed folder, which holds `PARAM.SFO` and `USRDIR`)."]
    if any((x.get("update") or {}).get("version") for x in [entry] + kids):
        step.append("Give the installed update folder (`game/<title ID>`) when the launcher asks for it.")
    step.append("Choose the decrypted program on the **Files** page if the launcher did not find it"
                + (" (one per game; the launcher matches each to its game)." if kids else "."))
    step.append("Choose **Build**. When it ends the launcher says \"Finished: ... is built and ready to play.\"")
    step.append("Choose **Play**. To start it without opening the launcher next time: **Manage**, then **Add to Start "
                "menu** (Windows) or **Add to applications menu** (Linux).")
    L += [f"{i}. {s}" for i, s in enumerate(step, 1)]
    L.append("")
    L.append("## If the launcher warns about or refuses the program")
    L.append("")
    L.append("| It says | What it means |")
    L.append("|---|---|")
    L.append("| Encrypted | You chose the encrypted file itself; the port needs the decrypted program made from it. |")
    L.append("| Other game | The program belongs to another game of the series; choose the one for this game. |")
    if any((x.get("update") or {}).get("version") for x in [entry] + kids):
        L.append("| Wrong version | The program comes from the disc or an older update; make it from the update's file. |")
    L.append("| Other region | A warning: the program is another region's build of this game. It may work; if not, make the "
             "program from the same copy as your game files. |")
    L.append("| Not supported yet | A different program for another region or version, listed above as refused. |")
    L.append("| Unknown build, may still work | No record matches; it may build. If the build or game fails, make the "
             "program again from your own copy. |")
    L.append("")
    L.append("More: [Known issues](../KNOWN_ISSUES.md) · [If something goes wrong](../../README.md#if-something-goes-wrong)"
             " · [Report an issue](https://github.com/undecuple/qwarks-awakening/issues/new/choose)")
    L.append("")
    return "\n".join(L)


def index(cat):
    L = [MARK, "", "# Installing each game", "",
         "One page per game: which copies and update the launcher takes, which program each build is made from, and "
         "the steps.", "", "| Game | Status | Update |", "|---|---|---|"]
    for e in sorted(cat["games"], key=lambda g: g.get("order", 99)):
        upd = (e.get("update") or {}).get("version") or "none"
        lab = badges.LABEL.get(e.get("playability"), e.get("playability") or "?")
        L.append(f"| [{e['title']}]({e['id']}.md) | {lab} | {upd} |")
    L.append("")
    return "\n".join(L)


def render(cat):
    out = {"README.md": index(cat)}
    for e in cat["games"]:
        out[f"{e['id']}.md"] = page(e, cat)
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true", help="fail when docs/games/ differs from the catalogue")
    ap.add_argument("--catalog", default=CATALOG)
    ap.add_argument("--out", default=OUT)
    a = ap.parse_args(argv)
    with open(a.catalog, encoding="utf-8") as f:
        cat = json.load(f)
    want = render(cat)
    have = {n for n in os.listdir(a.out) if n.endswith(".md")} if os.path.isdir(a.out) else set()
    if a.check:
        bad = sorted(n for n in want if not os.path.isfile(os.path.join(a.out, n))
                     or open(os.path.join(a.out, n), encoding="utf-8").read() != want[n])
        extra = sorted(have - set(want))
        for n in bad:
            print(f"stale: docs/games/{n} (run tools/release/game_guides.py)")
        for n in extra:
            print(f"not from the catalogue: docs/games/{n}")
        return 1 if bad or extra else 0
    os.makedirs(a.out, exist_ok=True)
    for n, text in want.items():
        with open(os.path.join(a.out, n), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    for n in sorted(have - set(want)):
        os.remove(os.path.join(a.out, n))
    print(f"wrote {len(want)} pages to {os.path.relpath(a.out, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
