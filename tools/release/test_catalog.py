#!/usr/bin/env python3
"""Host test for catalog.py with SYNTHETIC fixtures written into a temp dir (no game data is read), including the
shared / per-game display and control settings files (get-settings, set-setting).

    python3 -I tools/release/test_catalog.py
"""
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from unittest.mock import MagicMock, patch

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import catalog  # noqa: E402

FAILS = []
N = 0


def check(cond, what):
    global N
    N += 1
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        FAILS.append(what)


# ------------------------------------------------------------------------------------------ fixture builders
def sfo(**kv):
    keys, data, ents = b"", b"", []
    for k, v in kv.items():
        ko, do = len(keys), len(data)
        keys += k.encode() + b"\0"
        if isinstance(v, int):
            raw, fmt, ln, mx = struct.pack("<I", v), 0x0404, 4, 4
        else:
            raw = v.encode() + b"\0"
            fmt, ln, mx = 0x0204, len(raw), (len(raw) + 3) // 4 * 4
            raw = raw.ljust(mx, b"\0")
        ents.append(struct.pack("<HHIII", ko, fmt, ln, mx, do))
        data += raw
    kt = 20 + 16 * len(ents)
    dt = kt + (len(keys) + 3) // 4 * 4
    return (b"\0PSF" + struct.pack("<IIII", 0x101, kt, dt, len(ents)) + b"".join(ents)
            + keys.ljust(dt - kt, b"\0") + data)


