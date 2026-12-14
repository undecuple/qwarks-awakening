#!/usr/bin/env python3
"""Host test of tools/release/game_guides.py (the per-game install pages in docs/games/). No game data, no network.

  - docs/games/ is what the catalogue makes (game_guides.py --check), one page per game plus the index;
  - every page names each title ID the launcher recognises for its game, the update version when one is needed, and
    the program file of each build (the Collection: RC1/RC2/RC3.ppu.self, one section per game);
  - "accepted" and "refused" in the program tables agree with catalog.check_eboot's rules (an unsupported record is
    refused "Not supported yet"; a disc record of a game that needs an update is refused "Wrong version");
  - public wording (AGENTS.md): the one decryption sentence is the README's, and no page names a decryption tool,
    key, firmware file or download site;
  - every relative link on a page points at a file or heading that exists;
  - --check fails on a stale page and on a page the catalogue does not make (temp copy).

    python3 tools/release/test_game_guides.py
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import game_guides  # noqa: E402
import catalog  # noqa: E402

FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        FAILS.append(what)
    return cond


def anchor(heading):
    """GitHub's heading anchor: lower case, punctuation dropped, spaces to hyphens."""
    return re.sub(r"[^\w\- ]", "", heading.strip().lower()).replace(" ", "-")


def anchors(path):
    with open(path, encoding="utf-8") as f:
        return {anchor(m.group(1)) for m in re.finditer(r"^#+ (.+)$", f.read(), re.M)}


def main():
    with open(game_guides.CATALOG, encoding="utf-8") as f:
        cat = json.load(f)
    pages = game_guides.render(cat)

    r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "game_guides.py"), "--check"],
                       capture_output=True, text=True)
    check(r.returncode == 0, "docs/games/ matches the catalogue (game_guides.py --check)" + (": " + r.stdout.strip() if r.returncode else ""))
    check(set(pages) == {"README.md"} | {g["id"] + ".md" for g in cat["games"]}, "one page per game plus README.md")

    for g in cat["games"]:
        text = pages[g["id"] + ".md"]
        parts = g.get("children") or [g]
        for p in parts:
            missing = [t for t in catalog._flat_ids(p) if t not in text]
            check(not missing, f"{g['id']}/{p['id']}: names every recognised title ID" + (f" (missing {missing})" if missing else ""))
            need = (p.get("update") or {}).get("version")
            if need:
                check(f"| Update | {need}, installed" in text, f"{p['id']}: names update {need}")
            for e in p.get("eboots", []):
                f_ = e.get("file") or "EBOOT.BIN"
                made = game_guides.MEDIA.get(e.get("media"), e.get("media")) + (f" {e['app_ver']}" if e.get("app_ver") else "")
                row = next((ln for ln in text.splitlines()
                            if ln.startswith(f"| {e.get('title_id')} |") and f"| {made} | `{f_}` |" in ln), None)
                if not check(row is not None, f"{p['id']}: a row for {e.get('title_id')} {e.get('media')} {e.get('app_ver')}"):
                    continue
                if e.get("status") == "unsupported":
                    want = "Not supported yet"
                elif need and (e.get("media") not in catalog.DIGITAL_MEDIA + ("update",)
                               or catalog._vkey(e.get("app_ver") or "") < catalog._vkey(need)):
                    want = "Wrong version"
                else:
                    want = "accepted"
                check(want in row, f"{p['id']}: {e.get('title_id')} {e.get('media')} {e.get('app_ver') or ''} reads '{want}'")
        if g.get("children"):
            for k in g["children"]:
                check(f"## {game_guides.short(k['title'])}" in text, f"{g['id']}: a section for {k['id']}")
            for f_ in ("RC1.ppu.self", "RC2.ppu.self", "RC3.ppu.self"):
                check(f"`{f_}`" in text, f"collection: names {f_}")

    banned = re.compile(r"\b(decrypt(?:or|ion tool)|ps3dec|rap file|\.rap\b|klic|idps|act\.dat|PS3UPDAT|firmware|"
                        r"\.pup\b|nopaystation|dev_klic|riff key|disc key|\.dkey)", re.I)
    for name, text in pages.items():
        hits = sorted({m.group(0) for m in banned.finditer(text.replace(game_guides.DOCS_HINT, ""))})
        check(not hits, f"{name}: no decryption tool, key, firmware or download-site wording" + (f" ({hits})" if hits else ""))
        hint = text.count("decryption")
        check(name == "README.md" or text.count(game_guides.DOCS_HINT) == hint, f"{name}: 'decryption' only in the README's sentence")
        for link in re.findall(r"\]\(([^)#]+\.md)(?:#([^)]+))?\)", text):
            target = os.path.normpath(os.path.join(ROOT, "docs", "games", link[0]))
            ok = os.path.isfile(target) or (os.path.basename(target) in pages and os.path.dirname(target).endswith(os.path.join("docs", "games")))
            if ok and link[1]:
                ok = link[1] in anchors(target)
            check(ok, f"{name}: link {link[0]}{'#' + link[1] if link[1] else ''} resolves")

    with open(os.path.join(ROOT, "docs", "games", "README.md"), encoding="utf-8") as f:
        idx = f.read()
    for g in cat["games"]:
        check(f"]({g['id']}.md)" in idx, f"index links {g['id']}.md")

    tmp = tempfile.mkdtemp()
    try:
        out = os.path.join(tmp, "games")
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "game_guides.py"), "--out", out],
                           capture_output=True, text=True)
        check(r.returncode == 0 and len(os.listdir(out)) == len(pages), "writes every page into a fresh folder")
        with open(os.path.join(out, "tods.md"), "a", encoding="utf-8") as f:
            f.write("edited by hand\n")
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "game_guides.py"), "--check", "--out", out],
                           capture_output=True, text=True)
        check(r.returncode == 1 and "stale: docs/games/tods.md" in r.stdout, "--check fails on a hand-edited page")
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "game_guides.py"), "--out", out], capture_output=True)
        open(os.path.join(out, "extra.md"), "w").close()
        r = subprocess.run([sys.executable, "-I", os.path.join(HERE, "game_guides.py"), "--check", "--out", out],
                           capture_output=True, text=True)
        check(r.returncode == 1 and "extra.md" in r.stdout, "--check fails on a page the catalogue does not make")
    finally:
        shutil.rmtree(tmp)

    print(f"test_game_guides: {'FAIL (' + str(len(FAILS)) + ')' if FAILS else 'PASS'}")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