def wr(path, data=b""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def disc(root, name, tid, ver="01.00", art=True, complete=True):
    d = os.path.join(root, name)
    if complete:                # a real disc folder: PS3_GAME/USRDIR/EBOOT.BIN (a PARAM.SFO alone is incomplete)
        wr(os.path.join(d, "PS3_GAME", "USRDIR", "EBOOT.BIN"), b"SCE")
    wr(os.path.join(d, "PS3_GAME", "PARAM.SFO"), sfo(TITLE_ID=tid, APP_VER=ver, VERSION="01.00", CATEGORY="DG", TITLE="x"))
    if art:
        wr(os.path.join(d, "PS3_GAME", "ICON0.PNG"), b"p")
        wr(os.path.join(d, "PS3_GAME", "PIC1.PNG"), b"p")
    return d


def psn(root, name, tid, ver="01.00", complete=True):
    d = os.path.join(root, name)
    if complete:
        wr(os.path.join(d, "USRDIR", "EBOOT.BIN"), b"SCE")
    wr(os.path.join(d, "PARAM.SFO"), sfo(TITLE_ID=tid, APP_VER=ver, VERSION="01.00", CATEGORY="HG", TITLE="x"))
    return d


def upd_folder(root, name, tid, ver="01.00", complete=True):
    """An installed title update the way RPCS3 keeps it: <...>/game/<TITLE_ID> (the only layout the port layers)."""
    d = os.path.join(root, name, "game", tid)
    wr(os.path.join(d, "PARAM.SFO"), sfo(TITLE_ID=tid, APP_VER=ver, VERSION=ver, CATEGORY="GD", TITLE="x"))
    if complete:
        wr(os.path.join(d, "USRDIR", "EBOOT.BIN"), b"SCE")
    return d


def elf(path, machine=21, magic=b"\x7fELF"):
    h = magic + bytes([2, 2, 1, 0]) + b"\0" * 8 + struct.pack(">HH", 2, machine)
    wr(path, h + b"\0" * 64)
    return path


def pkg(path, cid, ctype=4):
    h = bytearray(0x80)
    h[:4] = b"\x7fPKG"
    struct.pack_into(">II", h, 8, 0x80, 1)
    h[0x30:0x30 + len(cid)] = cid.encode()
    meta = struct.pack(">II", 2, 4) + struct.pack(">I", ctype)
    wr(path, bytes(h) + meta)
    return path


def dirrec(lba, size, name, isdir, more=False):
    nl = len(name)
    ln = 33 + nl + (1 if nl % 2 == 0 else 0)
    r = bytearray(ln)
    r[0] = ln
    struct.pack_into("<I", r, 2, lba)
    struct.pack_into(">I", r, 6, lba)
    struct.pack_into("<I", r, 10, size)
    struct.pack_into(">I", r, 14, size)
    r[25] = (2 if isdir else 0) | (0x80 if more else 0)
    r[32] = nl
    r[33:33 + nl] = name
    return bytes(r)


def build_iso(path, prim, jol, files, encrypted_table=False, encrypted_from=None):
    """prim/jol: {name: ('f', key) | ('d', subtree)}; files: {key: [chunk, ...]} (several chunks = multi-extent)."""
    nxt = [19]
    dirs = {}

    def alloc(tree, tag):
        dirs[tag] = nxt[0]
        nxt[0] += 1
        for n, (k, v) in tree.items():
            if k == "d":
                alloc(v, tag + "/" + n)
    alloc(prim, "P")
    alloc(jol, "J")
    ext = {}
    for key, chunks in files.items():
        ext[key] = []
        for c in chunks:
            ext[key].append((nxt[0], len(c)))
            nxt[0] += (len(c) + SECT - 1) // SECT
    img = bytearray(nxt[0] * SECT)

    def put(lba, data):
        img[lba * SECT:lba * SECT + len(data)] = data

    for key, chunks in files.items():
        for (lba, _), c in zip(ext[key], chunks):
            put(lba, c)

    def render(tree, tag, parent_tag, joliet):
        enc = (lambda s: s.encode("utf-16-be")) if joliet else (lambda s: s.encode("latin-1"))
        me = dirs[tag]
        pr = dirs[parent_tag]
        recs = dirrec(me, SECT, b"\0", True) + dirrec(pr, SECT, b"\1", True)
        for n, (k, v) in tree.items():
            nm = enc(n if joliet else (n if k == "d" else n + ";1"))
            if k == "d":
                recs += dirrec(dirs[tag + "/" + n], SECT, nm, True)
                render(v, tag + "/" + n, tag, joliet)
            else:
                es = ext[v]
                for i, (lba, size) in enumerate(es):
                    recs += dirrec(lba, size, nm, False, more=i < len(es) - 1)
        put(me, recs)
    render(prim, "P", "P", False)
    render(jol, "J", "J", True)

    def vd(kind, tag, esc):
        d = bytearray(SECT)
        d[0] = kind
        d[1:6] = b"CD001"
        d[6] = 1
        if esc:
            d[88:91] = esc
        struct.pack_into("<H", d, 128, SECT)
        d[156:190] = dirrec(dirs[tag], SECT, b"\0", True)
        return bytes(d)
    put(16, vd(1, "P", None))
    put(17, vd(2, "J", b"%/E"))
    t = bytearray(SECT)
    t[0] = 255
    t[1:6] = b"CD001"
    put(18, bytes(t))
    if encrypted_table:
        clear_end = ext[encrypted_from][0][0] - 1 if encrypted_from else 40
        put(0, struct.pack(">II", 1, 0) + struct.pack(">II", 0, clear_end))
    wr(path, bytes(img))


SECT = catalog.SECTOR


def iso_with_sfo(path, tid, ver="01.00", multi=False, encrypted=False, decrypted_payload=False):
    good = sfo(TITLE_ID=tid, APP_VER=ver, VERSION="01.00", CATEGORY="DG", TITLE="x")
    bad = sfo(TITLE_ID="WRONG00000", APP_VER="09.99", VERSION="09.99", CATEGORY="DG", TITLE="x")
    chunks = [good[:30], good[30:]] if multi else [good]
    # primary names are 8.3 and point at a DIFFERENT sfo; Joliet names are the real tree
    prim = {"PS3_GA00": ("d", {"PARAM.SFO": ("f", "bad")})}
    game = {"PARAM.SFO": ("f", "good")}
    files = {"bad": [bad], "good": chunks}
    encrypted_from = None
    if decrypted_payload:
        game["USRDIR"] = ("d", {"EBOOT.BIN": ("f", "eboot")})
        files["eboot"] = [b"SCE\0" + b"\0" * 12]
        encrypted_from = "eboot"
    jol = {"PS3_GAME": ("d", game)}
    build_iso(path, prim, jol, files, encrypted_table=encrypted, encrypted_from=encrypted_from)


def by_id(games, i):
    return next(g for g in games if g["id"] == i)


# ------------------------------------------------------------------------------------------------- tests
def main():
    tmp = tempfile.mkdtemp(prefix="rc_catalog_test_")
    try:
        run(tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"\n{N - len(FAILS)}/{N} checks passed")
    return 1 if FAILS else 0


def run(tmp):
    cat = catalog.load()
    g = cat["games"]
    check([x["id"] for x in g] == ["tods", "qfb", "acit", "a4o", "ffa", "nexus", "collection", "dlhd"], "catalogue: 8 entries in series order")
    check([c["id"] for c in by_id(g, "collection")["children"]] == ["rc1", "rc2", "rc3"], "catalogue: Collection children rc1..rc3")
    check([x["id"] for x in g if x["supported"]] == ["tods", "acit"], "catalogue: only tods and acit supported")
    check(by_id(g, "acit")["update"]["version"] == "01.20" and by_id(g, "tods")["update"] is None, "catalogue: update versions")
    check(all(set(x["igdb"]) == {"game", "cover", "artwork"} for x in g + by_id(g, "collection")["children"])
          and by_id(g, "tods")["igdb"] == {"game": 1792, "cover": "co8542", "artwork": None}, "catalogue: igdb field")
    readme = os.path.join(HERE, "..", "..", "public", "README.md")
    if os.path.isfile(readme):
        t = open(readme, encoding="utf-8").read()
        check(all("| " + x["readme_state"] + " |" in t for x in g), "catalogue: readme_state matches public/README.md rows")
    ids = [i for x in g for m in x["title_ids"].values() for v in m.values() for i in v]
    check("BCET70051" not in ids and "NPUA70224" not in ids, "catalogue: A4O beta id and unmatched package are not entries")

    # PARAM.SFO
    s = catalog.read_param_sfo(sfo(TITLE_ID="BCUS98127", APP_VER="01.00", VERSION="02.00", CATEGORY="DG", TITLE="T", PARENTAL=5))
    check(s["TITLE_ID"] == "BCUS98127" and s["VERSION"] == "02.00" and s["PARENTAL"] == 5, "PARAM.SFO: strings and ints")
    try:
        catalog.read_param_sfo(b"nope")
        check(False, "PARAM.SFO: bad magic rejected")
    except ValueError:
        check(True, "PARAM.SFO: bad magic rejected")

    # ISO: Joliet over primary, multi-extent, encrypted table
    iso1 = os.path.join(tmp, "iso1", "a.iso")
    os.makedirs(os.path.dirname(iso1))
    iso_with_sfo(iso1, "BCUS98175")
    r, enc = catalog.sfo_from_iso(iso1)
    check(r and r["TITLE_ID"] == "BCUS98175" and not enc, "ISO: Joliet tree preferred over the 8.3 primary tree")
    iso2 = os.path.join(tmp, "iso2", "b.iso")
    os.makedirs(os.path.dirname(iso2))
    iso_with_sfo(iso2, "BCUS98175", multi=True)
    with catalog.Iso(iso2) as iso:
        e = iso.lookup("PS3_GAME/PARAM.SFO")
    r, _ = catalog.sfo_from_iso(iso2)
    check(e and len(e[1]) == 2 and r and r["TITLE_ID"] == "BCUS98175", "ISO: multi-extent file read as one")
    iso3 = os.path.join(tmp, "iso3", "c.iso")
    os.makedirs(os.path.dirname(iso3))
    iso_with_sfo(iso3, "BCUS98175", encrypted=True)
    check(catalog.sfo_from_iso(iso3)[1] is True, "ISO: region table flags an encrypted image")
    iso4 = os.path.join(tmp, "iso4", "d.iso")
    os.makedirs(os.path.dirname(iso4))
    iso_with_sfo(iso4, "BCUS98127", encrypted=True, decrypted_payload=True)
    r, enc = catalog.sfo_from_iso(iso4)
    check(r and r["TITLE_ID"] == "BCUS98127" and not enc,
          "ISO: clear EBOOT outside stale region table identifies a decrypted image")
    notiso = os.path.join(tmp, "iso3", "d.iso")
    wr(notiso, b"x" * 100)
    check(catalog.sfo_from_iso(notiso) == (None, False), "ISO: junk file gives None")

    # PKG
    pk = pkg(os.path.join(tmp, "p", "UP9000-BCUS98124_00-ACRACKINTIME0000-A0120-V0101-PE.pkg"), "UP9000-BCUS98124_00-ACRACKINTIME0000")
    h = catalog.pkg_header(pk)
    check(h["title_id"] == "BCUS98124" and h["version"] == "01.20" and h["content_type"] == 4, "PKG: clear header fields")
    wr(os.path.join(tmp, "p", "x.pkg"), b"nope" * 40)
    check(catalog.pkg_header(os.path.join(tmp, "p", "x.pkg")) is None, "PKG: bad magic gives None")

    # empty scan
    empty = os.path.join(tmp, "empty")
    os.makedirs(empty)
    res = catalog.scan([empty])
    check(len(res) == 8 and all(x["state"] == "not_added" and x["reason"] == "Game files not found" for x in res), "scan: nothing found, 8 entries not_added")

    # a rich library
    lib = os.path.join(tmp, "lib")
    disc(lib, "tods_disc", "BCUS98127", "01.00")
    elf(os.path.join(lib, "work", "bin", "tods", "EBOOT.elf"))
    disc(lib, "acit_disc", "BCUS98124", "01.00")
    elf(os.path.join(lib, "acit_disc", "EBOOT.elf"))
    disc(lib, "nexus_disc", "BCUS99245", "01.00")
    disc(lib, "ffa_disc", "BCUS98380", "01.00")
    disc(lib, "col_disc", "BCUS98282", "01.00")
    disc(lib, "qfb_disc", "BCES00301")          # QfB's digital NPUA80145 is "not yet supported" (run_digital)
    res = catalog.scan([lib])
    t = by_id(res, "tods")
    check(t["state"] == "ready_to_build" and t["title_id"] == "BCUS98127" and t["files"]["eboot"].endswith("EBOOT.elf"), "state: ToD ready_to_build")
    check(t["art"]["icon"].endswith("ICON0.PNG") and t["art"]["background"].endswith("PIC1.PNG"), "art: disc ICON0/PIC1 paths recorded")
    check(t["estimate"] == {"minutes": 5, "disk_gb": 0.7}, "estimate carried (ToD: measured 293 s / 666 MB, 2026-11-17)")
    a = by_id(res, "acit")
    check(a["state"] == "wrong_version" and a["reason"].startswith("Needs update 01.20") and a["needs_update"] == "01.20", "state: ACiT wrong_version without the update")
    check(by_id(res, "nexus")["state"] == "wrong_version" and by_id(res, "ffa")["state"] == "wrong_version", "state: Nexus and FFA wrong_version (unsupported but update missing)")
    # 2026-11-10: catalogue "builds" (QfB, the Collection's games) offers Build although not "supported"; without an EBOOT
    # they need attention like a supported game
    check(by_id(res, "qfb")["state"] == "needs_attention" and by_id(res, "qfb")["reason"] == "EBOOT.elf missing", "state: QfB (disc folder, builds) needs its EBOOT")
    col = by_id(res, "collection")
    check(col["state"] == "needs_attention" and [c["state"] for c in col["children"]] == ["needs_attention"] * 3, "Collection: disc found, no EBOOTs -> parent and children needs_attention")
    elf(os.path.join(lib, "qfb_disc", "EBOOT.elf"))
    check(by_id(catalog.scan([lib]), "qfb")["state"] == "ready_to_build", "state: QfB with its EBOOT ready_to_build (builds, not supported)")
    os.remove(os.path.join(lib, "qfb_disc", "EBOOT.elf"))
    nb = [g["id"] for e in catalog.load()["games"] for g in [e] + e.get("children", []) if not g.get("builds")]
    check(nb == ["collection"], "catalogue: builds = every game but the Collection launcher")
    check(by_id(res, "a4o")["state"] == "not_added" and by_id(res, "dlhd")["state"] == "not_added", "partial set: others not_added")

    # recognised but untested releases (catalogue "untested_title_ids"): known, never offered for Build
    check(catalog.validate_untested_ids(catalog.load()) == [], "untested ids: the catalogue's field is valid")
    bad = {"games": [{"id": "x", "title_ids": {"disc": {"US": ["BCUS00001"]}, "digital": {}},
                      "untested_title_ids": {"disc": {"US": ["BCUS00001", "nope"]}, "digital": {}, "x": {}}},
                     {"id": "y", "title_ids": {"disc": {}, "digital": {}},
                      "untested_title_ids": {"disc": {"US": ["BCUS00002", "BCUS00002", "BCUS00001"]}, "digital": {}}}]}
    pr = " | ".join(catalog.validate_untested_ids(bad))
    check("must map disc/digital" in pr and "listed twice" in pr and "tested ID of x" in pr, "untested ids: bad shape, bad id, duplicate, tested elsewhere are refused")
    ut = os.path.join(tmp, "untested")
    disc(ut, "tods_asia", "BCAS20023", "01.00")
    elf(os.path.join(ut, "tods_asia", "EBOOT.elf"))
    disc(ut, "col_eu", "BCES01503", "01.00")
    psn(ut, "rc2_psn", "NPUA80644")
    psn(ut, "dl_eu", "NPEA00423")
    ures = catalog.scan([ut])
    t = by_id(ures, "tods")
    check(t["state"] == "not_ported" and t["title_id"] == "BCAS20023" and t["untested"] and t["reason"].startswith("Recognised, not tested")
          and "BCAS20023" in t["reason"], "untested: a recognised ToD release is known, not ported, with a plain reason")
    check(by_id(ures, "dlhd")["state"] == "not_ported" and by_id(ures, "dlhd")["untested"], "untested: Deadlocked HD digital EU recognised")
    col = by_id(ures, "collection")
    check(col["state"] == "not_ported" and col.get("untested") and col["reason"].startswith("Recognised, not tested")
          and [c["state"] for c in col["children"]] == ["not_ported"] * 3, "untested: Collection EU disc recognised for all three games")
    disc(ut, "rc2_only", "NPUA80644", "01.00")
    check(catalog.untested_reason(by_id(catalog.load()["games"], "collection")["children"][1], "NPUA80644")
          and not catalog.untested_reason(by_id(catalog.load()["games"], "collection")["children"][0], "NPUA80644")
          and not catalog.untested_reason(by_id(catalog.load()["games"], "tods"), "BCUS98127"),
          "untested: RC2's standalone digital ID belongs to RC2 only; a tested ID has no untested reason")
    check(by_id(res, "tods")["state"] == "ready_to_build" and not by_id(res, "tods").get("untested"),
          "untested: a tested release is unaffected")

    # the player text never offers a PKG as the update (it is refused)
    cat = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data", "titles", "catalog.json")))
    whats = []
    def walk(o):
        if isinstance(o, dict):
            if "what" in o:
                whats.append(o["what"])
            for v in o.values():
                walk(v)
        elif isinstance(o, list):
            for v in o:
                walk(v)
    walk(cat)
    upd_whats = [w for w in whats if "update" in w]
    check(upd_whats and not any("PKG" in w for w in upd_whats), "catalog.json: no update 'what' names a PKG as usable")
    # update PKG fixes ACiT; installed update folder too
    pkg(os.path.join(lib, "upd", "UP9000-BCUS98124_00-ACRACKINTIME0000-A0120-V0101-PE.pkg"), "UP9000-BCUS98124_00-ACRACKINTIME0000")
    a = by_id(catalog.scan([lib]), "acit")
    check(a["state"] == "needs_attention" and a["files"]["update"].endswith(".pkg") and "PKG" in a["reason"]
          and "installed update folder" in a["reason"], "state: an update PKG cannot be layered -> needs_attention with a reason")
    os.remove(os.path.join(lib, "upd", os.listdir(os.path.join(lib, "upd"))[0]))
    upd_folder(lib, "acit_patch", "BCUS98124", "01.20")
    a = by_id(catalog.scan([lib]), "acit")
    check(a["state"] == "ready_to_build" and a["files"]["update"].endswith(os.path.join("game", "BCUS98124")), "state: installed update folder satisfies ACiT")
    # a complete older update beats an incomplete newer one
    upd_folder(lib, "acit_new", "BCUS98124", "01.30", complete=False)
    a = by_id(catalog.scan([lib]), "acit")
    check(a["files"]["update"].endswith(os.path.join("acit_patch", "game", "BCUS98124")), "pick: a complete update beats an incomplete newer one")
    shutil.rmtree(os.path.join(lib, "acit_new"))
    pkg(os.path.join(lib, "upd", "mystery.pkg"), "UP9000-BCUS98124_00-ACRACKINTIME0000")
    shutil.rmtree(os.path.join(lib, "acit_patch"))
    a = by_id(catalog.scan([lib]), "acit")
    check(a["state"] == "needs_attention" and "PKG" in a["reason"], "state: a PKG of unknown version is refused as a PKG")
    os.remove(os.path.join(lib, "upd", "mystery.pkg"))

    # EBOOT missing -> needs_attention
    os.remove(os.path.join(lib, "acit_disc", "EBOOT.elf"))
    upd_folder(lib, "acit_patch", "BCUS98124", "01.20")
    a = by_id(catalog.scan([lib]), "acit")
    check(a["state"] == "needs_attention" and a["reason"] == "EBOOT.elf missing", "state: EBOOT.elf missing -> needs_attention")
    # wrong machine / not an elf are ignored
    elf(os.path.join(lib, "acit_disc", "EBOOT.elf"), machine=62)
    check(by_id(catalog.scan([lib]), "acit")["files"]["eboot"] is None, "ELF: x86-64 ELF not recognised as PPC64")
    elf(os.path.join(lib, "acit_disc", "EBOOT.elf"), magic=b"NOPE")
    check(by_id(catalog.scan([lib]), "acit")["files"]["eboot"] is None, "ELF: bad magic ignored")
    elf(os.path.join(lib, "acit_disc", "EBOOT.elf"))
    its = [i for i in catalog.discover([lib]) if i["kind"] == "eboot"]
    check(all(len(i["sha256"]) == 64 for i in its), "ELF: SHA-256 recorded")

    # ISO as the game, encrypted ISO, ISO with update
    isod = os.path.join(tmp, "isos")
    os.makedirs(isod)
    iso_with_sfo(os.path.join(isod, "a4o.iso"), "BCUS98175", encrypted=True)
    a4 = by_id(catalog.scan([isod]), "a4o")
    check(a4["state"] == "needs_attention" and "encrypted" in a4["reason"], "state: encrypted ISO -> needs_attention")
    os.remove(os.path.join(isod, "a4o.iso"))
    iso_with_sfo(os.path.join(isod, "tods.iso"), "BCUS98127")
    elf(os.path.join(isod, "tods", "EBOOT.elf"))
    t = by_id(catalog.scan([isod]), "tods")
    check(t["state"] == "ready_to_build" and t["files"]["disc"].endswith("tods.iso") and t["art"]["icon"] is None, "state: ISO read in place, ToD ready")

    # a disc's PKGDIR (category DP, the disc's install package) is part of the disc, never an update (Collection, 2026-11-03)
    pk = os.path.join(tmp, "pkgdir")
    d = disc(pk, "coll", "BCUS98282")
    wr(os.path.join(d, "PS3_GAME", "PKGDIR", "PARAM.SFO"), sfo(TITLE_ID="BCUS98282", CATEGORY="DP", TITLE="x"))
    c = by_id(catalog.scan([pk]), "collection")
    check(c["state"] != "not_added" and c["files"]["update"] is None, "disc: PKGDIR inside a disc is not an update")
    stray = os.path.join(tmp, "stray")
    wr(os.path.join(stray, "PKGDIR", "PARAM.SFO"), sfo(TITLE_ID="BCUS98282", CATEGORY="DP", TITLE="x"))
    check(by_id(catalog.scan([stray]), "collection")["state"] == "not_added", "folder: a DP PARAM.SFO alone is not a game")

    # depth limit and symlinks
    deep = os.path.join(tmp, "deep")
    disc(os.path.join(deep, "a", "b", "c", "d", "e"), "g", "BCUS98127")
    check(by_id(catalog.scan([deep], depth=3), "tods")["state"] == "not_added", "depth limit: too deep is not found")
    check(by_id(catalog.scan([deep], depth=8), "tods")["state"] != "not_added", "depth limit: deeper limit finds it")
    outside = os.path.join(tmp, "outside")
    disc(outside, "tods_out", "BCUS98127")
    link_root = os.path.join(tmp, "linkroot")
    os.makedirs(link_root)
    try:
        os.symlink(outside, os.path.join(link_root, "ln"))
        check(by_id(catalog.scan([link_root]), "tods")["state"] != "not_added", "symlink: a linked game folder is found")
        os.symlink(link_root, os.path.join(link_root, "loop"))   # a link back to its own parent
        check(by_id(catalog.scan([link_root], depth=8), "tods")["state"] != "not_added", "symlink: a link loop ends, game still found")
    except (OSError, NotImplementedError):
        print("skip symlink test (cannot create symlinks)")

    # built / port_updated / missing exe / building
    exe = os.path.join(tmp, "games", "tods.exe")
    wr(exe, b"MZ")
    prior = {"schema": 1, "games": [{"id": "tods", "state": "built", "files": {"disc": None, "update": None, "eboot": None},
                                      "build": {"exe": exe, "port_version": cat["port_version"], "exe_sha256": "0" * 64, "built_at": "x"}}]}
    t = by_id(catalog.scan([lib], prior), "tods")
    check(t["state"] == "built" and t["build"]["exe"] == exe, "state: recorded build with its exe -> built")
    prior["games"][0]["build"]["port_version"] = "0.0.9"
    check(by_id(catalog.scan([lib], prior), "tods")["state"] == "port_updated", "state: older port version -> port_updated")
    os.remove(exe)
    t = by_id(catalog.scan([empty], prior), "tods")
    check(t["state"] == "needs_attention" and "missing" in t["reason"], "state: build recorded but exe gone -> needs_attention")
    prior["games"][0].update(state="building", build=None)
    check(by_id(catalog.scan([lib], prior), "tods")["state"] == "building", "state: building is kept")

    # library.json round trip, atomic write, CLI
    libf = os.path.join(tmp, "out", "library.json")
    res = catalog.scan([lib])
    catalog.write_library(libf, catalog.make_library(res))
    back = catalog.read_library(libf)
    check(back["schema"] == 1 and [x["id"] for x in back["games"]] == [x["id"] for x in res]
          and not [f for f in os.listdir(os.path.dirname(libf)) if f.endswith(".tmp")], "library.json: write/read, no temp left")
    need = {"id", "title", "year", "order", "readme_state", "supported", "state", "reason", "title_id", "version", "needs_update",
            "files", "art", "build", "estimate", "children", "igdb"}
    check(all(need <= set(x) for x in back["games"]) and set(back["games"][0]["files"]) == {"disc", "update", "eboot"}, "library.json: schema fields present")
    check(catalog.read_library(os.path.join(tmp, "nope.json")) is None, "library.json: missing file reads as None")
    ex = os.path.join(HERE, "..", "..", "data", "titles", "library.example.json")
    if os.path.isfile(ex):
        e = catalog.read_library(ex)
        check(e and [x["id"] for x in e["games"]] == [x["id"] for x in g] and all(need <= set(x) for x in e["games"])
              and all(x["state"] in catalog.STATES for x in e["games"]), "library.example.json: shape and states")
    import io
    import contextlib
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc = catalog.main(["scan", lib, "--json", "--library", os.path.join(tmp, "cli.json")])
    check(rc == 0 and json.loads(buf.getvalue())["schema"] == 1 and os.path.isfile(os.path.join(tmp, "cli.json")), "CLI: scan --json --library")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        catalog.main(["scan", lib])
    check("tods" in buf.getvalue() and "ready_to_build" in buf.getvalue(), "CLI: table output")
    # the launcher's first start: no library.json yet, no folder, --find-rpcs3 finding nothing -> a library of every
    # game, none added (this machine's real RPCS3 folders are kept out by stubbing find_rpcs3)
    first = os.path.join(tmp, "first", "library.json")
    os.makedirs(os.path.dirname(first))
    real_find = catalog.find_rpcs3
    catalog.find_rpcs3 = lambda *a, **k: []
    try:
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            rc = catalog.main(["scan", "--library", first, "--find-rpcs3"])
    finally:
        catalog.find_rpcs3 = real_find
    fl = catalog.read_library(first) if os.path.isfile(first) else None
    check(rc == 0 and fl and [x["id"] for x in fl["games"]] == [x["id"] for x in g]
          and all(x["state"] == "not_added" for x in fl["games"]), "CLI: first start (scan --library F --find-rpcs3, nothing found) writes every game")
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            rc = catalog.main(["scan"])
    except SystemExit as e:
        rc = e.code
    check(rc == 91, "CLI: scan with nothing to look at is still a usage error")
    run_rpcs3(tmp)
    run_rpcs3_locations(tmp)
    run_rpcs3_metadata(tmp)
    run_locations(tmp)
    run_eboot(tmp)
    run_digital(tmp)
    run_settings(tmp)
    run_online(tmp)
    run_phase4_scan(tmp)
    run_unofficial(tmp)
    run_play_status(tmp)
    run_collection_choice(tmp)
    run_player_files_0_4_3(tmp)


def run_player_files_0_4_3(tmp):
    """Issues #58/#59 (players on launcher 0.4.0/0.4.2: "won't accept my folder / ISO", "EBOOT.elf not found"):
    a PS3_GAME folder under any name is the disc when its PARAM.SFO says CATEGORY DG; the scan names every .iso it
    skips; every text names the game's own program file (RC1.ppu.elf ... on the Collection). Synthetic SFOs, ELFs and
    ISOs only; no game data."""
    join = os.path.join
    root = join(tmp, "issue58")
    cat = catalog.load()
    tods = by_id(cat["games"], "tods")
    col = by_id(cat["games"], "collection")
    rc1, rc2 = col["children"][0], col["children"][1]

    # 1. PS3_GAME's contents copied to a folder named after the game: CATEGORY DG -> disc, not an update
    lib = join(root, "lib")
    flat = join(lib, "Ratchet ToD")
    wr(join(flat, "PARAM.SFO"), sfo(TITLE_ID="BCUS98127", APP_VER="01.00", VERSION="02.00", CATEGORY="DG", TITLE="x"))
    wr(join(flat, "USRDIR", "EBOOT.BIN"), b"SCE\0")
    elf(join(flat, "USRDIR", "EBOOT.elf"))
    it = catalog._item_from_folder(flat)
    check(it and it["kind"] == "disc" and it.get("flat") and it["title_id"] == "BCUS98127" and catalog._is_base(it),
          "0.4.3 folder rule: a DG folder not named PS3_GAME is a disc (was psn, and a BC.. psn counted as an update)")
    t = by_id(catalog.scan([lib]), "tods")
    check(t["files"]["disc"] == flat and t["state"] == "ready_to_build",
          f"0.4.3 folder rule: ToD from a renamed PS3_GAME folder is ready to build ({t['state']}: {t['reason']})")
    got, err = catalog._check_override(tods, "disc", flat)
    check(err is None and got["kind"] == "disc",
          f"0.4.3 folder rule: choosing that folder by hand is accepted ({err})")
    # Play: the folder itself is the VFS root (sys_fs.c drops the missing PS3_GAME level; main.cpp reads its PARAM.SFO)
    exe = join(root, "build", "tods.exe")
    wr(exe, b"MZ")
    g = dict(t, build={"exe": exe})
    argv, env, _cwd = catalog.play_command({"games": [g]}, "tods")
    check(env.get("PS3_VFS_ROOT") == flat and argv[1] == t["files"]["eboot"],
          "0.4.3 folder rule: Play points PS3_VFS_ROOT at the renamed folder")
    # updates and installed games are unchanged
    upd = join(root, "upd", "BCUS98127")
    wr(join(upd, "PARAM.SFO"), sfo(TITLE_ID="BCUS98127", APP_VER="01.01", VERSION="01.01", CATEGORY="GD", TITLE="x"))
    wr(join(upd, "USRDIR", "EBOOT.BIN"), b"SCE\0")
    u = catalog._item_from_folder(upd)
    check(u["kind"] == "psn" and not catalog._is_base(u)
          and catalog._check_override(tods, "disc", upd)[1] == "The disc you chose is an update, not a game",
          "0.4.3 folder rule: a GD update folder is still not a disc")
    hg = join(root, "hg", "Any name")
    wr(join(hg, "PARAM.SFO"), sfo(TITLE_ID="NPUA80643", APP_VER="01.00", CATEGORY="HG", TITLE="x"))
    check(catalog._item_from_folder(hg)["kind"] == "psn", "0.4.3 folder rule: an HG installed game stays a PSN game")
    nocat = join(root, "nocat", "Any name")
    wr(join(nocat, "PARAM.SFO"), sfo(TITLE_ID="BCUS98127", APP_VER="01.00", TITLE="x"))
    check(catalog._item_from_folder(nocat)["kind"] == "psn", "0.4.3 folder rule: no CATEGORY stays as before (psn)")
    named = join(root, "named", "PS3_GAME")
    wr(join(named, "PARAM.SFO"), sfo(TITLE_ID="BCUS98127", APP_VER="01.00", CATEGORY="DG", TITLE="x"))
    it = catalog._item_from_folder(named)
    check(it["kind"] == "disc" and catalog.game_folder_problem(it).endswith(
        "USRDIR is missing from the folder. Copy the whole game folder (not only PARAM.SFO)."),
          "0.4.3 folder rule: an incomplete PS3_GAME-contents folder says 'the folder', not 'its PS3_GAME folder'")
    whole = disc(join(root, "whole"), "d", "BCUS98127", complete=False)
    check("its PS3_GAME folder" in catalog.game_folder_problem(catalog._item_from_folder(whole)),
          "0.4.3 folder rule: a whole disc folder still says 'its PS3_GAME folder'")
    # the same folder registered in RPCS3's games.yml
    r3 = join(root, "rpcs3")
    wr(join(r3, "rpcs3.exe"), b"MZ")
    wr(join(r3, "config", "games.yml"), f'BCUS98127: "{flat}"\n'.encode())
    kinds = [(i["kind"], i["path"]) for i in catalog.scan_rpcs3(r3, cat)["items"] if i["kind"] != "eboot"]
    check(kinds == [("disc", flat)], f"0.4.3 folder rule: RPCS3's games.yml entry for it is a disc {kinds}")

    # 2. the scan names each .iso it cannot read, one line per image
    isos = join(root, "isos")
    good = join(isos, "good.iso")
    os.makedirs(isos)
    iso_with_sfo(good, "BCUS98127")
    junk = join(isos, "junk.iso")
    wr(junk, b"x" * 100)
    nosfo = join(isos, "other.iso")
    build_iso(nosfo, {}, {}, {})
    res = catalog.scan([isos])
    lines = list(res.problems)
    check(len(lines) == 2 and lines[0].startswith(f"Skipped {junk}: it is not a readable disc image")
          and lines[1] == f"Skipped {nosfo}: it holds no PS3_GAME/PARAM.SFO, so it is not a PS3 game disc image.",
          f"0.4.3 ISO: each unreadable image is one line with its reason, the readable one none {lines}")
    lj = catalog.make_library(res, cat)
    check(lj.get("scan_problems") == lines and json.loads(json.dumps(lj))["scan_problems"] == lines,
          "0.4.3 ISO: library.json carries them as scan_problems (the launcher's Library page shows them)")
    check("scan_problems" not in catalog.make_library(catalog.scan([lib]), cat),
          "0.4.3 ISO: a scan with nothing skipped writes no scan_problems")
    import contextlib
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        catalog.main(["scan", isos])
    check(f"Skipped {junk}:" in out.getvalue(), "0.4.3 ISO: the scan command prints the skipped images")
    wr(join(r3, "config", "games.yml"), f'BCUS98127: "{junk}"\n'.encode())
    r3res = catalog.scan_rpcs3(r3, cat)
    check(len(r3res["problems"]) == 1 and junk in r3res["problems"][0]
          and catalog.scan([], rpcs3=[r3], catalog=cat).problems == r3res["problems"],
          "0.4.3 ISO: an image RPCS3 lists that cannot be read is named too")
    check(catalog._check_override(tods, "disc", junk)[1].startswith(
        "The disc image you chose cannot be read as a PS3 disc: it is not a readable disc image"),
          "0.4.3 ISO: choosing it by hand says why")

    # 3. every text names the game's own program file
    check([catalog.program_name(x) for x in (tods, rc1, rc2, col)]
          == ["EBOOT.elf", "RC1.ppu.elf", "RC2.ppu.elf", "RC1.ppu.elf, RC2.ppu.elf or RC3.ppu.elf"],
          "0.4.3 names: program_name per entry")
    res = catalog.scan([join(root, "empty-none")])
    cr = by_id(res, "collection")
    check(by_id(res, "tods")["program"] == "EBOOT.elf" and [k["program"] for k in cr["children"]]
          == ["RC1.ppu.elf", "RC2.ppu.elf", "RC3.ppu.elf"] and cr["program"].startswith("RC1.ppu.elf"),
          "0.4.3 names: library.json `program` for the launcher's labels")
    enc = join(root, "p", "RC2.ppu.self")
    wr(enc, b"SCE\0" + b"\0" * 60)
    m = catalog.check_eboot(rc2, enc)["message"]
    check("RC2.ppu.elf" in m and "EBOOT" not in m, f"0.4.3 names: the Encrypted message names RC2.ppu.elf: {m}")
    rec = dict(rc2["eboots"][0])
    wr(enc, b"SCE\0" + b"\1" * 60)
    rec["self_sha256"] = catalog._sha256(enc)
    m = catalog.check_eboot(dict(rc2, eboots=[rec]), enc)["message"]
    check("the decrypted RC2.ppu.elf made from it" in m and "RC2.ppu.self" in m and "EBOOT" not in m,
          f"0.4.3 names: the known-encrypted message names RC2.ppu.self and RC2.ppu.elf: {m}")
    txt = elf(join(root, "p", "x.elf"), machine=62)
    m = catalog.check_eboot(rc1, txt)["message"]
    check("RC1.ppu.elf" in m and "EBOOT" not in m, f"0.4.3 names: Not a game program names RC1.ppu.elf: {m}")
    check(catalog._check_override(rc1, "eboot", join(root, "p"))[1] == "The RC1.ppu.elf you chose is a folder"
          and catalog._check_override(tods, "eboot", join(root, "p", "no.elf"))[1] == "The EBOOT.elf you chose is missing",
          "0.4.3 names: the program slot's own messages")
    rr = by_id(catalog.scan([lib]), "collection")
    whats = {c["id"]: [p["what"] for p in c["player_files"] if p["key"] == "eboot"][0] for c in col["children"]}
    check(all(f"{k.upper()}.ppu.elf" in w and "EBOOT" not in w for k, w in whats.items())
          and "RC1.ppu.elf" in [p["what"] for p in col["player_files"] if p["key"] == "eboot"][0],
          f"0.4.3 names: catalog.json player_files name each game's program {whats}")
    check(rr["state"] == "not_added" or all(k["reason"] != "EBOOT.elf missing" for k in rr["children"]),
          "0.4.3 names: a Collection game never says EBOOT.elf missing")


def run_play_status(tmp):
    if os.name != "posix":
        return  # POSIX fixture executable for the host simulation of the Windows engine branch
    root = os.path.join(tmp, "play-status")
    exe, program, library = (os.path.join(root, name) for name in ("fake-game", "program", "fixtures.json"))
    wr(exe, (f"#!{sys.executable}\nimport os, signal, sys\nprint('fake game ran', flush=True)\n"
             "print('GAME_RESULT game=tods kind=exit code=0', flush=True)\n"
             "code = int(os.environ['FAKE_GAME_STATUS'])\n"
             "if code < 0: os.kill(os.getpid(), -code)\n"
             "sys.exit(code)\n").encode())
    os.chmod(exe, 0o755)
    wr(program)
    wr(library, json.dumps({"schema": 1, "games": [{"id": "tods", "build": {"exe": exe},
                                                    "files": {"eboot": program}}]}).encode())
    # Use the actual catalog CLI's Windows dispatch while the fake game is a native host process.
    driver = "import catalog, sys; sys.platform = 'win32'; sys.exit(catalog.launcher_cli(catalog.main))"
    base = [sys.executable, "-c", driver, "play", "--library", library]

    def play(*args, code=0):
        return subprocess.run(base + list(args), cwd=HERE, env=dict(os.environ, FAKE_GAME_STATUS=str(code)),
                              capture_output=True, text=True, timeout=10)

    for code, expected in ((0, 0), (1, 1), (2, 2), (3, 3), (4, 4), (70, 70), (90, 92), (91, 92), (241, 241), (-15, 92)):
        r = play("--game", "tods", "--exit-with-game", code=code)
        kind = "signal" if code < 0 else "exit"
        check(r.returncode == expected and "fake game ran" in r.stderr and f"EXITED game=tods code={code} " in r.stderr
              and r.stdout == f"GAME_RESULT game=tods kind={kind} code={abs(code)}\n",
              f"Windows play: verified game result {kind} {code} reaches the caller as {expected}")
    for raw, expected in ((0xc0000005, -1073741819), (0xffffffff, -1)):
        result = io.StringIO()
        with patch.object(catalog.sys, "platform", "win32"):
            rc = catalog.launcher_cli(lambda: catalog.game_status("tods", raw, result))
        check(rc == expected and result.getvalue() == f"GAME_RESULT game=tods kind=exit code={raw}\n",
              f"Windows wait conversion preserves all bits of {raw:#x}")
    for code in (3, 4, 70):
        r = play("--game", "tods", code=code)
        check(r.returncode == 0 and f"EXITED game=tods code={code} " in r.stdout,
              f"Windows play: interactive reports game code {code} and returns 0")
    r = play("--game", "tods", "--exit-with-game", "--dry-run", code=70)
    check(r.returncode == 0 and json.loads(r.stdout)["argv"] == [exe, program], "Windows play: direct dry run only plans")
    r = play("--exit-with-game")
    check(r.returncode == 91 and "--game" in r.stderr, "Windows play: missing game option returns 91")
    r = play("--game", "unknown", "--exit-with-game")
    check(r.returncode == 90 and "REASON Unknown game id" in r.stderr and "STARTED" not in r.stderr and not r.stdout,
          "Windows play: unknown game returns 90 before starting a child")
    os.chmod(exe, 0o644)
    r = play("--game", "tods", "--exit-with-game")
    check(r.returncode == 90 and "REASON" in r.stderr and "STARTED" not in r.stderr and not r.stdout,
          "Windows play: could not spawn the game returns 90")
    for helper_rc, expected in ((1, 90), (2, 91), (130, 130)):
        with patch.object(catalog, "run_build", return_value=helper_rc):
            rc = catalog.main(["build", "--library", library, "--game", "tods", "--toolchain", "unused"])
        check(rc == expected, f"Build engine: helper code {helper_rc} becomes launcher status {expected}")
    wr(library, b"[]")
    r = play("--game", "tods", "--exit-with-game")
    check(r.returncode == 90 and "Traceback" in r.stderr and "STARTED" not in r.stdout,
          "Windows play: engine exception returns 90")


# ------------------------------------------------------------------------------------------------- RPCS3 source
def hdd_game(root, tid, cat_, ver, elf_too=False):
    d = os.path.join(root, "dev_hdd0", "game", tid)
    wr(os.path.join(d, "PARAM.SFO"), sfo(TITLE_ID=tid, APP_VER=ver, VERSION=ver, CATEGORY=cat_, TITLE="x"))
    wr(os.path.join(d, "USRDIR", "EBOOT.BIN"), b"SCE")
    if elf_too:
        elf(os.path.join(d, "USRDIR", "EBOOT.elf"))
    return d


def forbidden_touch(p):
    low = p.replace("\\", "/").lower()
    return ("/exdata" in low or low.endswith((".rap", ".rif", ".edat", "act.dat")) or "/dev_flash" in low
            or "/cache" in low or "/logs" in low or "/shaders" in low)


def run_rpcs3(tmp):
    import builtins
    import contextlib
    import io
    r3 = os.path.join(tmp, "rpcs3_fix")
    discs = os.path.join(tmp, "rpcs3_discs")
    acit = disc(discs, "ACiT game", "BCUS98124", "01.00")
    elf(os.path.join(acit, "PS3_GAME", "USRDIR", "EBOOT.elf"))
    wr(os.path.join(acit, "PS3_GAME", "USRDIR", "EBOOT.BIN"), b"SCE")
    other = disc(discs, "other", "BLUS30000", "01.00")
    qdisc = disc(discs, "tods q", "BCUS98127", "01.00")
    elf(os.path.join(qdisc, "PS3_GAME", "USRDIR", "EBOOT.elf"))
    wr(os.path.join(r3, "config", "games.yml"),
       ('# a comment\n\n---\nBCUS98124: "%s"\nBLUS30000: %s\nBCUS98127: \'%s\'  # tail\nbad line\n'
        % (acit, other, qdisc)).encode())
    hdd_game(r3, "BCUS98124", "GD", "01.20")
    hdd_game(r3, "NPUA80145", "HG", "01.00", elf_too=True)
    hdd_game(r3, "BLUS30000", "HG", "01.00")                     # not a catalogue ID: never opened
    hdd_game(r3, "BCUS98175", "DG", "01.00")                     # other category: ignored
    h1 = os.path.join(r3, "dev_hdd0", "home", "00000001")
    ex = os.path.join(h1, "exdata")
    wr(os.path.join(ex, "game.rap"), b"secret")
    wr(os.path.join(ex, "x.rif"), b"secret")
    wr(os.path.join(h1, "savedata", "BCUS98124-AUTO", "DATA.BIN"), b"x" * 100)
    wr(os.path.join(h1, "savedata", "BCUS98124-AUTO", "sub", "ICON0.PNG"), b"y" * 28)
    wr(os.path.join(h1, "savedata", "BCUS98124-AUTO", "x.edat"), b"never")
    wr(os.path.join(h1, "savedata", "BLUS30000-OTHER", "D.BIN"), b"z")
    wr(os.path.join(h1, "savedata", "NPUA80145_SLOT", "D.BIN"), b"z" * 7)
    wr(os.path.join(r3, "dev_hdd0", "dev_flash", "sys", "x.sprx"), b"fw")
    wr(os.path.join(r3, "dev_hdd0", "game", "BCUS98124", "cache", "c"), b"c")
    wr(os.path.join(r3, "cache", "shaders", "s"), b"s")
    wr(os.path.join(h1, "act.dat"), b"a")
    wr(os.path.join(r3, "rpcs3.exe"), b"MZ")

    # every filesystem entry point is wrapped: a forbidden path is recorded and fails the check
    hits = []
    names = ("scandir", "listdir", "stat", "lstat", "walk")
    real = {n: getattr(os, n) for n in names}
    real_open = builtins.open

    def guard(fn):
        def f(p, *a, **k):
            if isinstance(p, (str, os.PathLike)) and forbidden_touch(os.fspath(p)):
                hits.append(str(p))
            return fn(p, *a, **k)
        return f
    for n in names:
        setattr(os, n, guard(real[n]))
    builtins.open = guard(real_open)
    try:
        r = catalog.scan_rpcs3(r3)
        games = catalog.scan([], rpcs3=[r3])
        pf0 = catalog.find_rpcs3(extra_paths=[tmp], env={}, launcher_dir="")
    finally:
        for n in names:
            setattr(os, n, real[n])
        builtins.open = real_open
    check(not hits, "rpcs3: no licence/firmware/cache/log/shader path is listed, stat'ed or opened %s" % hits[:2])
    check(len(r["items"]) > 0 and len(pf0) >= 1, "rpcs3: guarded scan did real work")
    check(catalog._forbidden("/a/b/dev_hdd0/home/1/exdata/x") and catalog._forbidden("/a/game.RAP")
          and catalog._forbidden("/a/act.dat") and catalog._forbidden("/a/b.edat") and not catalog._forbidden("/a/b/PARAM.SFO")
          and catalog._forbidden(r3 + "/cache/x", r3) and not catalog._forbidden("/games/cache/x/PS3_GAME", r3),
          "rpcs3: forbidden-path test (cache only below the RPCS3 folder)")
    if hasattr(os, "geteuid") and os.geteuid() != 0:
        os.chmod(ex, 0)                      # a real permission wall as well
        try:
            check(len(catalog.scan_rpcs3(r3)["items"]) == len(r["items"]), "rpcs3: unreadable exdata does not matter")
        finally:
            os.chmod(ex, 0o755)
    check([t for t, _ in r["disc_folders"]] == ["BCUS98124", "BLUS30000", "BCUS98127"],
          "rpcs3: games.yml parsed (quoted, unquoted, single quotes, comments, bad line)")
    check(catalog.parse_games_yml('BCUS98124: "C:\\\\Games\\\\A"\nBCES00511: \'it\'\'s\'\n')
          == [("BCUS98124", "C:\\Games\\A"), ("BCES00511", "it's")], "rpcs3: games.yml escapes")
    kinds = sorted((i["kind"], i["title_id"]) for i in r["items"] if i["kind"] != "eboot")
    check(kinds == [("disc", "BCUS98124"), ("disc", "BCUS98127"), ("psn", "NPUA80145"), ("update_folder", "BCUS98124")]
          and all(i["source"] == "rpcs3" for i in r["items"]), "rpcs3: discs, HG, GD found; other IDs/categories not read")
    upd = next(i for i in r["items"] if i["kind"] == "update_folder")
    check(upd["version"] == "01.20", "rpcs3: GD update carries its real APP_VER")
    ebs = [i["path"] for i in r["items"] if i["kind"] == "eboot"]
    check(len(ebs) == 3 and all(e.endswith("EBOOT.elf") for e in ebs), "rpcs3: EBOOT.elf beside EBOOT.BIN found (disc + PSN)")
    check(sorted((s["dir"], s["bytes"]) for s in r["saves"]) == [("BCUS98124-AUTO", 128), ("NPUA80145_SLOT", 7)],
          "rpcs3: saves listed with sizes (catalogue IDs only; .edat inside not counted)")
    a = by_id(games, "acit")
    check(a["state"] == "ready_to_build" and a["files"]["update"] == upd["path"],
          "rpcs3: ACiT disc via games.yml + installed GD 01.20 = no 'Needs update' (%s)" % a["reason"])
    check(a["sources"] == {"disc": "rpcs3", "update": "rpcs3", "eboot": "rpcs3"}
          and a["rpcs3_saves"] == [{"dir": "BCUS98124-AUTO", "bytes": 128}], "rpcs3: library entry records sources and saves")
    q = by_id(games, "qfb")
    check(q["sources"]["disc"] == "rpcs3" and q["files"]["eboot"] and q["rpcs3_saves"][0]["dir"] == "NPUA80145_SLOT"
          and q["title_id"] == "NPUA80145", "rpcs3: PSN HG game found with source, EBOOT.elf, save (state %s)" % q["state"])
    check("sources" not in by_id(catalog.scan([], rpcs3=[]), "acit"), "rpcs3: nothing found -> no sources field")
    no_gd = os.path.join(tmp, "rpcs3_nogd")
    wr(os.path.join(no_gd, "config", "games.yml"), ("BCUS98124: %s\n" % acit).encode())
    check(by_id(catalog.scan([], rpcs3=[no_gd]), "acit")["state"] == "wrong_version", "rpcs3: without the GD update -> Needs update")
    p = pkg(os.path.join(tmp, "rpcs3_pkgs", "UP0001-BCUS98124_00-ACIT0000000000-A0120-V0100-PE.pkg"),
            "UP0001-BCUS98124_00-ACIT0000000000", 4)
    a2 = by_id(catalog.scan([os.path.dirname(p)], rpcs3=[r3]), "acit")
    check(a2["files"]["update"] == upd["path"] and a2["sources"]["update"] == "rpcs3",
          "rpcs3: real APP_VER preferred over the PKG file-name guess")
    check(by_id(catalog.scan([discs]), "acit")["sources"]["disc"] == "folder", "rpcs3: plain folder scan says source folder")

    # find_rpcs3 on fake portable folders with a fake environment
    home = os.path.join(tmp, "fakehome")
    pt = os.path.join(home, "Downloads", "rpcs3-portable")
    wr(os.path.join(pt, "rpcs3.exe"), b"MZ")
    wr(os.path.join(pt, "config", "games.yml"), b"")
    os.makedirs(os.path.join(pt, "dev_hdd0"))
    wr(os.path.join(home, "Downloads", "notrpcs3", "readme.txt"), b"")
    wr(os.path.join(home, ".config", "rpcs3", "config", "games.yml"), b"")
    os.makedirs(os.path.join(home, ".config", "rpcs3", "dev_hdd0"))
    deep = os.path.join(home, "Documents", "a", "rpcs3")
    wr(os.path.join(deep, "rpcs3.exe"), b"MZ")
    wr(os.path.join(deep, "config", "games.yml"), b"")
    env = {"USERPROFILE": home, "LOCALAPPDATA": os.path.join(home, "AppData", "Local")}
    f = catalog.find_rpcs3(env=env, launcher_dir=os.path.join(home, "nowhere"))
    got = sorted(os.path.relpath(x["path"], home) for x in f)
    check(got == [os.path.join(".config", "rpcs3"), os.path.join("Downloads", "rpcs3-portable")],
          "rpcs3: find_rpcs3 finds the portable folder and the Linux config dir, depth 1 only %s" % got)
    pf = next(x for x in f if x["path"].endswith("rpcs3-portable"))
    check(pf["games_yml"].endswith("games.yml") and pf["dev_hdd0"].endswith("dev_hdd0"),
          "rpcs3: find_rpcs3 returns games_yml and dev_hdd0")
    f2 = catalog.find_rpcs3(extra_paths=[deep], env={}, launcher_dir="")
    check([x["path"] for x in f2] == [deep] and f2[0]["dev_hdd0"] is None, "rpcs3: extra path used, missing dev_hdd0 is None")

    # dev_hdd0 moved in vfs.yml (RPCS3 sources: default "$(EmulatorDir)dev_hdd0/", file in the config dir)
    moved = os.path.join(home, "Downloads", "rpcs3-moved")
    wr(os.path.join(moved, "rpcs3.exe"), b"MZ")
    other = os.path.join(home, "big-drive", "hdd0")
    os.makedirs(other)
    wr(os.path.join(moved, "config", "vfs.yml"), ("/dev_flash/: $(EmulatorDir)dev_flash/\n/dev_hdd0/: %s/\n" % other).encode())
    fm = catalog.find_rpcs3(extra_paths=[moved], env={}, launcher_dir="")
    check(fm and os.path.normpath(fm[0]["dev_hdd0"]) == os.path.normpath(other), "rpcs3: dev_hdd0 moved by vfs.yml is followed")
    wr(os.path.join(moved, "config", "vfs.yml"), b"/dev_hdd0: x\n'/dev_hdd0/': '$(EmulatorDir)dev_hdd0/'\n")
    os.makedirs(os.path.join(moved, "dev_hdd0"))
    fm = catalog.find_rpcs3(extra_paths=[moved], env={}, launcher_dir="")
    check(fm and os.path.normpath(fm[0]["dev_hdd0"]) == os.path.normpath(os.path.join(moved, "dev_hdd0")),
          "rpcs3: quoted $(EmulatorDir) entry resolves to the RPCS3 folder")

    # import_save
    src = os.path.join(h1, "savedata", "BCUS98124-AUTO")
    dest = os.path.join(tmp, "port_saves")
    res = catalog.import_save(src, dest)
    d1 = os.path.join(dest, "BCUS98124-AUTO")
    check(res["ok"] and os.path.isfile(os.path.join(d1, "DATA.BIN")) and os.path.isfile(os.path.join(src, "DATA.BIN"))
          and os.path.getsize(os.path.join(d1, "sub", "ICON0.PNG")) == 28
          and not os.path.exists(os.path.join(d1, "x.edat")), "import_save: copies (source kept, .edat skipped)")
    wr(os.path.join(d1, "DATA.BIN"), b"mine")
    res = catalog.import_save(src, dest)
    with open(os.path.join(d1, "DATA.BIN"), "rb") as fh:
        kept = fh.read()
    check(not res["ok"] and res["reason"] and kept == b"mine", "import_save: refuses to overwrite, destination untouched")
    check(not catalog.import_save(ex, dest)["ok"] and not os.path.exists(os.path.join(dest, "exdata")),
          "import_save: refuses exdata")
    check([n for n in os.listdir(dest) if n.endswith(".importing")] == [], "import_save: no temp left")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc = catalog.main(["scan", "--rpcs3", r3, "--json"])
    j = json.loads(buf.getvalue())
    check(rc == 0 and by_id(j["games"], "acit")["sources"]["disc"] == "rpcs3", "CLI: scan --rpcs3")


def run_rpcs3_locations(tmp):
    root = os.path.join(tmp, "rpcs3-locations")
    join = os.path.join
    download_id = "{374DE290-123F-4565-9164-39C4925E467B}"
    flatpak = (".var", "app", "net.rpcs3.RPCS3", "config", "rpcs3")

    cases = []
    for label, var, rel in (("XDG config", "XDG_CONFIG_HOME", ("rpcs3",)),
                            ("Flatpak", "HOME", flatpak),
                            ("Wine Linux config", "WINEHOMEDIR", (".config", "rpcs3")),
                            ("Wine Flatpak", "WINEHOMEDIR", flatpak),
                            ("LocalAppData Programs", "LOCALAPPDATA", ("Programs", "rpcs3")),
                            ("Roaming AppData", "APPDATA", ("rpcs3",)),
                            ("home", "USERPROFILE", ("RPCS3-portable",)),
                            ("home Games", "USERPROFILE", ("Games", "RPCS3-portable")),
                            ("home Emulators", "USERPROFILE", ("Emulators", "RPCS3-portable")),
                            ("Program Files", "ProgramFiles", ("RPCS3-portable",)),
                            ("Program Files (x86)", "ProgramFiles(x86)", ("RPCS3-portable",)),
                            ("Public", "PUBLIC", ("RPCS3-portable",))):
        base = join(root, label)
        cases.append((label, join(base, *rel), {var: "\\??\\" + base if var == "WINEHOMEDIR" else base}, {}))

    for label, value in (("Desktop", "Desktop"), ("Documents", "Personal"), ("Downloads", download_id)):
        base = join(root, "redirected", label)
        reg = MagicMock()

        def query(_key, name, value=value):
            if name != value:
                raise FileNotFoundError(name)
            return r"%oNeDrIvE%" + os.sep + "moved", 2

        reg.QueryValueEx.side_effect = query
        cases.append(("redirected " + label, join(base, "moved", "RPCS3-portable"), {"ONEDRIVE": base}, {"winreg": reg}))

    drive = join(root, "drive")
    for sub in ("", "Games", "Emulators", "Emulator", "PS3", "RPCS3"):
        location = join(drive, sub) if sub == "RPCS3" else join(drive, sub, "RPCS3-portable")
        cases.append(("drive " + (sub or "root"), location, {}, {"drive_roots": [drive]}))
    cases += [("launcher parent", join(root, "launcher", "RPCS3-portable"), {},
               {"launcher_dir": join(root, "launcher", "kit")}),
              ("current folder", join(root, "current", "RPCS3-portable"), {}, {"cwd": join(root, "current")}),
              ("current parent", join(root, "current-parent", "RPCS3-portable"), {},
               {"cwd": join(root, "current-parent", "kit")})]

    for label, path, env, kwargs in cases:
        def find():
            return guard(lambda: catalog.find_rpcs3(env=env, **kwargs), [])

        def found(folders):
            return any(x["path"] == path for x in folders)

        wr(join(os.path.dirname(path), "unused.rap"), b"synthetic")
        check(not os.path.exists(path) and not found(find()), f"rpcs3 locations: absent {label} skipped")
        wr(join(path, "rpcs3.exe"), b"MZ")
        wr(join(path, "config", "vfs.yml"), b"/dev_hdd0/: $(EmulatorDir)dev_hdd0/\n")
        wr(join(path, "dev_hdd0", "home", "00000001", "exdata", "dummy.rap"), b"synthetic")
        wr(join(path, "cache", "act.dat"), b"synthetic")
        wr(join(path, "games.yml"), b"BCUS98124: $(EmulatorDir)outside.rap\n")
        wr(join(path, "outside.rap"), b"synthetic")
        with patch("builtins.open", wraps=open) as opened:
            matches = find()
            if found(matches):
                catalog.scan_rpcs3(path)
        check(found(matches), f"rpcs3 locations: {label} found")
        check(not any(forbidden_touch(os.fspath(call.args[0])) for call in opened.call_args_list),
              f"rpcs3 locations: {label} skips licence and cache files")

    portable = join(root, "launcher", "RPCS3-portable")
    for name in ("config", "dev_hdd0", "dev_flash", "rpcs3.exe"):
        hint = join(portable, name)
        check(any(f["path"] == portable for f in catalog.find_rpcs3([hint], env={})),
              f"rpcs3 locations: explicit {name} pick resolves to portable root")
    missing = join(root, "no-portable", "config")
    check(catalog.find_rpcs3([missing], env={}) == [], "rpcs3 locations: missing hint skipped")
    home = join(root, "named-only")
    for parts in (("other",), ("nested", "RPCS3-too-deep")):
        wr(join(home, *parts, "rpcs3.exe"), b"MZ")
        wr(join(home, *parts, "games.yml"))
    wr(join(home, "rpcs3-notes", "readme.txt"))
    check(catalog.find_rpcs3(env={"HOME": home}) == [], "rpcs3 locations: new portable bases search only named children at depth one")


def run_rpcs3_metadata(tmp):
    root = os.path.join(tmp, "rpcs3-metadata")
    join = os.path.join
    tid, iso_tid = "BCUS98124", "BCUS98127"
    registered = disc(root, "registered", tid, art=False)
    wr(join(registered, "PS3_GAME", "PARAM.SFO"), sfo(TITLE_ID=tid, VERSION="01.01", APP_VER="01.00", CATEGORY="DG"))
    nested_elf = elf(join(registered, "PS3_GAME", "USRDIR", "EBOOT.elf"))
    direct_elf = elf(join(registered, "USRDIR", "EBOOT.elf"))
    iso = join(root, "registered.iso")
    iso_with_sfo(iso, iso_tid)
    wr(join(root, "rpcs3.exe"), b"MZ")
    os.makedirs(join(root, "config"))
    wr(join(root, "games.yml"), (f'{tid}: "$(EmulatorDir)registered"\n{iso_tid}: registered.iso\n'
                                "BCUS98175: missing\n").encode())
    wr(join(root, "vfs.yml"), b"/dev_hdd0/: $(EmulatorDir)relocated/\n")
    upd = join(root, "relocated", "game", tid)
    wr(join(upd, "PARAM.SFO"), sfo(TITLE_ID=tid, APP_VER="01.20"))
    wr(join(upd, "USRDIR", "EBOOT.BIN"), b"SCE\0")
    encrypted_elf = join(upd, "USRDIR", "EBOOT.elf")
    wr(encrypted_elf, b"SCE\0")
    update_elf = elf(join(upd, "PS3_GAME", "USRDIR", "EBOOT.elf"))
    os.makedirs(upd + "_DATA")
    wr(join(upd + "_BAD", "PARAM.SFO"), b"broken")
    save = join(root, "relocated", "home", "00000002", "savedata", tid + "_SAVE")
    wr(join(save, "PARAM.SFO"), sfo(TITLE_ID=tid))
    wr(join(save, "DO_NOT_OPEN.BIN"), b"payload")
    wr(join(save, "dummy.rap"), b"synthetic")
    os.utime(save, (123456789, 123456789))
    licence = join(root, "relocated", "home", "00000002", "exdata", "test.rap")
    wr(licence, b"synthetic")
    alias = join(root, "relocated", "home", "00000002", "savedata", tid + "_ALIAS", "PARAM.SFO")
    os.makedirs(os.path.dirname(alias))
    try:
        os.symlink(licence, alias)
    except OSError:
        alias = None

    with patch("builtins.open", wraps=open) as opened:
        result = catalog.scan_rpcs3(root)
    opens = [os.fspath(call.args[0]) for call in opened.call_args_list]
    check(not any(forbidden_touch(p) or p == alias or p.endswith("DO_NOT_OPEN.BIN") for p in opens),
          "rpcs3 report: never opens save payloads or licence paths, including a licence disguised as PARAM.SFO")
    discs = {d["serial"]: d for d in result.get("discs", [])}
    check(discs.get(tid, {}).get("version") == "01.01" and discs[tid]["app_ver"] == "01.00"
          and discs[tid]["title_id"] == tid and discs[tid]["has_ps3_game"], "rpcs3 report: disc reports VERSION and APP_VER")
    check(discs.get(iso_tid, {}).get("is_iso") and discs[iso_tid]["path"] == iso,
          "rpcs3 report: relative ISO registration resolves against the install")
    check("BCUS98175" in discs and not discs["BCUS98175"]["has_ps3_game"], "rpcs3 report: missing registered disc remains visible")
    installs = {i["name"]: i for i in result.get("installs", [])}
    check(installs.get(tid, {}).get("app_ver") == "01.20" and installs[tid]["kind"] == "update"
          and any(i["kind"] == "update_folder" and i["path"] == upd for i in result["items"]),
          "rpcs3 report: APP_VER without CATEGORY finds a usable update")
    check(installs.get(tid + "_DATA", {}).get("kind") == "game_data" and "sfo_error" in installs.get(tid + "_BAD", {}),
          "rpcs3 report: installed title-prefix siblings reported even with missing or unreadable PARAM.SFO")
    saves = {s["path"]: s for s in result["saves"]}
    check(saves.get(save, {}).get("title_id") == tid and saves[save]["mtime"] == 123456789
          and saves[save]["user"] == "00000002", "rpcs3 report: save reports its title ID and modification time")
    eboots = {i["path"]: i for i in result["items"] if i["kind"] == "eboot"}
    check(set(eboots) == {direct_elf, nested_elf, update_elf}
          and all(i.get("size_hint") == os.path.getsize(i["path"]) for i in eboots.values()),
          "rpcs3 report: both EBOOT layouts include file size; an encrypted file is excluded")
    hint = join(root, "config")
    game = by_id(catalog.scan([], rpcs3=[hint]), "acit")
    check(game["files"]["disc"] == registered and game["files"]["update"] == upd
          and game["sources"] == {"disc": "rpcs3", "update": "rpcs3", "eboot": "rpcs3"},
          "rpcs3 report: root normalization and update work through scan")


# ------------------------------------------------------------------------------------------------- Locations
def guard(fn, default=None):
    """Run a new-API call; on the old code (missing parameter / key) the check fails instead of crashing the run."""
    try:
        return fn()
    except Exception as ex:  # noqa: BLE001
        print("     (raised %s)" % ex.__class__.__name__)
        return default


def with_ov(games, gid, **ov):
    """A prior library with overrides on one game (as the launcher/CLI store them)."""
    lib = catalog.make_library(games)
    by_id(lib["games"], gid)["overrides"] = dict(ov)
    return lib


def run_locations(tmp):
    import contextlib
    import io
    root = os.path.join(tmp, "loc")
    found = os.path.join(root, "found")
    chosen = os.path.join(root, "chosen")
    td = disc(found, "tods_found", "BCUS98127", "01.00")
    fe = elf(os.path.join(found, "work", "bin", "tods", "EBOOT.elf"))
    tc = disc(chosen, "tods_mine", "BCUS98127", "01.00", art=False)
    ac = disc(found, "acit_found", "BCUS98124", "01.00")
    elf(os.path.join(ac, "EBOOT.elf"))
    upd = upd_folder(found, "upd", "BCUS98124", "01.20")
    base = catalog.scan([found])
    check(by_id(base, "tods")["state"] == "ready_to_build" and by_id(base, "acit")["state"] == "ready_to_build",
          "locations: fixture library is ready without overrides")

    # --- override wins over a found item
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", disc=tc)), "tods"))
    check(r and r["files"]["disc"] == tc and r["sources"]["disc"] == "override" and r["state"] == "ready_to_build"
          and "suggested" not in r and r["overrides"] == {"disc": tc}, "override: a valid disc override wins over the found disc")
    check(r and r["sources"]["eboot"] == "folder", "override: other slots keep their own source")
    nov = by_id(catalog.scan([found], with_ov(base, "tods")), "tods")
    check("overrides" not in nov and nov["files"]["disc"] == td and "suggested" not in nov, "override: empty overrides change nothing")

    # --- missing override -> needs_attention + suggested, never the found path
    gone = os.path.join(root, "gone", "disc")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", disc=gone)), "tods"))
    check(r and r["state"] == "needs_attention" and r["reason"] == "The disc folder you chose is missing"
          and r["files"]["disc"] == gone and r["sources"]["disc"] == "override", "override: missing disc -> needs_attention, path in use is the chosen one")
    check(r and r.get("suggested") == {"disc": td}, "override: missing disc reports the found disc as suggested, not used")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", disc=gone + ".iso")), "tods"))
    check(r and r["reason"] == "The disc image you chose is missing", "override: missing ISO has its own reason")

    # --- wrong game
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", disc=ac)), "tods"))
    check(r and r["state"] == "needs_attention" and r["reason"] == "The disc you chose is a different game (BCUS98124)"
          and r["suggested"] == {"disc": td}, "override: disc of another game refused with its title ID")
    nogame = os.path.join(root, "nogame")
    os.makedirs(nogame)
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", disc=nogame)), "tods"))
    check(r and r["reason"] == "The disc folder you chose holds no PS3 game (no PARAM.SFO)", "override: folder without PARAM.SFO refused")

    # --- update version
    old_upd = pkg(os.path.join(root, "old", "UP9000-BCUS98124_00-ACRACKINTIME0000-A0110-V0101-PE.pkg"),
                  "UP9000-BCUS98124_00-ACRACKINTIME0000")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "acit", update=old_upd)), "acit"))
    check(r and r["state"] == "needs_attention" and r["reason"] == "The update you chose is 01.10; 01.20 is needed"
          and r["suggested"] == {"update": upd}, "override: update of the wrong version refused, found update suggested")
    new_upd = upd_folder(root, "upd_mine", "BCUS98124", "01.20")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "acit", update=new_upd)), "acit"))
    check(r and r["state"] == "ready_to_build" and r["files"]["update"] == new_upd and r["sources"]["update"] == "override",
          "override: a good update folder wins over the found one")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "acit", update=ac)), "acit"))
    check(r and r["state"] == "needs_attention" and "update" in r["reason"], "override: a disc given as the update is refused")
    other_upd = pkg(os.path.join(root, "o", "UP9000-BCUS98127_00-X-A0100-V0101-PE.pkg"), "UP9000-BCUS98127_00-X")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "acit", update=other_upd)), "acit"))
    check(r and r["reason"] == "The update you chose is a different game (BCUS98127)", "override: update of another game refused")

    # --- EBOOT
    bad = elf(os.path.join(root, "badelf", "EBOOT.elf"), machine=62)
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", eboot=bad)), "tods"))
    check(r and r["state"] == "needs_attention" and r["reason"].startswith("This file is not a PS3 game program.")
          and r["suggested"] == {"eboot": fe}, "override: x86 ELF as EBOOT refused, found EBOOT suggested")
    good = elf(os.path.join(root, "myelf", "EBOOT.elf"))
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", eboot=good)), "tods"))
    check(r and r["state"] == "ready_to_build" and r["files"]["eboot"] == good and r["sources"]["eboot"] == "override",
          "override: an EBOOT.elf anywhere is accepted and wins")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", eboot=os.path.join(root, "nope.elf"))), "tods"))
    check(r and r["reason"] == "The EBOOT.elf you chose is missing", "override: missing EBOOT refused")

    # --- saves
    sv = os.path.join(root, "mysaves")
    os.makedirs(sv)
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", saves=sv)), "tods"))
    check(r and r["state"] == "ready_to_build" and r["files"].get("saves") == sv and r["sources"]["saves"] == "override",
          "override: save folder recorded")
    r = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", saves=sv + "_x")), "tods"))
    check(r and r["state"] == "needs_attention" and r["reason"] == "The save folder you chose is missing", "override: missing save folder")

    # --- forbidden paths are refused before any open
    ex_elf = elf(os.path.join(root, "x", "exdata", "EBOOT.elf"))
    ex_disc = disc(os.path.join(root, "x", "dev_flash"), "d", "BCUS98127")
    opened = []
    orig = (catalog._elf_ok, catalog.sfo_from_folder, catalog._sha256)
    catalog._elf_ok = lambda p: opened.append(p) or orig[0](p)
    catalog.sfo_from_folder = lambda p: opened.append(p) or orig[1](p)
    catalog._sha256 = lambda p: opened.append(p) or orig[2](p)
    try:
        r1 = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", eboot=ex_elf, disc=ex_disc)), "tods"))
        rap = guard(lambda: by_id(catalog.scan([found], with_ov(base, "tods", eboot=os.path.join(root, "k.rap"))), "tods"))
    finally:
        catalog._elf_ok, catalog.sfo_from_folder, catalog._sha256 = orig
    check(r1 and r1["state"] == "needs_attention" and "never read" in r1["reason"] and rap and "never read" in rap["reason"]
          and not [o for o in opened if forbidden_touch(o)], "override: path into exdata / dev_flash / .rap refused, not opened")

    # --- round trip: overrides and locations survive rescan + write/read
    libf = os.path.join(root, "out", "library.json")
    ov = {"disc": tc, "eboot": good}
    lib0 = catalog.make_library(base)
    by_id(lib0["games"], "tods")["overrides"] = ov
    lib0["locations"] = {"library_folders": [found], "excluded": [os.path.join(found, "skip")], "rpcs3_auto": False,
                         "build": os.path.join(root, "b")}
    catalog.write_library(libf, lib0)
    back = catalog.read_library(libf)
    games = catalog.scan([], back)
    lib1 = guard(lambda: catalog.make_library(games, prior=back))
    catalog.write_library(libf, lib1 or catalog.make_library(games))
    back2 = catalog.read_library(libf)
    check(back2 and back2.get("locations") == lib0["locations"], "library.json: locations survive a rescan and write/read")
    check(back2 and by_id(back2["games"], "tods").get("overrides") == ov
          and by_id(back2["games"], "tods")["files"]["disc"] == tc, "library.json: overrides survive a rescan and write/read")
    kid = catalog.make_library(catalog.scan([found]))
    col = by_id(kid["games"], "collection")
    col["children"][1]["overrides"] = {"disc": gone}
    res = catalog.scan([found], kid)
    c2 = by_id(res, "collection")["children"][1]
    check(c2.get("overrides") == {"disc": gone} and c2["state"] == "needs_attention", "override: a Collection child keeps and uses its override")
    old = catalog.read_library(os.path.join(HERE, "..", "..", "data", "titles", "library.example.json"))
    check(old and len(catalog.scan([], old)) == 8, "library.json: the example file (with the new keys) loads as schema 1")

    # --- locations in scan
    only = catalog.make_library([])
    only["locations"] = {"library_folders": [found]}
    r = guard(lambda: by_id(catalog.scan([], only), "tods"))
    check(r and r["state"] == "ready_to_build", "locations: library_folders are scanned without a CLI folder")
    skip = os.path.join(root, "lib2", "skip")
    disc(skip, "tods_skipped", "BCUS98127")
    disc(os.path.join(root, "lib2"), "acit_ok", "BCUS98124")
    lib2 = {"locations": {"library_folders": [os.path.join(root, "lib2")], "excluded": [skip]}}
    res = guard(lambda: catalog.scan([], lib2))
    check(res and by_id(res, "tods")["state"] == "not_added" and by_id(res, "acit")["state"] != "not_added",
          "locations: an excluded subfolder is skipped, its sibling found")
    lib2["locations"]["excluded"] = []
    check(guard(lambda: by_id(catalog.scan([], lib2), "tods")["state"] != "not_added"), "locations: without the exclusion it is found")

    r3 = os.path.join(root, "r3")
    wr(os.path.join(r3, "config", "games.yml"), ('BCUS98127: "%s"\n' % tc).encode())
    os.makedirs(os.path.join(r3, "dev_hdd0"))
    on = {"locations": {"rpcs3_folders": [r3]}}
    off = {"locations": {"rpcs3_folders": [r3], "rpcs3_auto": False}}
    r = guard(lambda: by_id(catalog.scan([], on), "tods"))
    check(r and r["files"]["disc"] == tc and r["sources"]["disc"] == "rpcs3", "locations: rpcs3_folders are read (auto absent = on)")
    r = guard(lambda: by_id(catalog.scan([], off), "tods"))
    check(r and r["files"]["disc"] == tc, "locations: rpcs3_auto false still reads the folders the player named")
    fr = []
    orig_find = catalog.find_rpcs3
    catalog.find_rpcs3 = lambda *a, **k: fr.append(1) or []
    try:
        guard(lambda: catalog.scan([], off, find=True))
        n_off = len(fr)
        guard(lambda: catalog.scan([], on, find=True))
    finally:
        catalog.find_rpcs3 = orig_find
    check(n_off == 0 and len(fr) == 1, "locations: find_rpcs3 is skipped when rpcs3_auto is false")

    # --- CLI round trips
    lf = os.path.join(root, "cli", "library.json")

    def cli(*args):
        out, err = io.StringIO(), io.StringIO()
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                rc = catalog.main(list(args))
        except SystemExit as e:
            rc = e.code
        return rc, out.getvalue(), err.getvalue()

    rc, o, _ = cli("set-location", "--library", lf, "rpcs3_auto", "false")
    check(rc == 0 and catalog.read_library(lf)["locations"] == {"rpcs3_auto": False}, "CLI: set-location rpcs3_auto false is written")
    rc, o, _ = cli("set-location", "--library", lf, "library_folders", found, "--add")
    lib = catalog.read_library(lf)
    check(rc == 0 and lib["locations"]["library_folders"] == [os.path.abspath(found)] and "tods" in o
          and by_id(lib["games"], "tods")["state"] == "ready_to_build", "CLI: set-location --add stores the folder and rescans")
    rc, o, _ = cli("set-location", "--library", lf, "library_folders", found, "--add")
    check(catalog.read_library(lf)["locations"]["library_folders"] == [os.path.abspath(found)], "CLI: adding a folder twice keeps one")
    rc, o, _ = cli("override", "--library", lf, "--game", "tods", "--slot", "disc", tc)
    lib = catalog.read_library(lf)
    t = by_id(lib["games"], "tods")
    check(rc == 0 and t["overrides"] == {"disc": os.path.abspath(tc)} and t["files"]["disc"] == tc
          and "override" in o and "ready_to_build" in o, "CLI: override stores the path, rescans and prints the new state")
    check(lib["locations"]["rpcs3_auto"] is False, "CLI: an override keeps the locations block")
    rc, o, _ = cli("override", "--library", lf, "--game", "tods", "--slot", "update", gone)
    t = by_id(catalog.read_library(lf)["games"], "tods")
    check(rc == 0 and t["overrides"]["update"] == gone and "disc" in t["overrides"] and t["state"] == "needs_attention"
          and "needs_attention" in o, "CLI: a second slot is added; a bad one prints needs_attention")
    rc, o, _ = cli("clear-override", "--library", lf, "--game", "tods", "--slot", "update")
    rc, o, _ = cli("clear-override", "--library", lf, "--game", "tods", "--slot", "disc")
    t = by_id(catalog.read_library(lf)["games"], "tods")
    check(rc == 0 and "overrides" not in t and t["files"]["disc"] == td and t["state"] == "ready_to_build",
          "CLI: clear-override returns the slot to detection")
    rc, o, _ = cli("override", "--library", lf, "--game", "rc2", "--slot", "disc", gone)
    check(rc == 0 and by_id(by_id(catalog.read_library(lf)["games"], "collection")["children"], "rc2")["overrides"]["disc"] == gone,
          "CLI: a Collection child can be overridden by id")
    rc, o, _ = cli("set-location", "--library", lf, "library_folders", found, "--remove")
    check(rc == 0 and "library_folders" not in catalog.read_library(lf)["locations"], "CLI: --remove drops the folder (and the empty key)")
    rc, o, _ = cli("set-location", "--library", lf, "build", os.path.join(root, "bld"))
    check(rc == 0 and catalog.read_library(lf)["locations"]["build"] == os.path.abspath(os.path.join(root, "bld")), "CLI: set-location sets a path key")
    rc, o, _ = cli("set-location", "--library", lf, "build", "--reset")
    check(rc == 0 and "build" not in catalog.read_library(lf)["locations"], "CLI: --reset drops the key back to the default")
    before = open(lf, "rb").read()
    rc1, _, e1 = cli("override", "--library", lf, "--game", "nosuch", "--slot", "disc", tc)
    rc2, _, e2 = cli("override", "--library", lf, "--game", "tods", "--slot", "icon", tc)
    rc3, _, e3 = cli("set-location", "--library", lf, "nokey", "x")
    rc4, _, e4 = cli("set-location", "--library", lf, "library_folders", found)
    rc5, _, e5 = cli("set-location", "--library", lf, "build", os.path.join(root, "exdata", "b"))
    check(rc1 == 91 and "nosuch" in e1 and rc2 == 91 and rc3 == 91 and rc4 == 91 and "--add" in e4 and rc5 == 91,
          "CLI: unknown game / slot / key, list key without --add, forbidden path -> exit 91 with a message")
    check(open(lf, "rb").read() == before, "CLI: a refused command leaves library.json untouched")

    # --- launcher preferences: prefs block, no rescan, kept by rescans and other edits
    gen = catalog.read_library(lf)["generated"]
    rc, o, _ = cli("set-pref", "--library", lf, "theme", "dark")
    lib = catalog.read_library(lf)
    check(rc == 0 and lib["prefs"] == {"theme": "dark"} and lib["generated"] == gen, "CLI: set-pref theme dark is written without a rescan")
    rc, o, _ = cli("set-location", "--library", lf, "build", os.path.join(root, "bld"))
    rc2, _, _ = cli("scan", "--library", lf, found)
    check(rc == 0 and rc2 == 0 and catalog.read_library(lf).get("prefs") == {"theme": "dark"}, "CLI: set-location and scan keep the prefs block")
    before = open(lf, "rb").read()
    rc1, _, e1 = cli("set-pref", "--library", lf, "theme", "purple")
    rc2, _, e2 = cli("set-pref", "--library", lf, "theme")
    check(rc1 == 91 and "system, light, dark" in e1 and rc2 == 91 and open(lf, "rb").read() == before,
          "CLI: set-pref with a bad or no value -> exit 91, file untouched")
    rc, o, _ = cli("set-pref", "--library", lf, "theme", "--reset")
    check(rc == 0 and "prefs" not in catalog.read_library(lf), "CLI: set-pref --reset drops the key (and the empty block)")


# ------------------------------------------------------------------------------------------ EBOOT check
def elf64(path, segs, pad=0, tail=b""):
    """A synthetic PPC64 big-endian ELF: segs = [(vaddr, bytes, memsz)] as PT_LOAD, plus one PT_NOTE that is not
    hashed; `pad` bytes between the program headers and the first segment, `tail` after the last (layout only)."""
    phs = [(1, v, d, m) for v, d, m in segs] + [(4, 0, b"note", 4)]
    phoff, n = 64, len(phs)
    off = phoff + 56 * n + pad
    body, table = b"", b""
    for typ, v, d, m in phs:
        table += struct.pack(">IIQQQQQQ", typ, 5, off + len(body), v, v, len(d), m, 0x10)
        body += d
    hdr = (b"\x7fELF" + bytes([2, 2, 1, 0]) + b"\0" * 8 + struct.pack(">HHIQQQIHHHHHH", 2, 21, 1, 0x10000, phoff, 0, 0,
                                                                           64, 56, n, 64, 0, 0))
    wr(path, hdr + table + b"\0" * pad + body + tail)
    return path


def seg_ref(segs):
    import hashlib
    h = hashlib.sha256()
    for v, d, m in segs:
        if not d and not m:
            continue
        h.update(struct.pack(">QQQ", v, len(d), m) + d)
    return h.hexdigest()


def run_eboot(tmp):
    import contextlib
    import hashlib
    import io
    sha = catalog._sha256
    root = os.path.join(tmp, "eb")

    # --- the real table: shared format, numbers only, every title covered
    cat = catalog.load()
    allg = [x for e in cat["games"] for x in [e] + e.get("children", [])]
    recs = [(x["id"], r) for x in allg for r in x.get("eboots", [])]
    hexok = lambda v: v == "" or (isinstance(v, str) and len(v) == 64 and all(c in "0123456789abcdef" for c in v))
    check(all("eboot_sha256" not in x and isinstance(x.get("eboots"), list) and x["eboots"] for x in allg),
          "eboots: every entry and child has a non-empty eboots list (old eboot_sha256 gone)")
    need = {"title_id", "region", "app_ver", "size", "sha256", "status", "self_sha256", "segment_sha256"}
    check(all(need <= set(r) and hexok(r["sha256"]) and hexok(r["self_sha256"]) and hexok(r["segment_sha256"])
              and r["status"] in ("tested", "untested", "unsupported") and (r["size"] is None or isinstance(r["size"], int))
              and (r["sha256"] == "") == (r["size"] is None) and (r["sha256"] == "") == (r["segment_sha256"] == "")
              and r["media"] in ("disc", "update", "digital") for _, r in recs),
          "eboots: shared fields (title_id, region, app_ver, size, sha256, status, self_sha256, segment_sha256), hex hashes")
    ids_of = {x["id"]: set(catalog._flat_ids(x)) for x in allg}
    check(all(r["title_id"] in ids_of[g] for g, r in recs), "eboots: every record's title ID belongs to its game")
    # an encrypted file is per region; one decrypted program may be shared by regions of the same game and version
    # (FFA's US and EU 1.05 updates decrypt to the same bytes, checked 2026-11-17)
    hs = [r["self_sha256"] for _, r in recs if r["self_sha256"]]
    check(len(hs) == len(set(hs)), "eboots: no encrypted hash is listed twice")
    plain = {}
    for g, r in recs:
        if r["sha256"]:
            plain.setdefault(r["sha256"], set()).add((g, r["app_ver"], r["media"]))
    check(all(len(v) == 1 for v in plain.values()),
          "eboots: a decrypted hash listed twice belongs to one game, version and medium (regions sharing a program)")
    upd = [(g, r) for g, r in recs if r["media"] == "update"]
    check(all(catalog._vkey(r["app_ver"]) <= catalog._vkey(by_id(allg, g)["update"]["version"]) for g, r in upd)
          and all(any(r["app_ver"] == x["update"]["version"] for r in x["eboots"] if r["media"] == "update")
                  for x in allg if x.get("update")),
          "eboots: update records are the required update version or an older one the launcher refuses by name")
    check(all(any(r["media"] == "update" and r["sha256"] for r in x["eboots"]) for x in allg if x.get("update")),
          "eboots: every game that needs an update has the update's decrypted hash")
    check(by_id(allg, "tods")["eboots"][0]["status"] == "tested" and "eboots_format" in cat
          and "PT_LOAD" in cat["eboots_format"], "eboots: ToD tested; the format text names the segment hash layout")

    # --- segment hash: the documented layout; the same segments in another file layout give the same value
    segs = [(0x10000, b"\x60\x00\x00\x00" * 64, 256), (0x30000, b"", 0), (0x20000, b"DATA" * 8, 0x400)]   # p_paddr = p_vaddr != p_filesz; the empty PT_LOAD is skipped
    e1 = elf64(os.path.join(root, "seg", "a.elf"), segs)
    e2 = elf64(os.path.join(root, "seg", "b.elf"), segs, pad=48, tail=b"\0" * 100)
    check(catalog.segment_sha256(e1) == seg_ref(segs), "segment_sha256: vaddr, filesz, memsz big-endian + bytes, non-empty PT_LOAD only")
    check(catalog.segment_sha256(e2) == catalog.segment_sha256(e1) and sha(e1) != sha(e2),
          "segment_sha256: same segments, other padding and tail -> same value (whole-file hash differs)")
    check(catalog.segment_sha256(os.path.join(root, "seg", "none.elf")) is None
          and catalog.segment_sha256(wr_ret(os.path.join(root, "seg", "x.bin"), b"SCE\0" + b"\0" * 80)) is None,
          "segment_sha256: missing file or a SELF -> None")

    # --- check_eboot against a synthetic catalogue (no game data): game A needs update 01.20, game B has a disc only
    def mk(name, n):
        return elf64(os.path.join(root, "lib", name), [(0x10000, bytes([n]) * 512, 512)])
    a_disc, a_upd, b_disc, a_eu = mk("a_disc.elf", 1), mk("a_upd.elf", 2), mk("b_disc.elf", 3), mk("a_eu.elf", 4)
    a_self = wr_ret(os.path.join(root, "lib", "a.self"), b"SCE\0" + b"\1" * 200)
    b_self = wr_ret(os.path.join(root, "lib", "b.self"), b"SCE\0" + b"\2" * 200)

    def rec(tid, reg, ver, media, f, self_f=None, status="tested", dv=None):
        return {"title_id": tid, "region": reg, "app_ver": ver, "size": os.path.getsize(f), "sha256": sha(f),
                "status": status, "self_sha256": sha(self_f) if self_f else "",
                "segment_sha256": catalog.segment_sha256(f), "media": media, "file": "EBOOT.BIN", "disc_version": dv}

    def game(gid, title, tids, update, eboots, supported=True):
        return {"id": gid, "title": title, "year": 2000, "order": 1, "readme_state": "x", "supported": supported,
                "title_ids": {"disc": tids, "digital": {}}, "update": update, "exe": gid + ".exe", "estimate": None,
                "igdb": {"game": None, "cover": None, "artwork": None}, "children": [], "build_title": gid,
                "eboots": eboots}
    A = game("aaa", "Game A", {"US": ["BCUS00001"], "EU": ["BCES00001"]}, {"version": "01.20", "title_ids": ["BCUS00001"]},
             [rec("BCUS00001", "US", "01.00", "disc", a_disc, a_self, dv="01.01"),
              rec("BCUS00001", "US", "01.20", "update", a_upd),
              rec("BCES00001", "EU", "01.20", "update", a_eu, status="unsupported")])
    B = game("bbb", "Game B", {"US": ["BCUS00002"]}, None,
             [rec("BCUS00002", "US", "01.00", "disc", b_disc, b_self, status="untested")])
    cat2 = {"schema": 1, "port_version": "0.0.1", "games": [A, B]}
    known = catalog.eboot_index(cat2)

    def ck(entry, path, tid=None):
        return catalog.check_eboot(entry, path, known, tid)
    r = ck(A, a_self)
    check(r["level"] == "fail" and r["tag"] == "Encrypted" and "encrypted EBOOT.BIN from Game A (disc BCUS00001, disc version 01.01)"
          in r["message"] and "decrypted EBOOT.elf" in r["message"] and catalog.DOCS_HINT in r["message"],
          "check: the game's own encrypted EBOOT.BIN is named (disc and version) and refused")
    r = ck(A, wr_ret(os.path.join(root, "lib", "c.self"), b"SCE\0" + b"\3" * 50))
    check(r["level"] == "fail" and r["tag"] == "Encrypted" and r["message"].startswith("This file is still encrypted."),
          "check: an unknown encrypted file is refused as encrypted")
    r = ck(A, b_self)
    check(r["level"] == "fail" and r["tag"] == "Other game" and "Game B" in r["message"], "check: another game's encrypted file")
    r1 = ck(A, wr_ret(os.path.join(root, "lib", "t.elf"), b"hello"))
    r2 = ck(A, elf(os.path.join(root, "lib", "x86.elf"), machine=62))
    check(r1["tag"] == r2["tag"] == "Not a game program" and r1["level"] == r2["level"] == "fail",
          "check: a text file and an x86 ELF are not a PS3 game program")
    r = ck(A, a_upd, "BCUS00001")
    check(r["level"] == "ok" and r["tag"] == "Known build" and "update 01.20 (BCUS00001)" in r["message"]
          and r["match"]["via"] == "sha256", "check: the required update build is known (by its SHA-256)")
    r = ck(A, a_disc, "BCUS00001")
    check(r["level"] == "fail" and r["tag"] == "Wrong version" and "from the disc" in r["message"]
          and "update 01.20" in r["message"], "check: the disc EBOOT where an update is needed -> wrong version")
    lay = elf64(os.path.join(root, "lib", "a_upd_other_layout.elf"), [(0x10000, bytes([2]) * 512, 512)], pad=16, tail=b"x")
    r = ck(A, lay, "BCUS00001")
    check(r["level"] == "ok" and r["match"]["via"] == "segments" and "only the file layout differs" in r["message"],
          "check: another decrypter's layout of a known build is matched by its segments")
    r = ck(A, a_eu, "BCES00001")
    check(r["level"] == "fail" and r["tag"] == "Not supported yet" and "update 01.20 (BCES00001)" in r["message"]
          and "(BCUS00001)" in r["message"], "check: a known but unsupported regional build is refused by name")
    r = ck(A, b_disc)
    check(r["level"] == "fail" and r["tag"] == "Other game" and "Game B" in r["message"], "check: another game's EBOOT.elf")
    unk = mk("unknown.elf", 9)
    r = ck(A, unk, "BCUS00001")
    check(r["level"] == "warn" and r["tag"] == "Unknown build" and r["message"].startswith("Unknown build, may still work.")
          and "modified" not in r["message"].lower() and "BCUS00001" in r["message"],
          "check: an unknown hash is 'Unknown build, may still work', never 'modified'")
    near = elf64(os.path.join(root, "lib", "near.elf"), [(0x10000, bytes([2]) * 511 + b"\7", 512)])
    r = ck(A, near, "BCUS00001")
    check(os.path.getsize(near) == os.path.getsize(a_upd) and r["tag"] == "Unknown build",
          "check: same size as a known build but other bytes -> still unknown build, not modified")
    r = ck(A, a_upd, "BCES00001")
    check(r["level"] == "warn" and r["tag"] == "Other region" and "BCES00001" in r["message"], "check: known build of another region")
    r = ck(B, b_disc)
    check(r["level"] == "ok" and "not been tested" in r["message"], "check: a known untested build says so")
    msgs = [ck(A, p)["message"] for p in (a_self, b_self, a_upd, a_disc, b_disc, unk, lay)]
    check(not any(root in m or os.sep + "lib" in m or "--" in m for m in msgs),
          "check: player messages hold no path and no tool option")
    check(catalog.check_eboot(A, None, known) is None and
          ck(A, os.path.join(root, "lib", "gone.elf"))["tag"] == "Not readable", "check: no file -> None; missing -> not readable")

    # --- scan: the check runs before the first build and sets the state
    lib = os.path.join(root, "scan")
    disc(lib, "A disc", "BCUS00001")
    upd_folder(lib, "A upd", "BCUS00001", "01.20")
    eb = os.path.join(lib, "aaa", "EBOOT.elf")

    def place(src):
        with open(src, "rb") as f:
            wr(eb, f.read())
        return by_id(catalog.scan([lib], catalog=cat2), "aaa")
    r = place(a_upd)
    check(r["state"] == "ready_to_build" and r["eboot_check"]["level"] == "ok", "scan: known update build -> ready to build, check ok")
    r = place(a_disc)
    check(r["state"] == "needs_attention" and r["reason"] == r["eboot_check"]["message"] and r["eboot_check"]["tag"] == "Wrong version",
          "scan: disc EBOOT where the update is needed -> needs attention with the check's message")
    r = place(a_self)
    check(r["state"] == "needs_attention" and r["eboot_check"]["tag"] == "Encrypted" and r["files"]["eboot"] == eb,
          "scan: an encrypted file named EBOOT.elf is found and called encrypted")
    r = place(unk)
    check(r["state"] == "ready_to_build" and r["eboot_check"]["level"] == "warn", "scan: unknown build -> still ready to build, with a warning")
    os.remove(eb)
    wr(os.path.join(lib, "loose", "renamed.elf"), open(a_upd, "rb").read())
    r = by_id(catalog.scan([lib], catalog=cat2), "aaa")
    check(r["files"]["eboot"].endswith("renamed.elf") and r["eboot_check"]["tag"] == "Known build",
          "scan: an EBOOT.elf anywhere is attributed to its game by hash")
    games = catalog.scan([lib], catalog=cat2)
    r = by_id(catalog.scan([lib], with_ov(games, "aaa", eboot=a_self), catalog=cat2), "aaa")
    check(r["state"] == "needs_attention" and r["reason"].startswith("This is the encrypted EBOOT.BIN from Game A")
          and r["suggested"].get("eboot", "").endswith("renamed.elf"),
          "scan: an encrypted override is refused with the check's message, the found EBOOT suggested")

    # --- CLI check-eboot (real catalogue, synthetic files)
    def cli(*args):
        out, err = io.StringIO(), io.StringIO()
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                rc = catalog.main(list(args))
        except SystemExit as e:
            rc = e.code
        return rc, out.getvalue(), err.getvalue()
    rc, o, _ = cli("check-eboot", "--game", "tods", unk)
    check(rc == 0 and o.startswith("WARN [Unknown build] Unknown build, may still work."), "CLI: check-eboot unknown build -> exit 0, WARN")
    rc, o, _ = cli("check-eboot", "--game", "rc2", "--json", a_self)
    check(rc == 90 and json.loads(o)["tag"] == "Encrypted", "CLI: check-eboot on an encrypted file (Collection child) -> exit 90, JSON")
    rc, _, e = cli("check-eboot", "--game", "nosuch", unk)
    check(rc == 91 and "nosuch" in e, "CLI: check-eboot with an unknown game -> exit 91")


def run_digital(tmp):
    """disc + update and digital records side by side in check_eboot; a digital game with its update installed
    over it in the same dev_hdd0/game/<NP ID> folder (HG or GD PARAM.SFO); stage 0 labels. Synthetic files only."""
    sha = catalog._sha256
    root = os.path.join(tmp, "dig")

    def mk(name, n):
        return elf64(os.path.join(root, "lib", name), [(0x10000, bytes([n]) * 512, 512)])
    d_disc, d_upd, d_np_old, wrong = mk("disc.elf", 11), mk("upd.elf", 12), mk("np100.elf", 13), mk("other.elf", 14)

    def rec(tid, reg, ver, media, f, status="tested"):
        return {"title_id": tid, "region": reg, "app_ver": ver, "size": os.path.getsize(f), "sha256": sha(f),
                "status": status, "self_sha256": "", "segment_sha256": catalog.segment_sha256(f), "media": media,
                "file": "EBOOT.BIN", "disc_version": None}
    # game D: disc BCUS00009 + update 01.03, digital NPUA00009 (update 01.03 installs over it in the same folder);
    # the digital patched program is the update's program (same bytes), as Stage 1 expects for an alias record
    D = {"id": "ddd", "title": "Game D", "year": 2000, "order": 1, "readme_state": "x", "supported": True,
         "title_ids": {"disc": {"US": ["BCUS00009"]}, "digital": {"US": ["NPUA00009"], "EU": ["NPEA00009"]}},
         "update": {"version": "01.03", "title_ids": ["BCUS00009", "NPUA00009", "NPEA00009"]}, "exe": "ddd.exe",
         "estimate": None, "igdb": {"game": None, "cover": None, "artwork": None}, "children": [], "build_title": "ddd",
         "eboots": [rec("BCUS00009", "US", "01.00", "disc", d_disc), rec("BCUS00009", "US", "01.03", "update", d_upd),
                    rec("NPUA00009", "US", "01.03", "digital-patched", d_upd),
                    rec("NPUA00009", "US", "01.00", "digital", d_np_old, status="untested")]}
    cat = {"schema": 1, "port_version": "0.0.1", "games": [D]}
    known = catalog.eboot_index(cat)

    # 1. check_eboot: both routes pass with the same program, each named by its own record
    r = catalog.check_eboot(D, d_upd, known, "NPUA00009")
    check(r["level"] == "ok" and r["tag"] == "Known build" and r["match"]["media"] == "digital-patched"
          and "PSN game NPUA00009 with update 01.03" in r["message"],
          "digital: the patched digital EBOOT passes, matched on the record of the player's title ID")
    r = catalog.check_eboot(D, d_upd, known, "BCUS00009")
    check(r["level"] == "ok" and r["match"]["media"] == "update" and "update 01.03 (BCUS00009)" in r["message"],
          "digital: the same program with disc files still matches the disc + update record")
    r = catalog.check_eboot(D, d_np_old, known, "NPUA00009")
    check(r["level"] == "fail" and r["tag"] == "Wrong version" and "from the PSN game" in r["message"]
          and "update 01.03" in r["message"], "digital: the unpatched digital EBOOT (01.00) -> wrong version")
    r = catalog.check_eboot(D, d_disc, known, "NPUA00009")
    check(r["level"] == "fail" and r["tag"] == "Wrong version" and "from the disc" in r["message"],
          "digital: the disc EBOOT with digital files -> still wrong version")
    r = catalog.check_eboot(D, wrong, known, "NPUA00009")
    check(r["level"] == "warn" and r["tag"] == "Unknown build", "digital: negative control, a wrong EBOOT is not accepted as known")
    r = catalog.check_eboot(D, wr_ret(os.path.join(root, "lib", "t.elf"), b"text"), known, "NPUA00009")
    check(r["level"] == "fail", "digital: negative control, a non-program file is refused")
    nover = dict(D, eboots=[dict(D["eboots"][2], app_ver=None)])
    r = catalog.check_eboot(nover, d_upd, catalog.eboot_index({"games": [nover]}), "NPUA00009")
    check(r["level"] == "fail" and r["tag"] == "Wrong version", "digital: a digital record without a version cannot pass the update rule")

    # 2. RPCS3 layout: the update installed over the digital game in dev_hdd0/game/<NP ID>; PARAM.SFO HG or GD
    for cat_ in ("HG", "GD"):
        r3 = os.path.join(root, "rpcs3_" + cat_)
        g = hdd_game(r3, "NPUA00009", cat_, "01.03")
        wr(os.path.join(g, "USRDIR", "EBOOT.elf"), open(d_upd, "rb").read())
        wr(os.path.join(r3, "config", "games.yml"), b"")
        items = catalog.scan_rpcs3(r3, cat)["items"]
        kinds = sorted((i["kind"], i["title_id"], i["version"]) for i in items if i["kind"] != "eboot")
        check(kinds == [("psn", "NPUA00009", "01.03")], f"digital: {cat_} game+update folder is one PSN game at 01.03 {kinds}")
        x = by_id(catalog.scan([], rpcs3=[r3], catalog=cat), "ddd")
        check(x["state"] == "ready_to_build" and x["title_id"] == "NPUA00009" and x["files"]["disc"] == g
              and x["files"]["update"] is None and x["eboot_check"]["match"]["media"] == "digital-patched",
              f"digital: {cat_} updated digital game -> ready to build with its record ({x['state']}: {x['reason']})")
        # the same layout in a plain library folder (a copy of RPCS3's game/<ID>)
        x = by_id(catalog.scan([os.path.join(r3, "dev_hdd0")], catalog=cat), "ddd")
        check(x["state"] == "ready_to_build" and x["title_id"] == "NPUA00009",
              f"digital: {cat_} updated digital game in a library folder -> ready to build ({x['reason']})")
    r3 = os.path.join(root, "rpcs3_old")
    hdd_game(r3, "NPUA00009", "HG", "01.00")
    x = by_id(catalog.scan([], rpcs3=[r3], catalog=cat), "ddd")
    check(x["state"] == "wrong_version" and x["reason"].startswith("Needs update 01.03"),
          "digital: digital game without its update -> Needs update")
    r3 = os.path.join(root, "rpcs3_bc")                 # a disc game's GD folder stays its update, never a base
    hdd_game(r3, "BCUS00009", "GD", "01.03")
    kinds = [(i["kind"], i["title_id"]) for i in catalog.scan_rpcs3(r3, cat)["items"] if i["kind"] != "eboot"]
    check(kinds == [("update_folder", "BCUS00009")], "digital: a disc game's GD folder is still only its update")

    # 3. stage 0: a digital copy without a record is found and labelled, no Build; the disc wins when both are there
    r3 = os.path.join(root, "rpcs3_eu")
    hdd_game(r3, "NPEA00009", "HG", "01.03", elf_too=True)
    x = by_id(catalog.scan([], rpcs3=[r3], catalog=cat), "ddd")
    check(x["state"] == "not_ported" and x.get("digital") and x["title_id"] == "NPEA00009"
          and x["reason"].startswith("Digital copy (NPEA00009): not yet supported.") and "disc with update 01.03" in x["reason"],
          "digital: a digital copy without a record -> not yet supported, with the reason (%s)" % x["reason"])
    lib = os.path.join(root, "both")
    disc(lib, "d disc", "BCUS00009")
    upd_folder(lib, "d upd", "BCUS00009", "01.03")
    wr(os.path.join(lib, "d disc", "EBOOT.elf"), open(d_upd, "rb").read())
    x = by_id(catalog.scan([lib], rpcs3=[r3], catalog=cat), "ddd")
    check(x["state"] == "ready_to_build" and x["title_id"] == "BCUS00009", "digital: disc + update preferred over an unsupported digital copy")
    real = catalog.load()
    rl = os.path.join(root, "real")
    psn(rl, "ffa", "NPUA80642", "01.05")
    psn(rl, "qfb", "NPUA80145")
    psn(rl, "dlhd", "NPUA80646")
    res = catalog.scan([rl], catalog=real)
    f, q, d = by_id(res, "ffa"), by_id(res, "qfb"), by_id(res, "dlhd")
    check(f["state"] == "not_ported" and f["reason"].startswith("Digital copy (NPUA80642): not yet supported. Use the disc "
                                                              "with update 01.05 for now"),
          "stage 0: FFA digital found and labelled not yet supported")
    check(q["state"] == "not_ported" and "Use the disc for now" in q["reason"], "stage 0: QfB digital (no update) says the disc")
    check(d["state"] != "not_ported" or not d.get("digital"), "stage 0: Deadlocked HD (a digital record exists) is not relabelled")
    check(catalog.digital_reason(by_id(real["games"], "a4o"), "BCUS98175") is None
          and catalog.digital_reason(by_id(real["games"], "dlhd"), "NPUA80646") is None
          and catalog.digital_reason(by_id(real["games"], "nexus"), "NPUA80908"),
          "stage 0: digital_reason only for an NP ID without a record")
    pk = pkg(os.path.join(root, "pkgs", "UP0001-NPUA80642_00-FFA0000000000000-A0100-V0100-PE.pkg"),
             "UP0001-NPUA80642_00-FFA0000000000000", 5)
    x = by_id(catalog.scan([os.path.dirname(pk)], catalog=real), "ffa")
    check(x["state"] == "needs_attention" and "Install your digital copy in RPCS3 first" in x["reason"]
          and "decrypt" not in x["reason"].lower(), "stage 0: a game package found -> install it in RPCS3 first")


def run_settings(tmp):
    """Shared and per-game display / control settings (get-settings, set-setting): synthetic files only."""
    import contextlib
    import io
    import re as _re

    def cli(*args):
        out, err = io.StringIO(), io.StringIO()
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                rc = catalog.main(list(args))
        except SystemExit as e:
            rc = e.code
        return rc, out.getvalue(), err.getvalue()

    def rd(p):
        with open(p, "rb") as f:
            return f.read().decode("utf-8")

    data = os.path.join(tmp, "settings-data")
    sh_disp, sh_keys = os.path.join(data, "shared", "display.ini"), os.path.join(data, "shared", "keybinds.ini")
    g_disp, g_keys = os.path.join(data, "tods", "display.ini"), os.path.join(data, "tods", "keybinds.ini")

    # the keys line up with the games' readers (port/rc headers) and the product name with names.py
    root = os.path.join(HERE, "..", "..")
    with open(os.path.join(root, "port", "rc", "rc_keybinds.h"), encoding="utf-8") as f:
        kbh = f.read()
    with open(os.path.join(root, "port", "rc", "rc_display_ini.h"), encoding="utf-8") as f:
        dih = f.read()
    with open(os.path.join(root, "port", "rc", "rc_settings.h"), encoding="utf-8") as f:
        rsh = f.read()
    shared_in = _re.findall(r'"(\w+)"', _re.search(r"rc_kb_shared_inputs\[\] = \{(.*?)\};", kbh, _re.S).group(1))
    shared_mouse = _re.findall(r'"(\w+)"', _re.search(r"rc_kb_shared_mouse\[\] = \{(.*?)\};", kbh, _re.S).group(1))
    disp_keys = _re.findall(r'"(\w+)"', _re.search(r"RC_DINI_SHARED_KEYS\[\] = \{(.*?)\};", dih, _re.S).group(1))
    check(sorted(k.split(".", 1)[1] for k in catalog.SETTINGS if k.startswith("keyboard.")) == sorted(shared_in),
          "settings: keyboard keys = rc_keybinds.h rc_kb_shared_inputs")
    check(sorted(k.split(".", 1)[1] for k in catalog.SETTINGS if k.startswith("mouse.")) == sorted(shared_mouse),
          "settings: mouse keys = rc_keybinds.h rc_kb_shared_mouse")
    check(sorted(k.split(".", 1)[1] for k in catalog.SETTINGS if k.startswith("display.")) == sorted(disp_keys),
          "settings: display keys = rc_display_ini.h RC_DINI_SHARED_KEYS")
    check(f'#define RC_SETTINGS_SHARED_FOLDER "{catalog.SHARED_FOLDER}"' in rsh and
          f'#define RC_INI_SHARED_MARK "{catalog.SHARED_MARK}"' in rsh, "settings: folder name and mark = rc_settings.h")
    import names
    check(catalog.PRODUCT == names.PRODUCT, "settings: product folder name = names.py PRODUCT")
    # key defaults = rc_kb_base_keys (the VK codes in the C table, named as catalog.KEY_NAMES)
    vk = {"W": 0x57, "S": 0x53, "A": 0x41, "D": 0x44, "Up": 0x26, "Down": 0x28, "Left": 0x25, "Right": 0x27,
          "Numpad8": 0x68, "Numpad2": 0x62, "Numpad4": 0x64, "Numpad6": 0x66, "Space": 0x20, "Enter": 0x0D,
          "Escape": 0x1B, "P": 0x50}
    ok = True
    for inp in shared_in:
        m = _re.search(r'\{ "%s", (0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+|0) \}' % inp, kbh)
        want = [int(m.group(1), 16), int(m.group(2), 16)] if m else None
        got = [vk[x] for x in catalog.SETTINGS["keyboard." + inp][2].split(", ")] + [0]
        ok = ok and want is not None and got[:2] == want
    check(ok, "settings: key defaults = rc_kb_base_keys")

    # data folder: portable launcher folder (or one up), else APPDATA\product, else the working folder
    pl = os.path.join(tmp, "inst", "launcher")
    wr(os.path.join(pl, "kz3-install.ini"), b"[install]\nportable = 1\n")
    check(catalog.default_data_dir({"APPDATA": "/x"}, pl) == os.path.abspath(pl), "data folder: portable launcher folder")
    up = os.path.join(tmp, "inst2", "a", "launcher")
    wr(os.path.join(tmp, "inst2", "a", "kz3-install.ini"), b"[Install]\r\nportable=1 ; c\r\n")
    os.makedirs(up, exist_ok=True)
    check(catalog.default_data_dir({}, up) == os.path.abspath(os.path.join(tmp, "inst2", "a")), "data folder: portable one level up")
    np_ = os.path.join(tmp, "inst3")
    wr(os.path.join(np_, "kz3-install.ini"), b"[install]\nportable = 10\n")
    check(catalog.default_data_dir({"APPDATA": "/u/AppData"}, np_) == os.path.join("/u/AppData", "Qwark's Awakening"),
          "data folder: not portable -> APPDATA\\Qwark's Awakening")
    check(catalog.default_data_dir({}, np_) == os.getcwd(), "data folder: no APPDATA -> the working folder")
    try:
        catalog.settings_folder(data, "shared")
        bad = False
    except ValueError:
        bad = True
    check(bad, "a game id 'shared' is refused (it is the shared folder)")

    # empty: nothing set, the defaults listed
    rc, o, _ = cli("get-settings", "--data", data)
    j = json.loads(o)
    check(rc == 0 and j["shared"] == {} and j["games"]["tods"] == {} and "rc2" in j["games"] and
          j["defaults"]["display.mode"] == "windowed" and j["defaults"]["display.scaling"] == "fit",
          "get-settings on an empty folder: nothing set, defaults, every catalogue id")
    check(not os.path.exists(data), "get-settings writes nothing")

    # shared file created with its header; values normalised
    rc, o, _ = cli("set-setting", "--data", data, "--shared", "display.mode", "Borderless")
    check(rc == 0 and json.loads(o)["shared"] == {"display.mode": "borderless"}, "set-setting --shared prints the new state")
    t = rd(sh_disp)
    check(t.startswith("# Display settings of every game") and t.endswith("[display]\nmode = borderless\n"),
          "new shared display.ini: header, [display], the key")
    for k, v, want in (("display.size", "1920 x 1080", "1920x1080"), ("display.vsync", "0", "off"),
                       ("keyboard.cross", "space, f", "Space, F"), ("keyboard.start", "esc, p", "Escape, P"),
                       ("mouse.sensitivity", "4.00", "4"), ("mouse.look", "yes", "on"), ("keyboard.ls_up", "none, i", "none, I"),
                       ("display.upscale", "FSR1", "fsr1"), ("display.upscale_sharpness", "0", "0"),
                       ("display.upscale_sharpness", "0.50", "0.5")):
        rc, o, e = cli("set-setting", "--data", data, "--shared", k, v)
        if want is None:
            check(rc == 91 and "unknown key" in e, f"set-setting {k} {v!r} refused: {e.strip()}")
        else:
            check(rc == 0 and json.loads(o)["shared"][k] == want, f"set-setting {k} {v!r} -> {want!r}")
    for k, v in (("display.mode", "huge"), ("display.size", "10x10"), ("mouse.sensitivity", "-1"),
                 ("keyboard.cross", "A, B, C"), ("display.window_x", "5"), ("keyboard.square", "G"),
                 ("display.upscale", "dlss"), ("display.upscale_sharpness", "2.5"), ("display.upscale_sharpness", "soft")):
        rc, _, e = cli("set-setting", "--data", data, "--shared", k, v)
        check(rc == 91 and e.strip(), f"bad value refused: {k} {v!r} ({e.strip()[:60]})")
    rc, _, e = cli("set-setting", "--data", data, "--shared", "display.mode")
    check(rc == 91 and "VALUE" in e, "set-setting without a value -> exit 91")
    rc, _, e = cli("set-setting", "--data", data, "--game", "nosuch", "display.mode", "fullscreen")
    check(rc == 91 and "nosuch" in e, "set-setting for an unknown game -> exit 91")
    t = rd(sh_keys)
    check(t.startswith("# Key bindings and mouse of every game") and "[keyboard]\ncross = Space, F\nstart = Escape, P\nls_up = none, I\n" in t and
          "[mouse]\nsensitivity = 4\nlook = on\n" in t, "shared keybinds.ini: [keyboard] and [mouse] (%r)" % t[-120:])

    # a game's own file written by the game: foreign keys, comments, other sections, CRLF kept; key replaced in place
    game_d = ("# Display settings of this game\r\n[display]\r\n# mode = windowed | borderless | fullscreen\r\n"
              "mode = windowed\r\nfoo = 1\r\nwindow_x = 100\r\nmode = fullscreen\r\n\r\n[other]\r\nscaling = x\r\n")
    wr(g_disp, game_d.encode())
    rc, o, _ = cli("get-settings", "--data", data, "--game", "tods")
    j = json.loads(o)
    check(rc == 0 and list(j["games"]) == ["tods"] and j["games"]["tods"] == {"display.mode": "windowed"},
          "get-settings --game: display.ini's first line wins (the runtime's reader), other sections not read")
    rc, o, _ = cli("set-setting", "--data", data, "--game", "tods", "display.scaling", "stretch")
    t = rd(g_disp)
    check(rc == 0 and t == game_d.replace("window_x = 100\r\nmode = fullscreen\r\n", "window_x = 100\r\nmode = fullscreen\r\nscaling = stretch\r\n"),
          "per-game set: a missing key appended at the end of [display] with CRLF, everything else byte for byte")
    rc, o, _ = cli("set-setting", "--data", data, "--game", "tods", "display.mode", "borderless")
    t = rd(g_disp)
    check(t.count("\r\nmode = ") == 1 and "\r\nmode = borderless\r\nfoo = 1\r\n" in t and "# mode = windowed | borderless" in t,
          "per-game set: replaced in place, a later duplicate dropped, comments kept")
    # --unset: the line kept as a "# (shared)" comment; the game then reads the shared value; a later set reuses it
    rc, o, _ = cli("set-setting", "--data", data, "--game", "tods", "display.mode", "--unset")
    j, t = json.loads(o), rd(g_disp)
    check(rc == 0 and "display.mode" not in j["games"]["tods"] and "\r\n# (shared) mode = borderless\r\nfoo = 1" in t,
          "--unset: the line marked '# (shared) ', the game's value gone (falls back to shared)")
    rc, o, _ = cli("set-setting", "--data", data, "--game", "tods", "display.mode", "fullscreen")
    t = rd(g_disp)
    check("\r\nmode = fullscreen\r\nfoo = 1" in t and "(shared) mode" not in t, "set after --unset reuses the marked line")
    cli("set-setting", "--data", data, "--game", "acit", "display.mode", "--unset")
    check(not os.path.exists(os.path.join(data, "acit")), "--unset on a game without a file creates nothing")

    # keybinds.ini as the game writes it (aligned, trailing use comments, [mouse] at the end, marked shared lines)
    game_k = ("# Tools of Destruction key bindings.\n\n[keyboard]\nkeys     = positions             # keep this line\n"
              "# (shared) ls_up    = W                     # move forward (left stick up)\n"
              "square   = F, Mouse3             # wrench\n"
              "cross    = Space, Enter          # jump; menu accept\n\n[prompts]\nbuttons  = auto\n\n"
              "[mouse]\n# Mouse look\n# (shared) look             = off\nsensitivity      = 2.5\n")
    wr(g_keys, game_k.encode())
    rc, o, _ = cli("get-settings", "--data", data, "--game", "tods")
    j = json.loads(o)["games"]["tods"]
    check(j.get("keyboard.cross") == "Space, Enter" and j.get("mouse.sensitivity") == "2.5" and "keyboard.ls_up" not in j and
          "mouse.look" not in j and "keyboard.square" not in j, "get-settings: keybinds.ini values, trailing comments cut, marked lines not set")
    cli("set-setting", "--data", data, "--game", "tods", "keyboard.ls_up", "Up")
    cli("set-setting", "--data", data, "--game", "tods", "keyboard.cross", "--unset")
    cli("set-setting", "--data", data, "--game", "tods", "mouse.look", "on")
    t = rd(g_keys)
    check("\nls_up = Up  # move forward (left stick up)\n" in t, "keybinds: set on a marked line keeps its use comment")
    check("\n# (shared) cross    = Space, Enter          # jump; menu accept\n" in t, "keybinds: --unset marks the line as it was")
    check("\n# Mouse look\nlook = on\nsensitivity      = 2.5\n" in t and "square   = F, Mouse3             # wrench\n" in t and
          "[prompts]\nbuttons  = auto\n" in t and "keys     = positions" in t, "keybinds: other lines and sections kept")
    # what the games read: shared, then their own (the launcher's view is the same rule)
    j = json.loads(cli("get-settings", "--data", data)[1])
    eff = lambda g, k: j["games"][g].get(k, j["shared"].get(k, j["defaults"][k]))  # noqa: E731
    check(eff("tods", "display.mode") == "fullscreen" and eff("acit", "display.mode") == "borderless" and
          eff("acit", "display.scaling") == "fit" and eff("tods", "keyboard.cross") == "Space, F",
          "effective values: game key > shared > default")
    # comment / foreign-key edge cases of the edit itself
    check(catalog.ini_edit("x = 1", "display", "mode", "fit") == "x = 1\n\n[display]\nmode = fit\n",
          "ini_edit: a file without the section and without a final newline")
    check(catalog.ini_edit("[display]\nmode = a\n[display]\nmode = b\n", "display", "mode", "c") == "[display]\nmode = c\n[display]\n",
          "ini_edit: one line per key across repeated sections")
    check(catalog.ini_edit("ls_up = W\n", "keyboard", "ls_up", "I", first_section="keyboard") == "ls_up = I\n",
          "ini_edit: keybinds lines before any header are [keyboard]")
    check(catalog.ini_edit("[display]\nmode = a\n", "display", "mode", None) == "[display]\n# (shared) mode = a\n",
          "ini_edit: unset")
    wr(os.path.join(data, "rc1", "display.ini"), b"\xef\xbb\xbf[display]\nmode = fullscreen\n")
    cli("set-setting", "--data", data, "--game", "rc1", "display.vsync", "off")
    check(rd(os.path.join(data, "rc1", "display.ini")) == "\ufeff[display]\nmode = fullscreen\nvsync = off\n",
          "a UTF-8 BOM is read past and kept")
    leftovers = [f for d_, _, fs in os.walk(data) for f in fs if f.endswith(".tmp")]
    check(not leftovers, "no temporary files left behind")


def run_online(tmp):
    """The shared online settings (docs/ONLINE.md): synthetic folders, documentation hosts only."""
    import contextlib
    import io

    def cli(*args):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = catalog.main(list(args))
        return rc, out.getvalue(), err.getvalue()

    d = os.path.join(tmp, "online")
    check(catalog.online_dir({"PS3RECOMP_SHARED_DIR": d, "KZ3_SHARED_DIR": "/x"}) == os.path.abspath(d)
          and catalog.online_dir({"KZ3_SHARED_DIR": d}) == os.path.abspath(d), "online: env overrides, PS3RECOMP first")
    check(catalog.online_dir({"APPDATA": os.path.join(tmp, "ad")}, launcher_dir=os.path.join(tmp, "nope"))
          == os.path.join(tmp, "ad", "PS3Recomp"), "online: %APPDATA%\\PS3Recomp")
    if os.name != "nt":
        check(catalog.online_dir({"XDG_CONFIG_HOME": os.path.join(tmp, "xdg")}, launcher_dir=os.path.join(tmp, "nope"))
              == os.path.join(tmp, "xdg", "ps3recomp"), "online: $XDG_CONFIG_HOME/ps3recomp")
    g = catalog.get_online(d)
    check(g["method"] == "off" and not os.path.exists(d), "online: off by default, reading writes nothing")
    for kw, why in (({"method": "repsn"}, "re-psn without a server"), ({"method": "community"}, "community without a preset"),
                    ({"server": "bad host!"}, "a bad server"), ({"name": "x"}, "a short name"),
                    ({"name": "a b c d"}, "a name with spaces"), ({"server": "192.0.2.1:70000"}, "a port over 65535"),
                    ({"preset": "Bad Name", "address": "192.0.2.2"}, "a preset name with capitals"),
                    ({"active": "none"}, "an active preset that does not exist"), ({"method": "lan"}, "an unknown method")):
        try:
            catalog.set_online(d, **kw)
            check(False, f"online: refused, nothing written: {why}")
        except ValueError:
            check(not os.path.exists(d), f"online: refused, nothing written: {why}")
    g = catalog.set_online(d, server="rpcn.example.invalid", name="Player_1")
    check(g["method"] == "off" and g["repsn"]["server"] == "rpcn.example.invalid" and not g["repsn"]["enabled"],
          "online: server and name saved, still off")
    g = catalog.set_online(d, method="repsn")
    check(g["method"] == "repsn" and g["repsn"]["enabled"], "online: re-psn on")
    g = catalog.set_online(d, preset="lan", address="192.0.2.10:36100", preset_name="Lan_Player")
    g = catalog.set_online(d, active="lan")
    check(g["method"] == "repsn" and g["community"]["active"] == "lan"
          and g["community"]["presets"] == [{"name": "lan", "address": "192.0.2.10:36100", "player_name": "Lan_Player"}],
          "online: a preset added and chosen; the method does not change by itself")
    g = catalog.set_online(d, method="community")
    with open(os.path.join(d, "repsn.ini"), encoding="utf-8") as f:
        rt = f.read()
    with open(os.path.join(d, "community.ini"), encoding="utf-8") as f:
        ct = f.read()
    check(g["method"] == "community" and not g["repsn"]["enabled"] and "enabled = 0" in rt and "enabled = 1" in ct,
          "online: one method at a time (choosing community turns re-psn off in the same save)")
    check(rt.startswith("#") and "Only one online method" in rt and "Port-exclusive features do not work" in ct,
          "online: both files explain themselves")
    with open(os.path.join(d, "repsn.ini"), "a", encoding="utf-8") as f:
        f.write("# my own note\ncomm_id = NPWR00000\nmystery = 1\n")
    g = catalog.set_online(d, method="off")
    with open(os.path.join(d, "repsn.ini"), encoding="utf-8") as f:
        rt = f.read()
    check(g["method"] == "off" and "# my own note" in rt and "mystery = 1" in rt and "comm_id = NPWR00000" in rt
          and g["rejected"] == 1, "online: comments and keys it does not own are kept; unknown keys counted")
    g = catalog.set_online(d, delete_preset="lan")
    check(g["community"]["presets"] == [] and g["community"]["active"] == "", "online: deleting the active preset clears it")
    with open(os.path.join(d, "community.ini"), "wb") as f:
        f.write(b"#" * (catalog.ONLINE_MAX_BYTES + 1))
    try:
        catalog.get_online(d)
        check(False, "online: a file over 64 KB is refused")
    except ValueError:
        check(True, "online: a file over 64 KB is refused")
    os.remove(os.path.join(d, "community.ini"))
    with open(os.path.join(d, "community.ini"), "w", encoding="utf-8") as f:
        f.write("[community]\nenabled = 1\nactive = " + "x" * 600 + "\n")
    check(catalog.get_online(d)["community"]["active"] == "" and catalog.get_online(d)["rejected"] >= 1,
          "online: a line over 512 bytes is not read")
    check(catalog.get_online(d)["method"] == "community", "online: get reports what the files say")
    rc, out, _ = cli("get-online", "--shared-dir", d)
    check(rc == 0 and json.loads(out)["folder"] == os.path.abspath(d), "online CLI: get-online prints JSON")
    rc, _, err = cli("set-online", "--shared-dir", d, "--preset", "x")
    check(rc == 91 and "--address" in err, "online CLI: --preset needs --address")
    rc, out, _ = cli("set-online", "--shared-dir", d, "--method", "off")
    check(rc == 0 and json.loads(out)["method"] == "off", "online CLI: set-online --method off")
    leftovers = [f for d_, _, fs in os.walk(d) for f in fs if f.endswith(".tmp")]
    check(not leftovers, "online: no temporary files left behind")


def run_phase4_scan(tmp):
    """playability fields on every entry an installed update newer than the tested one is a warning."""
    cat = catalog.load()
    root = os.path.join(tmp, "p4")
    disc(root, "a4o_disc", "BCUS98175")
    games = catalog.scan([root])
    flat = [x for y in games for x in [y] + list(y.get("children", []))]
    cflat = {x["id"]: x for y in cat["games"] for x in [y] + list(y.get("children", []))}
    check(all(g.get(k) == cflat[g["id"]].get(k) for g in flat for k in catalog.PLAYABILITY_KEYS)
          and by_id(games, "a4o").get("playability") == "boots" and by_id(games, "a4o").get("playability_note"),
          "every entry carries the catalogue's playability and note (badges.py's fields)")
    check(not by_id(games, "a4o").get("update_check"), "no update, no update warning")
    hdd_game(root, "BCUS98175", "GD", "01.03")
    check(not by_id(catalog.scan([root]), "a4o").get("update_check"), "the tested update gives no warning")
    hdd_game(root, "BCUS98175", "GD", "01.04")
    a = by_id(catalog.scan([root]), "a4o")
    check((a.get("update_check") or {}).get("tag") == "Newer than tested" and "01.04" in a["update_check"]["message"]
          and a["files"].get("update", "").endswith("BCUS98175"),
          "an installed update newer than the tested one is used, with a warning")


def run_unofficial(tmp):
    """ENHANCEMENT: the opt-in "Unofficial (other projects)" entries: off = library.json as before; on = the two known
    entries; pick / clear an exe; the play command line (Windows form; the Linux form is in test_proton)."""
    import io
    import contextlib
    root = os.path.join(tmp, "unoff")
    os.makedirs(root)
    lf = os.path.join(root, "library.json")

    def cli(*args):
        out, err = io.StringIO(), io.StringIO()
        try:
            with patch.object(catalog, "find_rpcs3", return_value=[]), \
                    contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                rc = catalog.main(list(args))
        except SystemExit as e:
            rc = e.code
        return rc, out.getvalue(), err.getvalue()

    known = catalog.unofficial_known()
    check([k["id"] for k in known] == ["unofficial-tods", "unofficial-nexus", "unofficial-acit"]
          and [k["exe_name"] for k in known] == ["tod.exe", "NexusRecomp.exe", "RaCACiT Launcher.exe"]
          and all(k["url"].startswith("https://github.com/") and k["licence"] and k["project"] for k in known),
          "unofficial: data file lists the three known entries with project, url, licence and exe name")
    check(all(re.fullmatch(r"[a-z0-9_-]{1,31}", k["id"]) for k in known), "unofficial: ids are valid game ids for proton.py")
    rc, _, _ = cli("scan", "--library", lf, "--find-rpcs3")
    base = open(lf, "rb").read()
    lib = catalog.read_library(lf)
    check(rc == 0 and "unofficial" not in lib and "unofficial_exes" not in lib, "unofficial: option off -> no entries in library.json")
    cli("set-pref", "--library", lf, "theme", "dark")
    cli("set-pref", "--library", lf, "theme", "--reset")
    check(catalog.read_library(lf).get("games") == lib["games"] and "unofficial" not in catalog.read_library(lf),
          "unofficial: other prefs do not add entries")
    rc, _, e = cli("set-pref", "--library", lf, "unofficial", "maybe")
    check(rc == 91 and "off, on" in e, "unofficial: set-pref accepts only on / off")
    rc, o, _ = cli("set-pref", "--library", lf, "unofficial", "on")
    lib = catalog.read_library(lf)
    u = {x["id"]: x for x in lib.get("unofficial", [])}
    check(rc == 0 and list(u) == ["unofficial-tods", "unofficial-nexus", "unofficial-acit"] and all(x["state"] == "not_set_up" and x["exe"] is None
          and x["reason"] == "Not set up: choose the game's .exe" and x["unofficial"] for x in u.values())
          and [g["id"] for g in lib["games"]] == [g["id"] for g in catalog.read_library(lf)["games"]],
          "unofficial: option on -> the three entries, 'not set up: choose the game's .exe', our games untouched")
    rc, _, _ = cli("scan", "--library", lf, "--find-rpcs3")
    check(rc == 0 and len(catalog.read_library(lf).get("unofficial", [])) == 3 and catalog.read_library(lf)["prefs"] == {"unofficial": "on"},
          "unofficial: a rescan keeps the pref and the entries")
    # pick
    tod = wr_ret(os.path.join(root, "theirs", "tod-recomp-1.3.0", "tod.exe"), b"MZ")
    other = wr_ret(os.path.join(root, "theirs", "nexus", "Other.exe"), b"MZ")
    txt = wr_ret(os.path.join(root, "theirs", "readme.txt"), b"x")
    before = open(lf, "rb").read()
    r1 = cli("unofficial-set", "--library", lf, "--game", "nosuch", tod)
    r2 = cli("unofficial-set", "--library", lf, "--game", "unofficial-tods", os.path.join(root, "nope.exe"))
    r3 = cli("unofficial-set", "--library", lf, "--game", "unofficial-tods", txt)
    r4 = cli("unofficial-set", "--library", lf, "--game", "unofficial-tods", os.path.join(root, "theirs"))
    check(r1[0] == 91 and r2[0] == 91 and r3[0] == 91 and r4[0] == 91 and ".exe" in r3[2] and open(lf, "rb").read() == before,
          "unofficial: unknown id, missing file, non-.exe and a folder are refused, library.json untouched")
    rc, o, _ = cli("unofficial-set", "--library", lf, "--game", "unofficial-tods", tod)
    lib = catalog.read_library(lf)
    t = [x for x in lib["unofficial"] if x["id"] == "unofficial-tods"][0]
    check(rc == 0 and "WARN" not in o and t["state"] == "ready" and t["exe"] == tod and not t["warning"]
          and lib["unofficial_exes"] == {"unofficial-tods": tod}, "unofficial: picking tod.exe makes the card ready, no name warning")
    rc, o, _ = cli("unofficial-set", "--library", lf, "--game", "unofficial-nexus", other)
    n = [x for x in catalog.read_library(lf)["unofficial"] if x["id"] == "unofficial-nexus"][0]
    check(rc == 0 and o.startswith("WARN") and "NexusRecomp.exe" in n["warning"] and n["state"] == "ready",
          "unofficial: a name that differs from the README's is a warning, still allowed")
    cli("scan", "--library", lf, "--find-rpcs3")
    check(catalog.read_library(lf)["unofficial_exes"].get("unofficial-tods") == tod, "unofficial: a rescan keeps the chosen exe")
    # play (Windows form)
    argv, env, cwd = catalog.play_command(catalog.read_library(lf), "unofficial-tods")
    check(argv == [tod] and env == {} and cwd == os.path.dirname(tod), "unofficial: play command = the exe alone, its own folder, no env")
    out = io.StringIO()
    rc = catalog.run_play(lf, "unofficial-tods", out=out, dry_run=True)
    d = json.loads(out.getvalue())
    check(rc == 0 and d == {"argv": [tod], "env": {}, "cwd": os.path.dirname(tod)}, "unofficial: play --dry-run prints that command line")
    # the engine never writes in their folder
    snap = sorted(os.listdir(os.path.dirname(tod)))
    catalog.run_play(lf, "unofficial-tods", out=io.StringIO(), dry_run=True)
    check(sorted(os.listdir(os.path.dirname(tod))) == snap, "unofficial: nothing is written into the other project's folder")
    # missing file
    os.remove(other)
    cli("scan", "--library", lf, "--find-rpcs3")
    n = [x for x in catalog.read_library(lf)["unofficial"] if x["id"] == "unofficial-nexus"][0]
    try:
        catalog.play_command(catalog.read_library(lf), "unofficial-nexus")
        check(False, "unofficial: a removed exe cannot be played")
    except ValueError as ex:
        check(n["state"] == "missing" and ".exe" in str(ex), "unofficial: a removed exe shows as missing and cannot be played")
    # clear
    rc, _, _ = cli("unofficial-clear", "--library", lf, "--game", "unofficial-tods")
    lib = catalog.read_library(lf)
    t = [x for x in lib["unofficial"] if x["id"] == "unofficial-tods"][0]
    check(rc == 0 and t["state"] == "not_set_up" and t["exe"] is None and "unofficial-tods" not in lib["unofficial_exes"],
          "unofficial: clearing forgets the path (the file itself is never touched)")
    check(os.path.isfile(tod), "unofficial: clearing leaves their file alone")
    check(cli("unofficial-clear", "--library", lf, "--game", "nosuch")[0] == 91, "unofficial: clear of an unknown id -> exit 91")
    # off again: entries gone, own games as before, chosen paths remembered
    rc, _, _ = cli("set-pref", "--library", lf, "unofficial", "off")
    lib = catalog.read_library(lf)
    check(rc == 0 and "unofficial" not in lib and lib["prefs"] == {"unofficial": "off"}, "unofficial: switching off removes the entries again")
    try:
        catalog.play_command(lib, "unofficial-tods")
        check(False, "unofficial: option off -> not playable by id")
    except ValueError as ex:
        check("Unknown game id" in str(ex), "unofficial: option off -> an unofficial id is unknown to play")
    # our own cards: the same games list with the option on or off
    cli("set-pref", "--library", lf, "unofficial", "--reset")
    cli("unofficial-clear", "--library", lf, "--game", "unofficial-nexus")
    check(json.loads(json.dumps(catalog.read_library(lf)["games"])) == json.loads(base)["games"]
          and set(catalog.read_library(lf)) == set(json.loads(base)), "unofficial: after reset, library.json has the same keys and games as before")


# ------------------------------------------------------------------------------------------ Collection chosen by hand
def run_collection_choice(tmp):
    """Issue #52: files chosen on the Collection entry (the launcher's Add drawer and Files page act on it) reach the
    games inside it; a program chosen there goes to the game whose hash it matches; the build's REASON and the
    Collection's reason name what each game is missing. Synthetic catalogue hashes (deep copy of the real catalogue,
    the games' `eboots` sha256 replaced by those of fixture ELFs); no game data."""
    import contextlib
    import copy
    root = os.path.join(tmp, "colpick")
    picked = disc(os.path.join(root, "elsewhere"), "col_disc", "BCUS98282")     # never scanned: only chosen by hand
    iso = os.path.join(root, "elsewhere", "col.iso")
    iso_with_sfo(iso, "BCUS98282")
    progs = {gid: elf64(os.path.join(root, "progs", gid + ".elf"), [(0x10000, bytes([n]) * 512, 512)])
             for n, gid in enumerate(("collection", "rc1", "rc2", "rc3", "other"), 1)}
    cat2 = copy.deepcopy(catalog.load())
    col_e = by_id(cat2["games"], "collection")
    for x in [col_e] + col_e["children"]:
        x["eboots"][0].update(sha256=catalog._sha256(progs[x["id"]]), segment_sha256="", self_sha256="")

    def lib_with(ov, kid_ov=None):
        lib = catalog.make_library(catalog.scan([], None, cat2), cat2)
        col = by_id(lib["games"], "collection")
        col["overrides"] = dict(ov)
        for gid, o in (kid_ov or {}).items():
            by_id(col["children"], gid)["overrides"] = dict(o)
        return lib

    def col_of(lib):
        return guard(lambda: by_id(catalog.scan([], lib, cat2), "collection"), {"state": "?", "reason": "", "children": []})

    # a disc folder chosen on the Collection: every game inside resolves its disc from it
    c = col_of(lib_with({"disc": picked}))
    kids = {k["id"]: k for k in c["children"]}
    check(len(kids) == 3 and all(k["files"]["disc"] == os.path.abspath(picked) and k["state"] == "needs_attention"
                                 and k["reason"] == k["id"].upper() + ".ppu.elf missing" for k in kids.values()),
          "Collection pick: a disc folder chosen on the Collection is used by rc1, rc2 and rc3")
    check(all("overrides" not in k and (k.get("inherited") or {}).get("disc") == os.path.abspath(picked)
              and (k.get("sources") or {}).get("disc") == "override" for k in kids.values()),
          "Collection pick: the games inside keep it as inherited, not as their own override")
    check(c["state"] == "needs_attention" and "Ratchet & Clank 1: decrypted program not found." in c["reason"]
          and "Ratchet & Clank 2: decrypted program not found." in c["reason"]
          and "Ratchet & Clank 3: decrypted program not found." in c["reason"],
          "Collection pick: the Collection's reason names what each game is missing")
    # the build refuses with the per-game reason (no generic line), and nothing is started
    lf = os.path.join(root, "a", "library.json")
    lib = catalog.make_library(catalog.scan([], lib_with({"disc": picked}), cat2), cat2)
    catalog.write_library(lf, lib)
    out = io.StringIO()
    rc = guard(lambda: catalog.run_build(lf, "collection", out=out, firstrun=os.path.join(root, "no_firstrun.py")))
    check(rc == 2 and "REASON Ratchet & Clank 1: decrypted program not found. Ratchet & Clank 2: decrypted program not found." in out.getvalue()
          and "No game inside" not in out.getvalue() and "GAME id=" not in out.getvalue(),
          "Collection pick: build --game collection says what each game is missing and starts nothing")
    check(catalog.build_targets(lib, "collection") == [], "Collection pick: no game inside is a build target without its program")

    # a disc ISO chosen on the Collection
    c = col_of(lib_with({"disc": iso}))
    check(len(c["children"]) == 3 and all(k["files"]["disc"] == os.path.abspath(iso) and k["title_id"] == "BCUS98282"
                                          for k in c["children"]),
          "Collection pick: a disc ISO chosen on the Collection is used by every game inside")

    # a game's program chosen on the Collection goes to that game, by hash
    c = col_of(lib_with({"disc": picked, "eboot": progs["rc2"]}))
    kids = {k["id"]: k for k in c["children"]}
    check(kids.get("rc2", {}).get("state") == "ready_to_build" and kids["rc2"]["files"]["eboot"] == os.path.abspath(progs["rc2"])
          and kids["rc2"]["eboot_check"]["match"]["game"] == "rc2"
          and kids["rc1"]["state"] == kids["rc3"]["state"] == "needs_attention" and not kids["rc1"]["files"]["eboot"],
          "Collection pick: RC2's program chosen on the Collection goes to rc2 only (matched by hash)")
    check(c["state"] == "ready_to_build" and catalog.build_targets({"games": [c]}, "collection") == ["rc2"],
          "Collection pick: the Collection then builds rc2 (the one game that can be built)")
    # one that matches none of its games, or the Collection's own menu program, is named on the Collection
    c = col_of(lib_with({"disc": picked, "eboot": progs["other"]}))
    check(c["state"] == "needs_attention" and "none of the Collection's games" in c["reason"]
          and "Ratchet & Clank 1, Ratchet & Clank 2 and Ratchet & Clank 3" in c["reason"]
          and all(not k["files"]["eboot"] for k in c["children"]),
          "Collection pick: a program matching none of its games is reported on the Collection, given to no game")
    c = col_of(lib_with({"disc": picked, "eboot": progs["collection"]}))
    check(c["state"] == "needs_attention" and "Collection's menu" in c["reason"],
          "Collection pick: the Collection's menu program is named as the menu, not a game")

    # a game's own choice wins; clearing the Collection's choice leaves nothing behind
    gone = os.path.join(root, "gone")
    c = col_of(lib_with({"disc": picked}, {"rc1": {"disc": gone}}))
    kids = {k["id"]: k for k in c["children"]}
    check(kids.get("rc1", {}).get("overrides") == {"disc": gone} and kids["rc1"]["state"] == "needs_attention"
          and "missing" in kids["rc1"]["reason"] and kids["rc2"]["files"]["disc"] == os.path.abspath(picked),
          "Collection pick: a game's own override wins over the Collection's")
    again = catalog.make_library(catalog.scan([], lib_with({"disc": picked}), cat2), cat2)
    by_id(again["games"], "collection").pop("overrides", None)
    c = col_of(again)
    check(c["state"] == "not_added" and all(k["state"] == "not_added" and not k.get("inherited") for k in c["children"]),
          "Collection pick: clearing the Collection's choice returns its games to detection")

    # the same through the CLI the launcher calls (real catalogue)
    lf2 = os.path.join(root, "cli", "library.json")
    o = io.StringIO()
    with contextlib.redirect_stdout(o), contextlib.redirect_stderr(io.StringIO()):
        rc = catalog.main(["override", "--library", lf2, "--game", "collection", "--slot", "disc", picked])
    col = by_id(catalog.read_library(lf2)["games"], "collection")
    check(rc == 0 and [k["state"] for k in col["children"]] == ["needs_attention"] * 3
          and all(k["files"]["disc"] == os.path.abspath(picked) for k in col["children"])
          and col["reason"].startswith("Ratchet & Clank 1: decrypted program not found."),
          "Collection pick: CLI override --game collection --slot disc reaches rc1..rc3")

    # programs chosen in turn on the Collection's one EBOOT slot: each one becomes its own game's choice
    def cli(*args):
        with patch.object(catalog, "load", return_value=cat2), contextlib.redirect_stdout(io.StringIO()), \
                contextlib.redirect_stderr(io.StringIO()):
            return guard(lambda: catalog.main(list(args)))
    for gid in ("rc1", "rc3"):
        cli("override", "--library", lf2, "--game", "collection", "--slot", "eboot", progs[gid])
    lib = catalog.read_library(lf2)
    col = by_id(lib["games"], "collection")
    kids = {k["id"]: k for k in col["children"]}
    check("eboot" not in (col.get("overrides") or {}) and (kids["rc1"].get("overrides") or {}).get("eboot") == progs["rc1"]
          and (kids["rc3"].get("overrides") or {}).get("eboot") == progs["rc3"] and "eboot" not in (kids["rc2"].get("overrides") or {}),
          "Collection pick: RC1 then RC3 chosen on the Collection each become that game's own program")
    check(kids["rc1"]["state"] == kids["rc3"]["state"] == "ready_to_build" and col["state"] == "ready_to_build"
          and catalog.build_targets(lib, "collection") == ["rc1", "rc3"],
          "Collection pick: the Collection then builds rc1 and rc3; rc2 still needs its program")
    cli("override", "--library", lf2, "--game", "collection", "--slot", "eboot", progs["other"])
    col = by_id(catalog.read_library(lf2)["games"], "collection")
    check((col.get("overrides") or {}).get("eboot") == progs["other"] and col["state"] == "needs_attention"
          and "none of the Collection's games" in col["reason"],
          "Collection pick: a program matching no game stays on the Collection and is named there")
    cli("clear-override", "--library", lf2, "--game", "collection", "--slot", "eboot")
    col = by_id(catalog.read_library(lf2)["games"], "collection")
    check("eboot" not in (col.get("overrides") or {}) and all("eboot" not in (k.get("overrides") or {}) for k in col["children"]),
          "Collection pick: clearing the Collection's program clears its games' programs too")


def wr_ret(path, data):
    wr(path, data)
    return path


if __name__ == "__main__":
    sys.exit(main())
