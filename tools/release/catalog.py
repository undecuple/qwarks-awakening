#!/usr/bin/env python3
"""Game catalogue and detection: the first part of the shared setup engine (launcher-plan.md phase 1).

Python 3.8+, standard library only, runs on Windows and Linux. Reads only clear header fields; decrypts nothing and
ships no keys. The ISO9660 reader follows the idea of the Killzone 3 sibling port's tools/release/iso9660.py (MIT, same
owner) but is written fresh: it prefers the Joliet tree (the primary tree's names are 8.3 and wrong), reads
multi-extent files, and reads files in place.

    catalog.py scan [DIR...] [--library FILE] [--json] [--depth N] [--rpcs3 FOLDER]... [--find-rpcs3]
With --library the file is read for build records (built games) and rewritten atomically with the new scan.
Shared use: supply data/titles/catalog.json with game entries, title IDs, required versions and known EBOOT hashes.
Call scan with that catalogue (load(path) for a custom location), search folders and optional RPCS3 folders or find=True.
    catalog.py override --library FILE --game ID --slot disc|update|eboot|saves PATH
    catalog.py clear-override --library FILE --game ID --slot SLOT
    catalog.py set-location --library FILE KEY [VALUE] [--add|--remove|--reset]
    catalog.py set-pref --library FILE KEY [VALUE|--reset]
    catalog.py check-eboot --game ID [--title-id ID] [--json] FILE
    catalog.py get-settings [--data DIR] [--game ID]
    catalog.py set-setting [--data DIR] (--game ID | --shared) KEY [VALUE] [--unset]

EBOOT check (check_eboot, run by every scan on the EBOOT a game would build from, and on an EBOOT override): an
encrypted SELF, not a PS3 program, another game's file or the wrong version is a failure (needs_attention with a plain
message); a known build is ok; an unknown hash with no known code segments is "Unknown build, may still work" (a
warning: the whole-file hash can depend on the program that made the file). Library entries gain `eboot_check`
{level, tag, message, sha256, size, match}. Known builds: catalog.json `eboots`.

Launcher preferences live in library.json's top-level `prefs` block, kept across rescans like `locations`;
`set-pref` changes one and rewrites the file without a rescan. Keys and values: PREFS below (theme: system, light or
dark; absent = system; debug_info off|on: `build` writes split debug information next to the exe; update_check
off|on: the launcher's opt-in check for new releases, which kit.py makes; this file never connects anywhere;
interface_size normal|small|large: the launcher's interface size, 1.0 / 0.85 / 1.25 times the desktop's own display
scale; absent = normal).

Launcher phase 4 (D30-): every entry carries its catalogue playability (`playability`, `playability_note`,
`playability_checked`, `badge_name`: the disclaimer shown beside Build, the same source as badges.py). A build record
carries `inputs` (build_inputs: the port's code for that game, the patch set and the EBOOT hash): a built game is
port_updated ("Update available: rebuild") only when its inputs changed, never for a new release alone. A title update
found as an installed folder (<...>/game/<TITLE_ID>) is layered read-only under the game's writable dev_hdd0 at Play
(PS3_HDD0_LOWER, patch 7014), as the console reads it; an update newer than the tested one is a warning
(`update_check`). The launcher never downloads updates.

Online settings (docs/ONLINE.md): get-online / set-online read and write the shared repsn.ini and
community.ini in the PS3Recomp folder (one method at a time; temp file, fsync, atomic replace; unknown keys and comments
kept). No game reads them yet.

    catalog.py get-online [--shared-dir DIR]
    catalog.py set-online [--shared-dir DIR] [--method off|repsn|community] [--server HOST[:PORT]] [--name NAME]
                          [--preset NAME --address HOST[:PORT] [--preset-name NAME]] [--delete-preset NAME]
                          [--active NAME]

Game settings (launcher-plan.md "Shared display and control settings"): get-settings prints, as JSON, the settable
display and control keys (SETTINGS) of the shared files (<data>/shared/display.ini, keybinds.ini) and of every game's
own files (<data>/<game id>/), with their defaults; set-setting changes one key in the shared file (--shared) or in one
game's file (--game ID), or with --unset leaves it to the shared file (per game) or the default (shared), then prints
the same JSON. Read-modify-write: comments, other keys and sections are kept. The games read shared, then their own.

Locations (launcher-plan.md "Locations"): detection is the default, every location can be set by hand. library.json
keeps per game `overrides` {disc, update, eboot, saves} and a top-level `locations` {library_folders, excluded,
rpcs3_folders, rpcs3_auto, build, saves, logs, art_cache}; absent key = detection / default. An override wins over
anything found, is checked like a found item, and when it is missing or wrong the game is needs_attention with the
reason and the found candidate in `suggested`; a found item never replaces it silently. On the Collection entry (issue #52)
its disc and update overrides are used by every game inside that has none of its own (`inherited` on the game, never
stored in its `overrides`); an EBOOT override there goes to the game whose catalogue hash it matches (`override`
stores it on that game; a match for no game is the Collection's needs_attention), and the Collection's reason names
what each game is missing ('Ratchet & Clank 2: decrypted program not found.').

    load()                      the catalogue (data/titles/catalog.json)
    read_param_sfo(data)        PARAM.SFO bytes -> {TITLE_ID, APP_VER, VERSION, CATEGORY, TITLE, ...}
    sfo_from_folder / sfo_from_iso / pkg_header
    scan(paths, library=None, rpcs3=None)   -> list of per-entry dicts in library.json shape (overrides and locations
                                with the prior library applied)
    find_rpcs3 / scan_rpcs3     the "Coming from RPCS3" source (read-only; licence files, firmware, caches never touched)
    import_save(src, dest_root) opt-in copy of one RPCS3 save folder (never a move, never an overwrite)
    read_library / write_library
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import threading
import traceback

STARTUP_FAILURE = 90
BAD_OPTIONS = 91
GAME_FAILURE = 92


class LauncherArgumentParser(argparse.ArgumentParser):
    def exit(self, status=0, message=None):
        super().exit(BAD_OPTIONS if status else 0, message)


def tool_status(rc):
    """Translate the older exit codes of build and setup tools, which never run a game."""
    return {1: STARTUP_FAILURE, 2: BAD_OPTIONS}.get(rc, rc)


def game_status(gid, rc, result_out=None):
    """Send the wait result on the engine's result stream, then choose its process status."""
    kind = "signal" if rc < 0 else "exit"
    if result_out is not None:
        print(f"GAME_RESULT game={gid} kind={kind} code={abs(rc)}", file=result_out, flush=True)
    if rc < 0 or rc in (STARTUP_FAILURE, BAD_OPTIONS) or (sys.platform != "win32" and rc > 255):
        return GAME_FAILURE
    return rc


def launcher_cli(main):
    try:
        rc = main()
    except Exception:
        traceback.print_exc()
        return STARTUP_FAILURE
    # Popen reports an unsigned Windows exit status; sys.exit takes a signed int.
    if sys.platform == "win32" and 0x80000000 <= rc <= 0xffffffff:
        return rc - 0x100000000
    return rc

HERE = os.path.dirname(os.path.abspath(__file__))
CATALOG_PATH = os.path.join(HERE, "..", "..", "data", "titles", "catalog.json")
UNOFFICIAL_PATH = os.path.join(HERE, "..", "..", "data", "titles", "unofficial.json")
SECTOR = 2048
DEFAULT_DEPTH = 4
STATES = ("not_added", "wrong_version", "not_ported", "ready_to_build", "building", "built", "port_updated",
          "needs_attention")
SFO_KEYS = ("TITLE_ID", "APP_VER", "VERSION", "CATEGORY", "TITLE")
OVERRIDE_SLOTS = ("disc", "update", "eboot", "saves")
LOCATION_LISTS = ("library_folders", "excluded", "rpcs3_folders")
LOCATION_PATHS = ("build", "saves", "logs", "art_cache")
LOCATION_KEYS = LOCATION_LISTS + ("rpcs3_auto",) + LOCATION_PATHS
PREFS = {"theme": ("system", "light", "dark"),   # launcher preferences: key -> allowed values (first = default)
         "interface_size": ("normal", "small", "large"),   # the launcher's UI size, times the display's own scale
         "debug_info": ("off", "on"), "update_check": ("off", "on"),
         "unofficial": ("off", "on")}   # ENHANCEMENT: show other projects' recompiled games (launch only)
PLAYABILITY_KEYS = ("playability", "playability_note", "playability_checked", "badge_name")
# PARAM.SFO categories a folder may be: disc game (DG), installed game (HG), game update (GD); None = no CATEGORY key.
FOLDER_CATEGORIES = ("DG", "HG", "GD", None)


def load(path=None):
    with open(path or CATALOG_PATH, encoding="utf-8") as f:
        return json.load(f)


def _untested_ids(entry):
    """Title IDs of releases the port recognises but has never been built or run with: the entry's optional
    "untested_title_ids" (same shape as "title_ids": {"disc": {region: [ids]}, "digital": {...}})."""
    return [i for m in (entry.get("untested_title_ids") or {}).values() for v in m.values() for i in v]


def _tested_ids(entry):
    return [i for m in entry["title_ids"].values() for v in m.values() for i in v]


def _flat_ids(entry):
    """Every title ID the entry recognises: the tested ones, then the untested ones."""
    return _tested_ids(entry) + _untested_ids(entry)


def validate_untested_ids(cat):
    """Problems with the catalogue's "untested_title_ids" (empty list = fine): same shape as title_ids, only disc/digital,
    IDs like BCUS98127 / NPEA00385, none repeated within an entry, none also in the entry's tested title_ids, and
    no untested ID that another top-level game lists as tested (children share their parent's IDs by design)."""
    bad, tested_of = [], {}
    for e in cat["games"]:
        for g in [e] + list(e.get("children", [])):
            tested_of[g["id"]] = set(_tested_ids(g))
    for e in cat["games"]:
        for g in [e] + list(e.get("children", [])):
            t = g.get("untested_title_ids")
            if t is None:
                continue
            if not isinstance(t, dict) or set(t) - {"disc", "digital"}:
                bad.append(f"{g['id']}: untested_title_ids must map disc/digital")
                continue
            ids = _untested_ids(g)
            for i in ids:
                if not re.fullmatch(r"(BC|NP)[A-Z]{2}\d{5}", i):
                    bad.append(f"{g['id']}: {i} is not a title ID")
                if i in tested_of[g["id"]]:
                    bad.append(f"{g['id']}: {i} is both tested and untested")
                if ids.count(i) > 1:
                    bad.append(f"{g['id']}: {i} is listed twice")
                for o, tids in tested_of.items():
                    if o != g["id"] and i in tids and o not in {c["id"] for c in e.get("children", [])} | {e["id"]}:
                        bad.append(f"{g['id']}: {i} is a tested ID of {o}")
    return sorted(set(bad))


def untested_reason(entry, title_id):
    """The plain reason for a copy whose title ID is only recognised (None for a tested or unknown ID)."""
    if title_id not in _untested_ids(entry) or title_id in _tested_ids(entry):
        return None
    return (f"Recognised, not tested: {title_id} is a known release of {entry['title']}, but the port has not been "
            "built or run with it, so Build is not offered for it.")


# ------------------------------------------------------------------------------------------------ PARAM.SFO
def read_param_sfo(data):
    """PARAM.SFO bytes -> dict of all entries (str or int). Raises ValueError when it is not a PARAM.SFO."""
    if len(data) < 20 or data[:4] != b"\0PSF":
        raise ValueError("not a PARAM.SFO")
    _ver, kt, dt, n = struct.unpack_from("<IIII", data, 4)
    if 20 + 16 * n > len(data) or kt > len(data) or dt > len(data):
        raise ValueError("PARAM.SFO is truncated")
    out = {}
    for i in range(n):
        ko, fmt, ln, _mx, do = struct.unpack_from("<HHIII", data, 20 + 16 * i)
        ke = data.find(b"\0", kt + ko)
        key = data[kt + ko:ke if ke >= 0 else len(data)].decode("ascii", "replace")
        raw = data[dt + do:dt + do + ln]
        if fmt == 0x0404:
            out[key] = struct.unpack_from("<I", raw.ljust(4, b"\0"))[0]
        else:
            out[key] = raw.split(b"\0", 1)[0].decode("utf-8", "replace")
    return out


def _pick(sfo):
    return {k: sfo.get(k) for k in SFO_KEYS}


def sfo_from_folder(path, allowed=None):
    """A disc folder (PS3_GAME/PARAM.SFO), a PS3_GAME folder or a PSN folder (PARAM.SFO) -> (kind, sfo dict, root)
    or None. kind is 'disc' or 'psn'."""
    for rel, kind in ((("PS3_GAME", "PARAM.SFO"), "disc"), (("PARAM.SFO",), "psn")):
        p = _ci_path(path, rel, allowed)
        if p and os.path.isfile(p):
            try:
                with open(p, "rb") as f:
                    return kind, _pick(read_param_sfo(f.read(1 << 20))), p
            except (OSError, ValueError):
                return None
    return None


def folder_kind(kind, path, sfo):
    """The kind of a folder that holds PARAM.SFO itself (sfo_from_folder's 'psn'): a disc game (CATEGORY "DG") is the
    disc's PS3_GAME folder whatever the folder is called (players copy or rename it: "BCUS98127", "Ratchet ToD", ...),
    and so is a folder named PS3_GAME. An update ("GD") or an installed game ("HG") keeps 'psn'. The port reads such a
    folder as the disc: PS3_VFS_ROOT names it, the runtime's sys_fs/cellFs PS3_GAME fallback drops the missing
    PS3_GAME level and main.cpp reads its own PARAM.SFO."""
    if kind == "psn" and (os.path.basename(path.rstrip("/\\")).upper() == "PS3_GAME" or sfo.get("CATEGORY") == "DG"):
        return "disc"
    return kind


def folder_gap(root, allowed=None):
    """What a game or update folder lacks to be usable -> text or None. A folder holding only PARAM.SFO (a copy that
    stopped early, or only the metadata) must not pass: the game's files are USRDIR/EBOOT.BIN and what sits beside it.
    ASSUMPTION: every installed game and update folder carries USRDIR/EBOOT.BIN (RPCS3 installs and discs do)."""
    usr = _ci_path(root, ("USRDIR",), allowed)
    if not usr or not os.path.isdir(usr):
        return "USRDIR"
    eboot = _ci_path(usr, ("EBOOT.BIN",), allowed)
    if not eboot or not os.path.isfile(eboot):
        return "USRDIR/EBOOT.BIN"
    return None


def game_folder_problem(it):
    """A discovered disc / installed-game folder item -> the player's reason when it is incomplete, else None."""
    gap = it.get("gap")
    if not gap:
        return None
    where = "its PS3_GAME folder" if it.get("kind") == "disc" and not it.get("flat") else "the folder"
    return (f"The game folder is incomplete: {gap} is missing from {where}. Copy the whole game folder "
            "(not only PARAM.SFO).")


def update_problem(path):
    """The update the player gave (an installed update folder or a PKG) -> the reason it cannot be used, else None.
    A usable one is a complete folder named <...>/game/<TITLE_ID> (update_lower): any other would run the game
    half-updated, so it is refused with a reason instead of a log line."""
    if not path or not os.path.exists(path):
        return "The update is not there any more. Choose it again in Game files."
    if not os.path.isdir(path):
        return ("The update is a PKG file, which is encrypted and cannot be used. Give the installed update folder "
                "(game/<title ID> from RPCS3's dev_hdd0) instead.")
    gap = folder_gap(path)
    if gap:
        return (f"The update folder is incomplete: {gap} is missing. Copy the whole installed update folder "
                "(game/<title ID>), not only PARAM.SFO.")
    if update_lower({"files": {"update": path}}) is None:
        return ("The update folder must be named after the title ID inside a folder named game (as in RPCS3's "
                "dev_hdd0/game/<title ID>); anywhere else the game would run half-updated.")
    return None


def _ci_path(base, parts, allowed=None):
    cur = base
    if allowed and not allowed(cur):
        return None
    for part in parts:
        try:
            names = os.listdir(cur)
        except OSError:
            return None
        hit = part if part in names else next((n for n in names if n.lower() == part.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
        if allowed and not allowed(cur):
            return None
    return cur


# ------------------------------------------------------------------------------------------------ ISO 9660
class IsoError(Exception):
    pass


def _b32(b, o):
    return struct.unpack_from("<I", b, o)[0]


class Iso:
    """Read-only ISO9660 reader; the Joliet tree is used when it exists."""

    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        try:
            self.f.seek(0, os.SEEK_END)
            self.size = self.f.tell()
            self._clear_regions = self._region_table()
            self._open()
            self.encrypted = bool(self._clear_regions) and not self._payload_is_clear()
        except BaseException:
            self.f.close()
            raise

    def close(self):
        self.f.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def _raw(self, off, n):
        if off < 0 or n < 0 or off + n > self.size:
            raise IsoError("the image is truncated")
        self.f.seek(off)
        b = self.f.read(n)
        if len(b) != n:
            raise IsoError("the image is truncated")
        return b

    def _region_table(self):
        """PS3 raw images start with clear-region pairs. Decrypted images can retain this table."""
        if self.size < SECTOR:
            return ()
        h = self._raw(0, SECTOR)
        n = struct.unpack_from(">I", h, 0)[0]
        if not 1 <= n <= 200 or 8 + 8 * n > SECTOR:
            return ()
        v = [struct.unpack_from(">I", h, 8 + 4 * i)[0] for i in range(2 * n)]
        if v[0] != 0 or not all(a <= b for a, b in zip(v, v[1:])) or v[-1] <= 16:
            return ()
        return tuple(zip(v[::2], v[1::2]))

    def _payload_is_clear(self):
        """A clear SELF in a nominally encrypted sector identifies an in-place-decrypted image."""
        eboot = self.lookup("PS3_GAME/USRDIR/EBOOT.BIN")
        if eboot is None or eboot[0] or not eboot[1]:
            return False
        lba = eboot[1][0][0]
        if any(start <= lba <= end for start, end in self._clear_regions):
            return False
        magic = self._raw(lba * SECTOR, 4)
        return magic in (b"SCE\0", b"\x7fELF")

    def _open(self):
        pvd = jol = None
        for sec in range(16, 40):
            if (sec + 1) * SECTOR > self.size:
                break
            d = self._raw(sec * SECTOR, SECTOR)
            if d[1:6] != b"CD001" or d[0] == 255:
                break
            if d[0] == 1 and pvd is None:
                pvd = d
            elif d[0] == 2 and d[88:91] in (b"%/@", b"%/C", b"%/E") and jol is None:
                jol = d
        if pvd is None:
            raise IsoError("not an ISO image")
        self.joliet = jol is not None
        vd = jol if jol is not None else pvd
        self.root = (_b32(vd, 158), _b32(vd, 166))

    def _dir(self, lba, size):
        data = self._raw(lba * SECTOR, size)
        out, p, pend = [], 0, None
        while p < size:
            ln = data[p]
            if ln == 0:
                p = (p // SECTOR + 1) * SECTOR
                continue
            if ln < 34 or p + ln > size:
                raise IsoError("a directory record is damaged")
            flags, nl = data[p + 25], data[p + 32]
            raw = data[p + 33:p + 33 + nl]
            elba, esize = _b32(data, p + 2), _b32(data, p + 10)
            p += ln
            if raw in (b"\0", b"\1"):
                continue
            name = raw.decode("utf-16-be", "replace") if self.joliet else raw.decode("latin-1")
            name = re.sub(r";\d+$", "", name)
            if name.endswith(".") and len(name) > 1:
                name = name[:-1]
            if pend and pend[0] == name:
                pend[2].append((elba, esize))
                ext = pend
            else:
                ext = (name, bool(flags & 2), [(elba, esize)])
            if flags & 0x80:                       # more extents of this file follow
                pend = ext
                continue
            pend = None
            out.append(ext)
        return out

    def lookup(self, path):
        """-> (is_dir, [(lba, size) extents]) or None."""
        cur = (True, [self.root])
        for part in [p for p in path.replace("\\", "/").split("/") if p]:
            if not cur[0]:
                return None
            for name, isdir, ext in self._dir(*cur[1][0]):
                if name.lower() == part.lower():
                    cur = (isdir, ext)
                    break
            else:
                return None
        return cur

    def read(self, path, limit=1 << 20):
        e = self.lookup(path)
        if e is None or e[0]:
            return None
        buf = b""
        for lba, size in e[1]:
            buf += self._raw(lba * SECTOR, min(size, limit - len(buf)))
            if len(buf) >= limit:
                break
        return buf


def sfo_from_iso(path):
    """-> sfo dict (and .encrypted flag via the second value) or None when the image has no PARAM.SFO.
    Returns (sfo or None, encrypted)."""
    sfo, enc, _why = iso_sfo_why(path)
    return sfo, enc


def iso_sfo_why(path):
    """sfo_from_iso with the reason -> (sfo or None, encrypted, None or the player's words for why the image could not
    be read: the scan names every .iso it skips instead of leaving it out silently)."""
    try:
        with Iso(path) as iso:
            data = iso.read("PS3_GAME/PARAM.SFO")
            enc = iso.encrypted
    except OSError:
        return None, False, "the file cannot be opened (check that it is still there and that you may read it)"
    except IsoError as e:
        return None, False, f"it is not a readable disc image ({e}; the copy may be incomplete or damaged)"
    if data is None:
        return None, enc, "it holds no PS3_GAME/PARAM.SFO, so it is not a PS3 game disc image"
    try:
        return _pick(read_param_sfo(data)), enc, None
    except ValueError:
        return None, enc, ("its PARAM.SFO cannot be read: the image is still encrypted; use a decrypted disc image or "
                           "the disc as a folder" if enc else "its PARAM.SFO is damaged")


def iso_skip_line(path, why):
    """One line of the scan's `scan_problems` (library.json; the launcher shows them on the Library page)."""
    return f"Skipped {path}: {why}."


# ------------------------------------------------------------------------------------------------ PKG
def pkg_header(path):
    """Clear header fields of a PS3 PKG -> {content_id, title_id, content_type, version} or None. No decryption.
    Header: magic 7F 'PKG', content id string at 0x30 (36 bytes, embeds the title ID at 7..16), metadata offset at
    0x08 (u32 BE), count at 0x0C, size at 0x10; metadata entry id 2 holds the content type. The update version is
    not in the clear header: ASSUMPTION it is taken from the 'A0120' token of the usual file name, else None."""
    try:
        with open(path, "rb") as f:
            h = f.read(0x80)
            if len(h) < 0x54 or h[:4] != b"\x7fPKG":
                return None
            cid = h[0x30:0x54].split(b"\0", 1)[0].decode("ascii", "replace")
            ctype = None
            moff, mcount = struct.unpack_from(">II", h, 8)
            if 0 < moff < (1 << 20) and mcount < 64:
                f.seek(moff)
                m = f.read(512)
                p = 0
                for _ in range(mcount):
                    if p + 8 > len(m):
                        break
                    mid, ml = struct.unpack_from(">II", m, p)
                    if mid == 2 and ml >= 4:
                        ctype = struct.unpack_from(">I", m, p + 8)[0]
                    p += 8 + ml
    except OSError:
        return None
    mt = re.search(r"-([A-Z]{4}\d{5})_", cid)
    tid = mt.group(1) if mt else (re.search(r"([A-Z]{4}\d{5})", cid) or [None, None])[1]
    mv = re.search(r"-A(\d\d)(\d\d)-", os.path.basename(path))
    return {"content_id": cid, "title_id": tid, "content_type": ctype,
            "version": f"{mv.group(1)}.{mv.group(2)}" if mv else None}


def _elf_ok(path):
    try:
        with open(path, "rb") as f:
            h = f.read(20)
    except OSError:
        return False
    return len(h) == 20 and h[:4] == b"\x7fELF" and h[4] == 2 and h[5] == 2 and struct.unpack_from(">H", h, 18)[0] == 21


def _sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for blk in iter(lambda: f.read(1 << 20), b""):
            h.update(blk)
    return h.hexdigest()


def _self_ok(path):
    """True for an encrypted PS3 executable (SELF: magic 'SCE\\0')."""
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"SCE\0"
    except OSError:
        return False


def segment_sha256(path):
    """SHA-256 over every PT_LOAD of a 64-bit big-endian ELF, in program-header order: p_vaddr, p_filesz, p_memsz (8
    bytes each, big-endian) then the p_filesz bytes at p_offset; a PT_LOAD with p_filesz and p_memsz both 0 is skipped. Nothing else is hashed, so another decrypter's file
    layout gives the same value (the format shared with the other PS3 ports; catalog.json `eboots_format`). ELF64
    program header: p_type +0, p_offset +8, p_vaddr +16, p_filesz +32, p_memsz +40. None when unreadable."""
    try:
        with open(path, "rb") as f:
            hd = f.read(64)
            if len(hd) < 64 or hd[:4] != b"\x7fELF" or hd[4] != 2 or hd[5] != 2:
                return None
            phoff = struct.unpack_from(">Q", hd, 0x20)[0]
            phentsize, phnum = struct.unpack_from(">HH", hd, 0x36)
            if phentsize < 56:
                return None
            h = hashlib.sha256()
            for i in range(phnum):
                f.seek(phoff + i * phentsize)
                ph = f.read(56)
                if len(ph) < 56:
                    return None
                if struct.unpack_from(">I", ph, 0)[0] != 1:
                    continue
                off, vaddr = struct.unpack_from(">QQ", ph, 8)
                filesz, memsz = struct.unpack_from(">QQ", ph, 32)
                if not filesz and not memsz:
                    continue   # an empty PT_LOAD is not hashed (the format shared with the other PS3 ports)
                h.update(struct.pack(">QQQ", vaddr, filesz, memsz))
                f.seek(off)
                left = filesz
                while left:
                    blk = f.read(min(left, 1 << 20))
                    if not blk:
                        return None
                    h.update(blk)
                    left -= len(blk)
            return h.hexdigest()
    except (OSError, struct.error):
        return None


# ------------------------------------------------------------------------------------------------ EBOOT check
# Which build is the player's EBOOT? Run on every scan for the EBOOT a game would build from (and on an override
# before it is accepted), so the answer is there before the first build. Known builds: catalog.json `eboots` (hashes
# and sizes of the maintainer's own copies). A decrypted file's whole-file hash may depend on the program that made
# it (only one was used for the table), so a miss is never called "modified": with the segment hash also missing it
# is "Unknown build, may still work" (wording agreed with the other ports). Player text: no paths, no how-to.
EBOOT_LEVELS = ("ok", "warn", "fail")
DOCS_HINT = "RPCS3's documentation is a good place to start."


def eboot_index(cat):
    """[(catalogue entry, eboots record)] over every entry and child of the catalogue."""
    out = []
    for e in cat["games"]:
        for g in [e] + list(e.get("children", [])):
            out += [(g, r) for r in g.get("eboots", []) if isinstance(r, dict)]
    return out


def _lc(rec, key):
    return str(rec.get(key) or "").strip().lower()


def _where(rec):
    """'disc BCUS98127, disc version 02.00' / 'update 01.20 (BCUS98124)' / 'PSN game NPUA80646' for a record.
    disc_version is the disc's PARAM.SFO VERSION; it is named "disc version" so it never reads as a contradiction
    of the APP_VER ("app version") that firstrun_check's D1 line shows for the same disc (ToD: 02.00 vs 01.00)."""
    tid, media = rec.get("title_id") or "?", rec.get("media")
    if media == "update":
        return f"update {rec.get('app_ver') or '?'} ({tid})"
    if media == "digital":
        return f"PSN game {tid}" + (f", version {rec['app_ver']}" if rec.get("app_ver") else "")
    if media == "digital-patched":
        return f"PSN game {tid} with update {rec.get('app_ver') or '?'}"
    v = rec.get("disc_version")
    return f"disc {tid}" + (f", disc version {v}" if v else "")


DIGITAL_MEDIA = ("digital", "digital-patched")     # eboots[].media of a PSN (digital) copy's program


def digital_reason(entry, title_id):
    """stage 0: a digital (NP..) copy is supported only once the catalogue has an EBOOT record for its title ID
    (the program compared with disc + update, an RPCS3 reference boot and a port run, one game at a time). Until then
    -> the player's reason; None for a disc ID, an unknown ID or a digital ID with a record."""
    if not title_id or not title_id.startswith("NP") or title_id not in _flat_ids(entry):
        return None
    if any(r.get("title_id") == title_id for r in entry.get("eboots", [])):
        return None
    need = (entry.get("update") or {}).get("version")
    use = f"the disc with update {need}" if need else "the disc"
    return (f"Digital copy ({title_id}): not yet supported. Use {use} for now; digital copies are added one game at "
            "a time, once each has been checked.")


def check_eboot(entry, path, known=(), title_id=None, sha=None):
    """The player's EBOOT for `entry` -> {level ok|warn|fail, tag, message, sha256, size, match?} or None (no file).
    `known`: eboot_index() of the catalogue (default: the entry's own records); `title_id`: the title ID of the
    player's game files (disc, ISO, PSN game), for the region note; `sha`: the file's SHA-256 when already known."""
    if not path:
        return None
    known = list(known) or [(entry, r) for r in entry.get("eboots", [])]
    title = entry["title"]
    src, prog = make_target(entry)      # EBOOT.BIN / EBOOT.elf; RC1.ppu.self / RC1.ppu.elf on the Collection

    def res(level, tag, msg, **kw):
        d = {"level": level, "tag": tag, "message": msg}
        d.update(kw)
        return d
    try:
        size = os.path.getsize(path)
        with open(path, "rb") as f:
            head = f.read(20)
        sha = sha or _sha256(path)
    except OSError:
        return res("fail", "Not readable", "This file cannot be read. Check that it is still there and choose it again.")
    if head[:4] == b"SCE\0":
        hit = [(g, r) for g, r in known if _lc(r, "self_sha256") == sha]
        mine = [(g, r) for g, r in hit if g["id"] == entry["id"]]
        if mine:
            r = mine[0][1]
            return res("fail", "Encrypted", f"This is the encrypted {r.get('file') or 'EBOOT.BIN'} from {title} "
                       f"({_where(r)}). The port needs the decrypted {prog} made from it; {DOCS_HINT}",
                       sha256=sha, size=size, match={"game": entry["id"], **_brief(r)})
        if hit:
            g, r = hit[0]
            return res("fail", "Other game", f"This is the encrypted {r.get('file') or 'EBOOT.BIN'} from {g['title']} "
                       f"({_where(r)}), not from {title}. Choose the decrypted {prog} made from your own copy of "
                       f"{title}.", sha256=sha, size=size, match={"game": g["id"], **_brief(r)})
        return res("fail", "Encrypted", f"This file is still encrypted. The port needs the decrypted {prog} made "
                   f"from your own copy of {title}; {DOCS_HINT}", sha256=sha, size=size)
    if not (len(head) == 20 and head[:4] == b"\x7fELF" and head[4] == 2 and head[5] == 2
            and struct.unpack_from(">H", head, 18)[0] == 21):
        return res("fail", "Not a game program", "This file is not a PS3 game program. Choose the decrypted "
                   f"{prog} made from your own copy of {title}.", sha256=sha, size=size)
    how = "sha256"
    hit = [(g, r) for g, r in known if _lc(r, "sha256") == sha]
    seg = None
    if not hit:
        seg = segment_sha256(path)
        hit = [(g, r) for g, r in known if seg and _lc(r, "segment_sha256") == seg]
        how = "segments"
    kw = {"sha256": sha, "size": size}
    if seg:
        kw["segment_sha256"] = seg
    if not hit:
        ids = set(_flat_ids(entry))
        mine = f" Your game files are {title_id}." if title_id and title_id in ids else ""
        return res("warn", "Unknown build", f"Unknown build, may still work. This {prog} matches none of the builds "
                   f"the port knows.{mine} If the build or the game fails, make {prog} again from your own copy.",
                   **kw)
    mine = [(g, r) for g, r in hit if g["id"] == entry["id"]]
    if not mine:
        g, r = hit[0]
        want = next((x.get("file") for x in entry.get("eboots", []) if x.get("file")), "EBOOT.BIN")
        return res("fail", "Other game", f"This {prog} is from {g['title']} ({_where(r)}). {title} needs the one "
                   f"made from its own {want}.", match={"game": g["id"], **_brief(r)}, **kw)
    # several records can share a file only in theory; prefer the player's title ID, then the newest version
    mine.sort(key=lambda gr: (gr[1].get("title_id") == title_id, _vkey(gr[1].get("app_ver") or "")), reverse=True)
    r = mine[0][1]
    kw["match"] = {"game": entry["id"], "via": how, **_brief(r)}
    if r.get("status") == "unsupported":
        sup = [x for x in entry.get("eboots", []) if x.get("status") == "tested" and x.get("media") == r.get("media")
               and x.get("app_ver") == r.get("app_ver")]
        ok = ", ".join(sorted({x["title_id"] for x in sup})) or "another version"
        return res("fail", "Not supported yet", f"This {prog} is {title}, {_where(r)}: a different program from "
                   f"the one the port is built from ({ok}), so the port cannot use it yet.", **kw)
    # the version rule reads the record that matched (the player's title ID first, above): a disc program never
    # has the update; an update record, a PSN game with the update installed over it ('digital-patched') or a PSN game
    # released at that version ('digital') passes when its own version is at least the one needed. A record without a
    # version fails (it cannot show it has the update).
    need = (entry.get("update") or {}).get("version")
    if need and (r.get("media") not in DIGITAL_MEDIA + ("update",) or _vkey(r.get("app_ver") or "") < _vkey(need)):
        frm = "the disc" if r.get("media") == "disc" else _where(r) if r.get("media") == "update" else "the PSN game"
        return res("fail", "Wrong version", f"This {prog} comes from {frm}; {title} needs the one from update "
                   f"{need}. Choose the {prog} made from that update's {src}.", **kw)
    if title_id and r.get("title_id") and r["title_id"] != title_id:
        return res("warn", "Other region", f"This {prog} is the {r.get('region') or '?'} build ({r['title_id']}) "
                   f"and your game files are {title_id}. It may still work; if it does not, use the {prog} made "
                   "from the same copy as your game files.", **kw)
    msg = f"Known build: {title}, {_where(r)}."
    if how == "segments":
        msg += " Its code matches; only the file layout differs."
    if r.get("status") != "tested":
        msg += " The port has not been tested with this build yet."
    return res("ok", "Known build", msg, **kw)


def _brief(rec):
    return {k: rec.get(k) for k in ("title_id", "region", "app_ver", "media", "status")}


# ------------------------------------------------------------------------------------------------ scanning
def _vkey(v):
    try:
        return tuple(int(x) for x in v.split("."))
    except (AttributeError, ValueError):
        return ()


def _is_excluded(path, excluded):
    """True when path is an excluded folder or lies below one (locations.excluded)."""
    p = os.path.normcase(os.path.abspath(path))
    return any(_under(p, os.path.normcase(os.path.abspath(x))) for x in excluded or ())


def _walk(root, depth, excluded=()):
    """Yield (path, is_dir, depth) below root. Symlinks and junctions are followed (players keep game folders behind
    them, e.g. on another drive), but every real folder is entered once, so a link loop ends; depth still bounds it."""
    stack = [(root, 0)]
    seen = {os.path.realpath(root)}
    while stack:
        d, lvl = stack.pop()
        try:
            it = sorted(os.scandir(d), key=lambda e: e.name)
        except OSError:
            continue
        for e in it:
            try:
                isdir = e.is_dir()          # follows links; a dangling link is neither dir nor file
                if not isdir and not e.is_file():
                    continue
            except OSError:
                continue
            if isdir:
                if _is_excluded(e.path, excluded):
                    continue
                real = os.path.realpath(e.path)
                if real in seen:
                    continue
                seen.add(real)
            yield e.path, isdir, lvl
            if isdir and lvl + 1 < depth:
                stack.append((e.path, lvl + 1))


def _item_from_folder(path, source=None):
    """A folder holding a PARAM.SFO -> discover() item (kind disc / psn / update_folder ...) or None."""
    r = sfo_from_folder(path)
    if r and r[1].get("CATEGORY") not in FOLDER_CATEGORIES:
        r = None                        # e.g. DP: a disc's PKGDIR install package, not a game or an update
    if not r:
        return None
    kind, sfo, sfo_path = r
    kind = folder_kind(kind, path, sfo)
    it = {"kind": kind, "path": path, "title_id": sfo.get("TITLE_ID"), "version": sfo.get("APP_VER"),
          "sfo": sfo, "category": sfo.get("CATEGORY")}
    if kind == "disc" and os.path.dirname(sfo_path) == path.rstrip("/\\"):
        it["flat"] = True               # PS3_GAME's contents (PARAM.SFO, USRDIR) directly in the chosen folder
    base = os.path.dirname(sfo_path)
    it["gap"] = folder_gap(base)
    for key, nm in (("icon", "ICON0.PNG"), ("background", "PIC1.PNG")):
        p = _ci_path(base, (nm,))
        it[key] = p if p and os.path.isfile(p) else None
    if source:
        it["source"] = source
    return it


def discover(paths, depth=DEFAULT_DEPTH, excluded=(), problems=None):
    """Recognise items below the given folders. Item: {kind, path, title_id, version, ...}.
    kinds: disc, iso, psn, update_pkg, game_pkg, update_folder, eboot. `problems` (a list) gets one line per .iso
    that could not be read (iso_skip_line)."""
    items, consumed, seen = [], set(), set()
    for root in paths:
        root = os.path.abspath(root)
        if not os.path.isdir(root) or _is_excluded(root, excluded):
            continue
        cand = [(root, True, -1)] + list(_walk(root, depth, excluded))
        for path, isdir, lvl in cand:
            if path in seen:
                continue
            seen.add(path)
            if isdir:
                if any(path.startswith(c + os.sep) for c in consumed):
                    continue                    # inside a disc already found (PS3_GAME, its PKGDIR, ...)
                it = _item_from_folder(path)
                if it:
                    if it["kind"] == "disc":
                        consumed.add(path)
                    items.append(it)
                continue
            low = path.lower()
            if low.endswith(".iso"):
                sfo, enc, why = iso_sfo_why(path)
                if sfo:
                    items.append({"kind": "iso", "path": path, "title_id": sfo.get("TITLE_ID"),
                                  "version": sfo.get("APP_VER"), "sfo": sfo, "encrypted": enc,
                                  "icon": None, "background": None})
                elif problems is not None:
                    problems.append(iso_skip_line(path, why))
            elif low.endswith(".pkg"):
                h = pkg_header(path)
                if h and h["title_id"]:
                    kind = "game_pkg" if h["content_type"] in (5, 0x15) else "update_pkg"
                    items.append({"kind": kind, "path": path, "title_id": h["title_id"], "version": h["version"],
                                  "content_type": h["content_type"]})
            elif low.endswith(".elf") and _elf_ok(path):
                items.append({"kind": "eboot", "path": path, "sha256": _sha256(path)})
            elif low.endswith(".elf") and _self_ok(path):
                # an encrypted file renamed to .elf: kept so the EBOOT check can say what it is
                items.append({"kind": "eboot", "path": path, "sha256": _sha256(path), "encrypted": True})
    return items


def _is_base(it):
    return it["kind"] in ("disc", "iso") or (it["kind"] == "psn" and not (it["title_id"] or "").startswith("BC"))


def _under(path, folder):
    return path == folder or path.startswith(folder.rstrip(os.sep) + os.sep)


def _eboot_for(entry, base, ebs, base_items):
    """An EBOOT.elf belongs to a game when its hash is in the catalogue's `eboots` (decrypted or encrypted hash).
    ASSUMPTION (files of unknown builds): or its path holds a folder named
    like the game (id, build title), or it lies inside the game's folder, or next to it when that folder holds only
    one game."""
    names = {entry["id"].lower(), entry.get("build_title", entry["id"]).lower()} | {i.lower() for i in _flat_ids(entry)}
    for e in ebs:
        if e.get("forced"):             # the player's override, already checked
            return e
    known = {h for r in entry.get("eboots", []) for h in (_lc(r, "sha256"), _lc(r, "self_sha256")) if h}
    ebs = sorted(ebs, key=lambda e: bool(e.get("encrypted")))     # a decrypted file before an encrypted one
    for e in ebs:
        if e["sha256"] in known:
            return e
    for e in ebs:
        if names & {p.lower() for p in e["path"].split(os.sep)[:-1]}:
            return e
    if base:
        for e in ebs:
            if base["kind"] != "iso" and _under(e["path"], base["path"]):
                return e
        for e in ebs:
            d = os.path.dirname(e["path"])
            if os.path.dirname(base["path"]) == d and sum(1 for b in base_items if os.path.dirname(b["path"]) == d) == 1:
                return e
    return None


def _empty(entry, state, reason):
    e = {k: entry[k] for k in ("id", "title", "year", "order", "readme_state", "supported")}
    e.update({k: entry.get(k) for k in PLAYABILITY_KEYS})     # the disclaimer beside Build
    e.update(state=state, reason=reason, title_id=None, version=None, needs_update=(entry.get("update") or {}).get("version"),
             program=program_name(entry),       # the decrypted program's file name the launcher names (RC1.ppu.elf ...)
             files={"disc": None, "update": None, "eboot": None}, art={"icon": None, "background": None}, build=None,
             estimate=entry.get("estimate") and {"minutes": entry["estimate"]["minutes"],
                                                 "disk_gb": entry["estimate"]["disk_gb"]},
             igdb=entry.get("igdb") or {"game": None, "cover": None, "artwork": None}, children=[])
    return e


def _resolve_found(entry, items, prior, port_version, saves=(), known=()):
    ids = set(_flat_ids(entry))
    base_items = [i for i in items if _is_base(i)]
    mine = [i for i in base_items if i.get("title_id") in ids]
    # a copy the port can build from before a recognised-only one (untested, or a digital copy without a record)
    mine.sort(key=lambda i: bool(untested_reason(entry, i["title_id"]) or digital_reason(entry, i["title_id"])))
    base = mine[0] if mine else None
    r = _empty(entry, "not_added", "Game files not found")
    pb = (prior or {}).get("build")
    if base is None and not pb:
        gp = [i for i in items if i["kind"] == "game_pkg" and i.get("title_id") in ids]
        if gp:
            r.update(state="needs_attention", reason="This is the game's package. Install your digital copy in RPCS3 "
                                                      "first; the launcher finds games RPCS3 installed.",
                     files=dict(r["files"], disc=gp[0]["path"]), title_id=gp[0]["title_id"])
        return r
    if base is not None:
        r.update(title_id=base["title_id"], version=base["version"])
        r["files"]["disc"] = base["path"]
        r["art"] = {"icon": base.get("icon"), "background": base.get("background")}
    elif prior:
        r["files"] = dict(prior.get("files") or r["files"])
        r["art"] = dict(prior.get("art") or r["art"])
        r.update(title_id=prior.get("title_id"), version=prior.get("version"))
    upd_item = None
    for i in items:
        if i.get("title_id") not in ids:
            continue
        if i["kind"] in ("update_pkg", "update_folder") or (i["kind"] == "psn" and i["title_id"].startswith("BC")):
            # the highest version wins; at equal versions an RPCS3-installed one (real APP_VER) beats a PKG file name
            # a usable one (complete folder, named game/<title ID>) beats an unusable one of any version
            if upd_item is None or (update_problem(i["path"]) is None, _vkey(i["version"]), i.get("source") == "rpcs3") > \
                    (update_problem(upd_item["path"]) is None, _vkey(upd_item["version"]), upd_item.get("source") == "rpcs3"):
                upd_item = i
    if upd_item:
        r["files"]["update"] = upd_item["path"]
        need = (entry.get("update") or {}).get("version")
        if need and upd_item.get("version") and _vkey(upd_item["version"]) > _vkey(need):   # like an unknown build
            r["update_check"] = {"level": "warn", "tag": "Newer than tested",
                                 "message": f"Update {upd_item['version']} is newer than the tested {need}; it may "
                                            "still work."}
    elif prior and (prior.get("files") or {}).get("update") and os.path.exists(prior["files"]["update"]):
        r["files"]["update"] = prior["files"]["update"]     # kept only while it is there (a cleared override's path is not)
    src = {}
    if base is not None:
        src["disc"] = base.get("source") or ("iso" if base["kind"] == "iso" else "folder")
    if upd_item:
        src["update"] = upd_item.get("source") or "folder"
    eb = _eboot_for(entry, base, [i for i in items if i["kind"] == "eboot"], base_items)
    if eb:
        r["files"]["eboot"] = eb["path"]
        src["eboot"] = eb.get("source") or "folder"
    elif prior and (prior.get("files") or {}).get("eboot") and os.path.isfile(prior["files"]["eboot"]):
        r["files"]["eboot"] = prior["files"]["eboot"]
    if r["files"]["eboot"]:
        chk = check_eboot(entry, r["files"]["eboot"], known, r.get("title_id"),
                          eb["sha256"] if eb and eb["path"] == r["files"]["eboot"] else None)
        if chk:
            r["eboot_check"] = chk
    if src:
        r["sources"] = src
    mine_saves = [{"dir": v["dir"], "bytes": v["bytes"]} for v in saves
                  if any(v["dir"].upper().startswith(x.upper()) for x in ids)]
    if mine_saves:
        r["rpcs3_saves"] = mine_saves
    if prior and prior.get("state") == "building":
        r.update(state="building", reason="Build in progress")
        return r
    uprob = update_problem(r["files"]["update"]) if r["files"]["update"] else None
    if uprob:                     # never run or build half-updated: say why
        r.update(state="needs_attention", reason=uprob)
        return r
    if base is not None and game_folder_problem(base):
        r.update(state="needs_attention", reason=game_folder_problem(base))
        return r
    if pb:
        exe = pb.get("exe")
        disc_rec = pb.get("disc") or r["files"]["disc"]
        if exe and os.path.isfile(exe) and disc_rec and not os.path.exists(disc_rec):
            r["build"] = pb       # Play would start without the game's files
            r.update(state="needs_attention", reason="The game files are not there any more. Choose them again in "
                                                      "Game files (Play needs them).")
            return r
        if exe and os.path.isfile(exe):
            r["build"] = pb
            changed = inputs_changed(pb, (r.get("eboot_check") or {}).get("sha256"))
            if changed:
                r.update(state="port_updated", reason="Update available: rebuild (" + ", ".join(changed) + ")")
            elif changed is None and pb.get("port_version") != port_version:   # a record without inputs (before )
                r.update(state="port_updated", reason="Update available: rebuild (built with another release)")
            else:
                r.update(state="built", reason="Built")
            return r
        r.update(state="needs_attention", reason="The built game program is missing; rebuild or locate it")
        return r
    if base.get("encrypted"):
        r.update(state="needs_attention", reason="Disc image is encrypted; use a decrypted dump")
        return r
    why = untested_reason(entry, base["title_id"])
    if why:                       # a recognised release the port was never built or run with: no Build offered
        r.update(state="not_ported", reason=why, untested=True)
        return r
    why = digital_reason(entry, base["title_id"])
    if why:                       # stage 0: found and named, no Build until its catalogue record exists
        r.update(state="not_ported", reason=why, digital=True)
        return r
    need = (entry.get("update") or {}).get("version")
    if need:
        have = [base["version"]] + [i["version"] for i in items
                                    if i.get("title_id") in ids and i["kind"] in ("update_pkg", "update_folder", "psn", "disc", "iso")]
        best = max((v for v in have if v), key=_vkey, default=None)
        if _vkey(best) < _vkey(need):
            r.update(state="wrong_version", reason=f"Needs update {need}" + (f" (found {best})" if best else ""))
            return r
    if not entry["supported"] and not entry.get("builds"):
        r.update(state="not_ported", reason="Not ported yet")
        return r
    if not r["files"]["eboot"]:
        r.update(state="needs_attention", reason=f"{make_target(entry)[1]} missing")   # e.g. "RC2.ppu.elf missing"
        return r
    if (r.get("eboot_check") or {}).get("level") == "fail":
        r.update(state="needs_attention", reason=r["eboot_check"]["message"])
        return r
    r.update(state="ready_to_build", reason="Ready to build")
    return r


def _clean_overrides(prior):
    ov = (prior or {}).get("overrides")
    if not isinstance(ov, dict):
        return {}
    return {k: v for k, v in ov.items() if k in OVERRIDE_SLOTS and isinstance(v, str) and v}


def _check_override(entry, slot, path, known=()):
    """The player's path for one slot, checked like a found item -> (item or None, problem or None). Forbidden paths
    (licence files, firmware ...) are refused by name before any filesystem call."""
    ids = set(_flat_ids(entry))
    noun = {"disc": "disc", "update": "update", "eboot": make_target(entry)[1], "saves": "save folder"}[slot]
    if _forbidden(path):
        return None, f"The {noun} you chose is in a place that is never read (licence or firmware files)"
    p = os.path.abspath(path)
    low = p.lower()
    if slot == "disc":
        if low.endswith(".iso"):
            if not os.path.isfile(p):
                return None, "The disc image you chose is missing"
            sfo, enc, why = iso_sfo_why(p)
            if not sfo:
                return None, f"The disc image you chose cannot be read as a PS3 disc: {why}"
            it = {"kind": "iso", "path": p, "title_id": sfo.get("TITLE_ID"), "version": sfo.get("APP_VER"), "sfo": sfo,
                  "encrypted": enc, "icon": None, "background": None, "source": "override"}
        else:
            if not os.path.isdir(p):
                return None, "The disc folder you chose is missing" if not os.path.exists(p) else \
                    "The disc you chose is a file; choose the disc folder or an ISO"
            it = _item_from_folder(p, "override")
            if not it:
                return None, "The disc folder you chose holds no PS3 game (no PARAM.SFO)"
        if not _is_base(it):
            return None, "The disc you chose is an update, not a game"
        if it["title_id"] not in ids:
            return None, f"The disc you chose is a different game ({it['title_id']})"
        return it, None
    if slot == "update":
        if low.endswith(".pkg"):
            if not os.path.isfile(p):
                return None, "The update you chose is missing"
            h = pkg_header(p)
            if not h or not h["title_id"]:
                return None, "The update you chose is not a readable package"
            if h["content_type"] in (5, 0x15):
                return None, "The update you chose is a game package, not an update"
            it = {"kind": "update_pkg", "path": p, "title_id": h["title_id"], "version": h["version"],
                  "content_type": h["content_type"], "source": "override"}
        else:
            if not os.path.isdir(p):
                return None, "The update you chose is missing"
            it = _item_from_folder(p, "override")
            if not it or it["kind"] != "psn" or not (it["title_id"] or "").startswith("BC"):
                return None, "The update folder you chose holds no installed update"
        if it["title_id"] not in ids:
            return None, f"The update you chose is a different game ({it['title_id']})"
        need = (entry.get("update") or {}).get("version")
        if need and _vkey(it["version"]) < _vkey(need):
            have = it["version"]
            return None, (f"The update you chose is {have}; {need} is needed" if have else
                          f"The update you chose has no readable version; {need} is needed")
        return it, None
    if slot == "eboot":
        if os.path.isdir(p):
            return None, f"The {noun} you chose is a folder"
        if not os.path.isfile(p):
            return None, f"The {noun} you chose is missing"
        sha = _sha256(p)
        chk = check_eboot(entry, p, known, sha=sha)
        if chk and chk["level"] == "fail":
            return None, chk["message"]     # encrypted, another game or version, not a PS3 program: like a wrong disc
        return {"kind": "eboot", "path": p, "sha256": sha, "source": "override", "forced": True}, None
    if not os.path.isdir(p):                                    # saves
        return None, "The save folder you chose is missing"
    return {"path": p}, None


def _resolve(entry, items, prior, port_version, saves=(), known=(), inherit=None):
    """_resolve_found with the player's overrides on top. An override replaces what was found for its slot; a bad
    one makes the game needs_attention (reason + `suggested` = the found candidate), it is never swapped silently.
    `inherit`: overrides chosen on the Collection entry for a game inside it (_collection_overrides); the game's own
    override of a slot wins. They are used like its own but kept under `inherited`, never stored in its `overrides`."""
    own = _clean_overrides(prior)
    ov = {k: v for k, v in (inherit or {}).items() if k in OVERRIDE_SLOTS and isinstance(v, str) and v}
    ov.update(own)
    if not ov:
        return _resolve_found(entry, items, prior, port_version, saves, known)
    ids = set(_flat_ids(entry))
    good, bad = {}, {}
    for slot in OVERRIDE_SLOTS:
        if slot in ov:
            it, why = _check_override(entry, slot, ov[slot], known)
            if why:
                bad[slot] = why
            else:
                good[slot] = it

    def replaced(i):
        if i["kind"] == "eboot":
            return "eboot" in ov
        if i.get("title_id") not in ids:
            return False
        if _is_base(i):
            return "disc" in ov
        return "update" in ov and (i["kind"] in ("update_pkg", "update_folder") or i["kind"] == "psn")

    detected = _resolve_found(entry, items, prior, port_version, saves, known) if bad else None
    items2 = [i for i in items if not replaced(i)] + [good[k] for k in ("disc", "update", "eboot") if k in good]
    r = _resolve_found(entry, items2, prior, port_version, saves, known)
    if own:
        r["overrides"] = dict(own)
    if len(ov) > len(own):
        r["inherited"] = {k: v for k, v in ov.items() if k not in own}
    src = r.setdefault("sources", {})
    sug = {}
    for slot in ov:
        src[slot] = "override"
    if "saves" in good:
        r["files"]["saves"] = good["saves"]["path"]
    for slot, why in bad.items():
        r["files"][slot] = ov[slot]
        cand = detected["files"].get(slot)
        if cand and os.path.normcase(os.path.abspath(cand)) != os.path.normcase(os.path.abspath(ov[slot])):
            sug[slot] = cand
    if bad and r["state"] != "building":
        r.update(state="needs_attention", reason=bad[next(k for k in OVERRIDE_SLOTS if k in bad)])
    if sug:
        r["suggested"] = sug
    return r


def _short_title(entry):
    """'Ratchet & Clank 2 (Collection)' -> 'Ratchet & Clank 2': a game inside the Collection named on the Collection."""
    return re.sub(r"\s*\([^)]*\)$", "", entry["title"]) or entry["title"]


def _games_list(entry):
    """'Ratchet & Clank 1, Ratchet & Clank 2 and Ratchet & Clank 3' for the games inside a Collection entry."""
    n = [_short_title(c) for c in entry.get("children", [])]
    return ", ".join(n[:-1]) + " and " + n[-1] if len(n) > 1 else "".join(n)


def _children_why(kids, states=("needs_attention",)):
    """The Collection's reason from the games inside it whose state is in `states`: one sentence per game ('Ratchet &
    Clank 2: decrypted program not found.'), or the shared reason once when every game has the same one (a disc
    chosen for the whole Collection that is another game). '' when no game is in those states."""
    bad = [k for k in kids if k.get("state") in states]
    if not bad:
        return ""
    why = ["decrypted program not found" if (k.get("reason") or "").endswith(".elf missing") and
           not (k.get("files") or {}).get("eboot") else (k.get("reason") or k["state"])
           for k in bad]
    if len(set(why)) == 1 and why[0] != "decrypted program not found" and len(bad) == len(kids):
        return why[0]
    return " ".join(f"{_short_title(k)}: {w.rstrip('.')}." for k, w in zip(bad, why))


def _collection_overrides(entry, pov, known=()):
    """The files chosen on a Collection entry (the launcher's Add drawer and Files page act on it) handed to the games
    inside -> (inherit {slot: path} for every game, eboot_game id or None, problem or None). The disc and the update
    are shared by every game (one disc holds them all). A program (EBOOT.elf) belongs to one game only: it goes to the
    game whose catalogue `eboots` hash it matches (check_eboot, like a found file); the Collection's own EBOOT (its
    menu) or a file matching none of its games is a problem named on the Collection, never guessed onto a game."""
    inh = {k: pov[k] for k in ("disc", "update") if k in pov}
    p = pov.get("eboot")
    if not p:
        return inh, None, None
    every = f"Each game needs its own decrypted program: {_games_list(entry)}."
    if _forbidden(p):
        return inh, None, "The program you chose is in a place that is never read (licence or firmware files)"
    if os.path.isdir(p) or not os.path.isfile(p):
        return inh, None, "The program you chose for the Collection is missing. " + every
    chk = check_eboot(entry, p, known) or {}
    hit = (chk.get("match") or {}).get("game")
    if hit in {c["id"] for c in entry["children"]}:
        return inh, hit, None
    if hit == entry["id"]:
        return inh, None, "The program you chose is the Collection's menu (its EBOOT.BIN), not a game. " + every
    return inh, None, "The program you chose is none of the Collection's games. " + every


def rpcs3_folders_for(library=None, extra=(), find=False):
    """The RPCS3 folders to read: `extra` (named by the caller) and locations.rpcs3_folders (named by the player), always;
    with `find` and unless locations.rpcs3_auto is false, also what find_rpcs3 finds in the usual places (rpcs3_auto is
    the plan's "look in the usual places" switch, not an off switch for the folders the player chose)."""
    loc = (library or {}).get("locations") or {}
    out = [os.path.abspath(x) for x in extra]
    out += [os.path.abspath(x) for x in loc.get("rpcs3_folders") or []]
    if find and loc.get("rpcs3_auto") is not False:
        out += [f["path"] for f in find_rpcs3(list(out))]
    seen, res = set(), []
    for f in out:
        k = os.path.normcase(os.path.normpath(f))
        if k not in seen:
            seen.add(k)
            res.append(f)
    return res


class ScanResult(list):
    """scan()'s list of entries plus `problems`: one line per game file the scan found but could not read (today the
    .iso images, iso_skip_line). make_library writes them to library.json `scan_problems`."""
    problems = ()


def scan(paths, library=None, catalog=None, depth=DEFAULT_DEPTH, rpcs3=None, find=False):
    """Scan folders -> list of per-entry dicts (library.json 'games' shape), one per catalogue entry in order.
    `library` is a prior library.json dict (build records of built games are kept). `rpcs3` is a list of RPCS3
    folders (see find_rpcs3); their games, installed updates, EBOOT.elf files and saves feed the same state logic.
    The library's `locations` add library_folders and rpcs3_folders, skip `excluded` subtrees, and turn the RPCS3
    folders are always read; `find` also looks in the usual RPCS3 places unless rpcs3_auto is false (rpcs3_folders_for)."""
    cat = catalog or load()
    pv = cat.get("port_version", "0.1.0")
    loc = (library or {}).get("locations") or {}
    problems = []
    items = discover(list(paths) + [x for x in loc.get("library_folders") or [] if x not in paths], depth,
                     loc.get("excluded") or (), problems)
    saves = []
    for rf in rpcs3_folders_for(library, rpcs3 or (), find):
        r3 = scan_rpcs3(rf, cat)
        items += r3["items"]
        saves += r3["saves"]
        problems += [x for x in r3["problems"] if x not in problems]
    prior = {g["id"]: g for g in (library or {}).get("games", [])}
    known = eboot_index(cat)
    out = ScanResult()
    out.problems = problems
    for entry in cat["games"]:
        if entry.get("children"):
            # what the player chose on the Collection itself (disc, update, a game's program) feeds the games inside
            pov = _clean_overrides(prior.get(entry["id"]))
            inh, eb_game, eb_why = _collection_overrides(entry, pov, known)
            pk = {g["id"]: g for g in (prior.get(entry["id"]) or {}).get("children", [])}
            kids = []
            for c in entry["children"]:
                ci = dict(inh, eboot=pov["eboot"]) if c["id"] == eb_game else inh
                kids.append(_resolve(c, items, pk.get(c["id"]), pv, saves, known, ci))
            r = _empty(entry, "not_added", "Game files not found")
            found = [k for k in kids if k["state"] != "not_added"]
            if found:
                f0 = found[0]
                r.update(state="not_ported", reason="Not ported yet", title_id=f0["title_id"], version=f0["version"],
                         files=dict(f0["files"]), art=dict(f0["art"]))
                if all(k.get("untested") for k in found):
                    r.update(reason=found[0]["reason"], untested=True)
                if all(k["state"] in ("built", "port_updated") for k in kids):
                    r.update(state="built", reason="Built")
                elif any(k["state"] in ("ready_to_build", "built", "port_updated") for k in kids):
                    # a game inside can be built (catalog "builds"): the entry offers Build (each game in turn)
                    r.update(state="ready_to_build", reason="Ready to build")
                elif any(k["state"] == "needs_attention" for k in kids):
                    r.update(state="needs_attention", reason=_children_why(kids))   # what each game is missing
            if eb_why and not any(k["state"] == "building" for k in kids):
                r["files"]["eboot"] = pov["eboot"]
                r.update(state="needs_attention", reason=eb_why)
            r["children"] = kids
            if pov:
                r["overrides"] = pov
            out.append(r)
        else:
            out.append(_resolve(entry, items, prior.get(entry["id"]), pv, saves, known))
    return out


# ------------------------------------------------------------------------------------------------ RPCS3 source
# Read-only. Layout as RPCS3 keeps it (checked 2026-11-03 against its sources: games_config.cpp, vfs_config.{h,cpp},
# System.cpp; [src:RPCS3]): config/games.yml (title ID: disc folder; older versions: games.yml at the root),
# config/vfs.yml (may move dev_hdd0), dev_hdd0/game/<TITLE_ID>/PARAM.SFO (+ USRDIR) for installed games and updates,
# dev_hdd0/home/<user>/savedata/<save dir>. Licence files, firmware and caches are skipped BY PATH before any
# filesystem call: every listing, stat and open in this section goes through _forbidden().
_NEVER_DIRS = {"exdata", "dev_flash", "dev_flash2", "dev_flash3"}                       # anywhere in a path
_NEVER_IN_RPCS3 = {"cache", "caches", "logs", "log", "shaders", "license", "licenses"}  # below an RPCS3 folder
_NEVER_EXT = (".rap", ".rif", ".edat")
_NEVER_FILES = {"act.dat"}


def _norm(p):
    return os.path.normpath(p).replace("\\", "/")


def _forbidden(path, base=None):
    """True for a licence file, firmware, cache, log or shader path. Pure string test: no filesystem call.
    With `base` (an RPCS3 folder) the cache/log/shader names count only below it."""
    p = _norm(path)
    parts = [x.lower() for x in p.split("/") if x]
    if parts and (parts[-1] in _NEVER_FILES or parts[-1].endswith(_NEVER_EXT)):
        return True
    if _NEVER_DIRS & set(parts):
        return True
    if base:
        b = _norm(base).rstrip("/")
        if p == b or p.startswith(b + "/"):
            rel = [x.lower() for x in p[len(b):].split("/") if x]
            if _NEVER_IN_RPCS3 & set(rel):
                return True
    return False


def _ls(path, base=None):
    """Sorted [(name, full path)] of a folder; a forbidden folder is not listed and forbidden children are dropped by
    name (so nothing forbidden is ever stat'ed through a DirEntry)."""
    if _forbidden(path, base):
        return []
    try:
        with os.scandir(path) as it:
            names = sorted(e.name for e in it)
    except OSError:
        return []
    return [(n, os.path.join(path, n)) for n in names if not _forbidden(os.path.join(path, n), base)]


def _isdir(path, base=None):
    return not _forbidden(path, base) and os.path.isdir(path)


def _isfile(path, base=None):
    return not _forbidden(path, base) and os.path.isfile(path)


def _rpcs3_safe(path, root):
    """Apply the path exclusions to both the spelling and the target of a link."""
    if _forbidden(path, root):
        return False
    return not _forbidden(os.path.realpath(path), os.path.realpath(root))


def _rpcs3_config_file(folder, name):
    for p in (os.path.join(folder, "config", name), os.path.join(folder, name)):
        if _rpcs3_safe(p, folder) and _isfile(p, folder):
            return p
    return None


def _rpcs3_path(folder, value):
    value = value.replace("$(EmulatorDir)", folder.rstrip("/\\") + os.sep)
    return os.path.normpath(os.path.join(folder, value))


def _rpcs3_layout(folder):
    """-> (games_yml or None, dev_hdd0 or None) by fixed names, no listing."""
    games = _rpcs3_config_file(folder, "games.yml")
    d = _vfs_dev_hdd0(folder) or os.path.join(folder, "dev_hdd0")
    return games, (d if _rpcs3_safe(d, folder) and _isdir(d, folder) else None)


def _vfs_dev_hdd0(folder):
    """dev_hdd0 moved by the player in RPCS3's vfs.yml (config/vfs.yml, or vfs.yml at the root in older versions):
    a line '/dev_hdd0/: <path>' where <path> may start with $(EmulatorDir) (= the RPCS3 folder). Checked against
    RPCS3's sources (rpcs3/Emu/vfs_config.{h,cpp}: default "$(EmulatorDir)dev_hdd0/", file under the config dir)
    2026-11-03. None = not moved (or unreadable): the default folder is used."""
    p = _rpcs3_config_file(folder, "vfs.yml")
    if p is None:
        return None
    try:
        with open(p, encoding="utf-8", errors="replace") as f:
            text = f.read(1 << 16)
    except OSError:
        return None
    for line in text.splitlines():
        m = re.match(r"""\s*['"]?/dev_hdd0/['"]?\s*:\s*(.+?)\s*$""", line)
        if m:
            v = m.group(1).strip().strip("'\"")
            return _rpcs3_path(folder, v) if v else None
    return None


def _rpcs3_hint(path):
    """Resolve a file pick or a portable install's config/dev_hdd0/dev_flash child to its install folder."""
    path = os.path.abspath(path)
    parent = os.path.dirname(path)
    exe = os.path.join(parent, "rpcs3.exe")
    if os.path.basename(path).lower() in ("config", "dev_hdd0", "dev_flash"):
        if _rpcs3_safe(exe, parent) and _isfile(exe, parent):
            return parent
    return parent if _rpcs3_safe(path, parent) and _isfile(path, parent) else path


# Known locations and portable-layout checks adapted from the Killzone 3 port's tools/release/rpcs3_locate.py (MIT).
_RPCS3_SHELL_FOLDERS = ("Desktop", "Personal", "{374DE290-123F-4565-9164-39C4925E467B}")
_RPCS3_PORTABLE_LIMIT = 40
_RPCS3_ENTRY_LIMIT = 800


def _rpcs3_shell_folders(env, winreg):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                            r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders") as key:
            for name in _RPCS3_SHELL_FOLDERS:
                try:
                    value, _type = winreg.QueryValueEx(key, name)
                except OSError:
                    continue
                if isinstance(value, str) and value.strip():
                    path = re.sub(r"%([^%]+)%", lambda m: env.get(m[1].upper(), m[0]), value.strip())
                    if "%" not in path and os.path.isabs(path):
                        yield path
    except OSError:
        return


def _rpcs3_children(base, named_only):
    """Check a bounded number of direct children from a known base, without recursively walking it."""
    if not _rpcs3_safe(base, base) or not _isdir(base):
        return []
    paths = []
    try:
        with os.scandir(base) as entries:
            for index, entry in enumerate(entries):
                if index == _RPCS3_ENTRY_LIMIT:
                    break
                if (not named_only or "rpcs3" in entry.name.lower()) and _rpcs3_safe(entry.path, base):
                    if _isdir(entry.path, base):
                        paths.append(entry.path)
    except OSError:
        return []
    return sorted(paths)[:_RPCS3_PORTABLE_LIMIT]


def _rpcs3_candidate(folder, portable=False, hinted=False, known=False):
    if not _rpcs3_safe(folder, folder) or not _isdir(folder):
        return None
    if known:
        games, hdd = _rpcs3_layout(folder)
        return {"path": folder, "games_yml": games, "dev_hdd0": hdd}
    exe = os.path.join(folder, "rpcs3.exe")
    exe = _rpcs3_safe(exe, folder) and _isfile(exe, folder)
    if portable and not exe:
        return None
    marker = _rpcs3_config_file(folder, "games.yml") or _rpcs3_config_file(folder, "vfs.yml")
    cfg = os.path.join(folder, "config")
    cfg_dir = _rpcs3_safe(cfg, folder) and _isdir(cfg, folder)
    hdd = os.path.join(folder, "dev_hdd0")
    has_hdd = _rpcs3_safe(hdd, folder) and _isdir(hdd, folder)
    if not (marker or (exe and (hinted or cfg_dir or has_hdd))
            or (has_hdd and _rpcs3_config_file(folder, "config.yml"))):
        return None
    games, hdd = _rpcs3_layout(folder)
    return {"path": folder, "games_yml": games, "dev_hdd0": hdd}


def find_rpcs3(extra_paths=(), env=None, launcher_dir=None, *, cwd=None, drive_roots=None, winreg=None):
    """Find RPCS3 at named installs and usual portable bases -> [{path, games_yml, dev_hdd0}].

    Injecting env disables implicit launcher/current folders, drive roots and registry access. Tests may supply them.
    """
    if env is None:
        env = os.environ
        if launcher_dir is None:
            launcher_dir = os.path.dirname(os.path.abspath(sys.argv[0] or "."))
        if cwd is None:
            cwd = os.getcwd()
        if os.name == "nt":
            if drive_roots is None:
                drive_roots = [d + ":\\" for d in "CDEFGH"]
            if winreg is None:
                import winreg
    env = {k.upper(): v for k, v in env.items()}
    home = env.get("USERPROFILE") or env.get("HOME")
    hints = [_rpcs3_hint(p) for p in extra_paths]
    legacy_bases = hints + ([launcher_dir] if launcher_dir else [])
    if home:
        legacy_bases += [os.path.join(home, n) for n in ("Downloads", "Desktop", "Documents")]
    local = env.get("LOCALAPPDATA")
    if local:
        legacy_bases.append(local)

    exact = []
    for var, parts in (("LOCALAPPDATA", ("Programs", "rpcs3")), ("APPDATA", ("rpcs3",)),
                       ("XDG_CONFIG_HOME", ("rpcs3",))):
        if env.get(var):
            exact.append(os.path.join(env[var], *parts))
    wine_home = env.get("WINEHOMEDIR", "")
    if wine_home.startswith("\\??\\"):
        wine_home = wine_home[4:]
    for base in (home, wine_home):
        if base:
            exact += [os.path.join(base, *parts) for parts in ((".config", "rpcs3"),
                      (".var", "app", "net.rpcs3.RPCS3", "config", "rpcs3"))]

    portable_bases = list(_rpcs3_shell_folders(env, winreg)) if winreg is not None else []
    if home:
        portable_bases += [home, os.path.join(home, "Games"), os.path.join(home, "Emulators")]
    portable_bases += [env[k] for k in ("PROGRAMFILES", "PROGRAMFILES(X86)", "PUBLIC") if env.get(k)]
    for drive in drive_roots or ():
        exact.append(os.path.join(drive, "RPCS3"))
        portable_bases += [os.path.join(drive, n) for n in ("", "Games", "Emulators", "Emulator", "PS3")]
    for base in (launcher_dir, cwd):
        if base:
            portable_bases += [base, os.path.dirname(os.path.abspath(base))]

    found, seen, scanned = [], set(), set()

    def add(path, **rules):
        if not _rpcs3_safe(path, path):
            return False
        key = os.path.normcase(os.path.realpath(path))
        if key in seen:
            return True
        candidate = _rpcs3_candidate(path, **rules)
        if candidate:
            seen.add(key)
            found.append(candidate)
        return candidate is not None

    for path in hints:
        add(path, hinted=True)
    for path in exact:
        if os.path.isabs(path):
            add(path, known=True)
    for bases, named_only in ((legacy_bases, False), (portable_bases, True)):
        for base in bases:
            if not os.path.isabs(base):
                continue
            base = os.path.normpath(base)
            if base in scanned:
                continue
            scanned.add(base)
            install = add(base, portable=named_only)
            for path in _rpcs3_children(base, named_only or install):
                add(path, portable=named_only)
    return found


def parse_games_yml(text):
    """games.yml lines 'TITLEID: path' (path quoted or not) -> [(title_id, path)]. No YAML library: comments, blank
    lines and '---' are ignored; double quotes take backslash escapes, single quotes double their quote."""
    out = []
    for line in text.splitlines():
        line = line.strip().lstrip("\ufeff")
        m = re.match(r"^['\"]?([A-Za-z0-9]{9})['\"]?\s*:\s*(.*)$", line)
        if not m:
            continue
        v = m.group(2).strip()
        if v[:1] == '"':
            body, esc = "", False
            for ch in v[1:]:
                if esc:
                    body += {"n": "\n", "t": "\t"}.get(ch, ch)
                    esc = False
                elif ch == "\\":
                    esc = True
                elif ch == '"':
                    break
                else:
                    body += ch
            v = body
        elif v[:1] == "'":
            body, k = "", 1
            while k < len(v):
                if v[k] == "'":
                    if v[k + 1:k + 2] == "'":
                        body += "'"
                        k += 2
                        continue
                    break
                body += v[k]
                k += 1
            v = body
        else:
            v = re.split(r"\s+#", v, 1)[0].strip()
        if v:
            out.append((m.group(1).upper(), v))
    return out


def _tree_bytes(path, base, allowed):
    """Size of a save folder from directory entries (no file is opened; links are not followed)."""
    total, stack = 0, [path]
    while stack:
        d = stack.pop()
        for _n, p in _ls(d, base):
            if not allowed(p):
                continue
            try:
                st = os.lstat(p)
            except OSError:
                continue
            if stat.S_ISDIR(st.st_mode):
                stack.append(p)
            elif stat.S_ISREG(st.st_mode):
                total += st.st_size
    return total


def _rpcs3_sfo(folder, allowed):
    path = os.path.join(folder, "PARAM.SFO")
    if not allowed(path) or not os.path.isfile(path):
        return {}, None
    try:
        with open(path, "rb") as f:
            return _pick(read_param_sfo(f.read(1 << 20))), None
    except FileNotFoundError:
        return {}, None
    except (OSError, ValueError):
        return {}, "unreadable PARAM.SFO"


def scan_rpcs3(folder, catalog=None):
    """Read one install. `items` feeds the library using discover() shapes and source='rpcs3'.

    `disc_folders` keeps the original games.yml registrations. `discs`, `installs` and `saves` report metadata for
    catalogue IDs, including incomplete registered discs and installed data that cannot be used as an update.
    Save metadata comes from the folder and PARAM.SFO. Save payloads are never opened.
    """
    cat = catalog or load()
    ids = set()
    for e in cat["games"]:
        ids.update(i.upper() for i in _flat_ids(e))
        for c in e.get("children", []):
            ids.update(i.upper() for i in _flat_ids(c))
    folder = _rpcs3_hint(folder)
    out = {"folder": folder, "items": [], "disc_folders": [], "discs": [], "installs": [], "saves": [], "problems": []}
    if not _rpcs3_safe(folder, folder):
        return out
    games_yml, hdd = _rpcs3_layout(folder)
    seen_eb = set()

    def allowed(path):
        return _rpcs3_safe(path, folder) and (not hdd or _rpcs3_safe(path, hdd))

    def add_eboots(parent):
        for rel in (("USRDIR", "EBOOT.elf"), ("PS3_GAME", "USRDIR", "EBOOT.elf")):
            p = _ci_path(parent, rel, allowed)
            if not p or p in seen_eb or not os.path.isfile(p) or not _elf_ok(p):
                continue
            seen_eb.add(p)
            try:
                size, sha = os.path.getsize(p), _sha256(p)
            except OSError:
                continue
            out["items"].append({"kind": "eboot", "path": p, "sha256": sha, "size_hint": size, "source": "rpcs3"})

    if games_yml:
        try:
            with open(games_yml, encoding="utf-8", errors="replace") as f:
                entries = parse_games_yml(f.read(4 << 20))
        except OSError:
            entries = []
        out["disc_folders"] = entries
        for tid, value in entries:
            if tid not in ids:
                continue
            p = _rpcs3_path(folder, value)
            if not allowed(p):
                continue
            info = {"serial": tid, "path": p, "is_iso": False, "has_ps3_game": False, "has_psn_game": False,
                    "title_id": None, "version": None, "app_ver": None}
            out["discs"].append(info)
            if p.lower().endswith(".iso") and os.path.isfile(p):
                info.update(is_iso=True, has_ps3_game=True)
                sfo, enc, why = iso_sfo_why(p)
                if sfo:
                    info.update(title_id=sfo.get("TITLE_ID"), version=sfo.get("VERSION"), app_ver=sfo.get("APP_VER"))
                    out["items"].append({"kind": "iso", "path": p, "title_id": sfo.get("TITLE_ID"),
                                         "version": sfo.get("APP_VER"), "sfo": sfo, "encrypted": enc,
                                         "icon": None, "background": None, "source": "rpcs3"})
                else:
                    out["problems"].append(iso_skip_line(p, why))
                continue
            if not os.path.isdir(p):
                continue
            ps3 = _ci_path(p, ("PS3_GAME",), allowed)
            usr = _ci_path(p, ("USRDIR",), allowed)
            info["has_ps3_game"] = bool(ps3 and os.path.isdir(ps3))
            info["has_psn_game"] = bool(not info["has_ps3_game"] and usr and os.path.isdir(usr))
            add_eboots(p)
            r = sfo_from_folder(p, allowed)
            if not r:
                continue
            kind, sfo, sfo_path = r
            kind = folder_kind(kind, p, sfo)
            info.update(title_id=sfo.get("TITLE_ID"), version=sfo.get("VERSION"), app_ver=sfo.get("APP_VER"))
            it = {"kind": kind, "path": p, "title_id": sfo.get("TITLE_ID"), "version": sfo.get("APP_VER"), "sfo": sfo,
                  "category": sfo.get("CATEGORY"), "source": "rpcs3"}
            sfo_dir = os.path.dirname(sfo_path)
            it["gap"] = folder_gap(sfo_dir, allowed)
            for key, nm in (("icon", "ICON0.PNG"), ("background", "PIC1.PNG")):
                q = _ci_path(sfo_dir, (nm,), allowed)
                it[key] = q if q and _isfile(q) else None
            out["items"].append(it)
    if hdd:
        game_root = os.path.join(hdd, "game")
        for name, p in _ls(game_root, folder) if allowed(game_root) else ():
            if name[:9].upper() not in ids or not allowed(p) or not _isdir(p, folder):
                continue
            sfo, error = _rpcs3_sfo(p, allowed)
            cat_ = sfo.get("CATEGORY")
            is_update = cat_ == "GD" or sfo.get("APP_VER") is not None
            installed = {"name": name, "path": p, "title_id": sfo.get("TITLE_ID"), "app_ver": sfo.get("APP_VER"),
                         "kind": "update" if is_update else "game_data"}
            if error:
                installed["sfo_error"] = error
            out["installs"].append(installed)
            # APP_VER can stand in for a missing category. A stated non-game/update category remains report-only.
            if name.upper() not in ids or (cat_ not in ("HG", "GD") and not (cat_ is None and is_update)):
                continue
            # a PSN (NP..) game's update installs over the game in the same game/<ID> folder; if its PARAM.SFO
            # says GD there (UNVERIFIED which one RPCS3 leaves), the folder is still the game itself, now updated.
            # A disc (BC..) game's GD folder is only its update.
            tid_ = (sfo.get("TITLE_ID") or name).upper()
            kind_ = "psn" if cat_ == "HG" or (cat_ == "GD" and not tid_.startswith("BC")) else "update_folder"
            out["items"].append({"kind": kind_, "path": p,
                                 "title_id": sfo.get("TITLE_ID") or name, "version": sfo.get("APP_VER"), "sfo": sfo,
                                 "category": cat_, "source": "rpcs3", "icon": None, "background": None,
                                 "gap": folder_gap(p, allowed)})
            add_eboots(p)
        home = os.path.join(hdd, "home")
        for user, up in _ls(home, folder) if allowed(home) else ():
            # fixed name: the user folder itself is never listed (it holds exdata)
            savedata = os.path.join(up, "savedata")
            for name, p in _ls(savedata, folder) if allowed(savedata) else ():
                if name[:9].upper() not in ids or not allowed(p) or not _isdir(p, folder):
                    continue
                try:
                    mtime = os.stat(p).st_mtime
                except OSError:
                    continue
                sfo, _error = _rpcs3_sfo(p, allowed)
                out["saves"].append({"user": user, "dir": name, "bytes": _tree_bytes(p, folder, allowed), "path": p,
                                     "mtime": mtime, "title_id": sfo.get("TITLE_ID")})
    return out


def import_save(src_dir, dest_root):
    """Copy one save folder to dest_root/<its name>. Never moves, never overwrites, skips links and licence paths.
    Returns {ok, reason, dest}. scan never calls it; the UI calls it on the player's opt-in."""
    name = os.path.basename(os.path.normpath(src_dir))
    dest = os.path.join(dest_root, name)
    if not name or name in (".", "..") or _forbidden(src_dir):
        return {"ok": False, "reason": "That folder cannot be imported", "dest": None}
    if not os.path.isdir(src_dir):
        return {"ok": False, "reason": "The save folder is missing", "dest": dest}
    if os.path.lexists(dest):
        return {"ok": False, "reason": "A save with this name already exists; nothing was changed", "dest": dest}
    tmp = os.path.join(dest_root, f".{name}.{os.getpid()}.importing")
    try:
        os.makedirs(dest_root, exist_ok=True)

        def ignore(d, names):
            return [n for n in names if _forbidden(os.path.join(d, n)) or os.path.islink(os.path.join(d, n))]
        shutil.copytree(src_dir, tmp, ignore=ignore)
        os.rename(tmp, dest)
    except (OSError, shutil.Error) as ex:
        shutil.rmtree(tmp, ignore_errors=True)
        return {"ok": False, "reason": f"Copy failed: {ex.__class__.__name__}", "dest": dest}
    return {"ok": True, "reason": None, "dest": dest}


# ------------------------------------------------------------------------------------------------ game settings files
# Shared display and control settings (launcher-plan.md "Shared display and control settings", 2026-11-09). The
# games read <data>/shared/<file> first, then <data>/<game id>/<file>; a key in the game's own file wins (port/rc/
# rc_settings.h, rc_display_ini.h, rc_keybinds.h). This engine is the only writer of the shared files; the games write
# only their own. Every write is read-modify-write: the key's line is replaced in place, every other line (comments,
# foreign keys, other sections) is kept byte for byte, and the file is replaced atomically.
#   <data> = the launcher's folder when kz3-install.ini there (or one level up) says [install] portable = 1, else
#            %APPDATA%\Qwark's Awakening, else the working folder (the games' rule, rc_settings.h; ASSUMPTION: the
#            launcher sits in the install root, beside the marker). --data DIR names it.
# Only the keys every game has are settable (SETTINGS). An --unset per-game key is kept as a "# (shared) " comment
# line (RC_INI_SHARED_MARK in rc_settings.h), so the game follows the shared file; a later set reuses that line.
PRODUCT = "Qwark's Awakening"     # names.py PRODUCT (test_catalog checks they agree); the games' APPDATA folder
SHARED_FOLDER = "shared"          # rc_settings.h RC_SETTINGS_SHARED_FOLDER
SHARED_MARK = "# (shared) "       # rc_settings.h RC_INI_SHARED_MARK
ONOFF = ("on", "off")
SIZE_WORDS = ("720p", "900p", "1080p", "1440p", "2160p", "4k")   # rsx_window_size.h presets (and WxH)
# Key positions (libs/input/pad_keybinds.h pad_kb_keys, KZ3 patch 2061: US key legends).
KEY_NAMES = (["Mouse1", "Mouse2", "Mouse3", "Mouse4", "Mouse5", "Backspace", "Tab", "Enter", "Pause", "CapsLock",
              "Escape", "Space", "PageUp", "PageDown", "End", "Home", "Left", "Up", "Right", "Down", "Insert", "Delete"]
             + [str(i) for i in range(10)] + [chr(c) for c in range(ord("A"), ord("Z") + 1)]
             + [f"Numpad{i}" for i in range(10)]
             + ["NumpadMultiply", "NumpadAdd", "NumpadSubtract", "NumpadDecimal", "NumpadDivide"]
             + [f"F{i}" for i in range(1, 13)]
             + ["LeftShift", "RightShift", "LeftCtrl", "RightCtrl", "LeftAlt", "RightAlt", "Semicolon", "Equals",
                "Comma", "Minus", "Period", "Slash", "Grave", "LeftBracket", "Backslash", "RightBracket", "Apostrophe",
                "Oem102"])
_KEY_BY_LOWER = {k.lower(): k for k in KEY_NAMES}
# pad_kb_key_by_name's other spellings, written back under the file's own names
_KEY_BY_LOWER.update({"return": "Enter", "esc": "Escape", "lshift": "LeftShift", "rshift": "RightShift",
                      "lctrl": "LeftCtrl", "leftcontrol": "LeftCtrl", "rctrl": "RightCtrl", "rightcontrol": "RightCtrl",
                      "lalt": "LeftAlt", "ralt": "RightAlt", "leftmouse": "Mouse1", "mouseleft": "Mouse1",
                      "rightmouse": "Mouse2", "mouseright": "Mouse2", "middlemouse": "Mouse3", "mousemiddle": "Mouse3"})
# Settable keys: "<section>.<key>" -> (file, kind, default). kind: a tuple of words, "size", "keys", "number" or "stops"
# (0..2, the FSR 1 sharpness of KZ3 2145).
# Defaults: what a game uses when neither file has the key (display: rsx_null_backend.c and the R&C Fit default in
# rc_display_ini.h; keys and [mouse]: rc_keybinds.h rc_kb_base_keys / RC_KB_MOUSE_DEFAULT).
SETTINGS = {
    "display.mode": ("display.ini", ("windowed", "borderless", "fullscreen"), "windowed"),
    "display.size": ("display.ini", "size", "1280x720"),
    "display.scaling": ("display.ini", ("fit", "stretch"), "fit"),
    "display.filter": ("display.ini", ("bilinear", "nearest"), "bilinear"),
    "display.vsync": ("display.ini", ONOFF, "on"),
    "display.upscale": ("display.ini", ("none", "fsr1"), "none"),
    "display.upscale_sharpness": ("display.ini", "stops", "0.2"),
    "keyboard.ls_up": ("keybinds.ini", "keys", "W"),
    "keyboard.ls_down": ("keybinds.ini", "keys", "S"),
    "keyboard.ls_left": ("keybinds.ini", "keys", "A"),
    "keyboard.ls_right": ("keybinds.ini", "keys", "D"),
    "keyboard.rs_up": ("keybinds.ini", "keys", "Up, Numpad8"),
    "keyboard.rs_down": ("keybinds.ini", "keys", "Down, Numpad2"),
    "keyboard.rs_left": ("keybinds.ini", "keys", "Left, Numpad4"),
    "keyboard.rs_right": ("keybinds.ini", "keys", "Right, Numpad6"),
    "keyboard.cross": ("keybinds.ini", "keys", "Space, Enter"),
    "keyboard.start": ("keybinds.ini", "keys", "Escape, P"),
    "mouse.look": ("keybinds.ini", ONOFF, "off"),
    "mouse.sensitivity": ("keybinds.ini", "number", "2.5"),
    "mouse.zoom_sensitivity": ("keybinds.ini", "number", "1"),
    "mouse.invert_y": ("keybinds.ini", ONOFF, "off"),
}
SETTINGS_FILES = ("display.ini", "keybinds.ini")
# The runtime's readers: display.ini takes a key's first line (rsx_dm_ini_value), keybinds.ini its last (cellPad's
# parser). A write leaves one line per key, so both agree. Trailing "# comments" are kept only in keybinds.ini (its
# parser cuts them; the display parser does not).
_FILE_RULES = {"display.ini": {"comments": False},
               "keybinds.ini": {"comments": True, "first_section": "keyboard"}}
_SHARED_HEAD = {
    "display.ini": ("# Display settings of every game (the launcher's Settings > All games; written by the launcher).\n"
                    "# A game's own display.ini (in its folder beside this one) wins for each key it has. The games read\n"
                    "# mode, size, scaling, filter, vsync and upscale from here; the window's place stays per game.\n"),
    "keybinds.ini": ("# Key bindings and mouse of every game (the launcher's Settings > All games; written by the launcher).\n"
                     "# A game's own keybinds.ini (in its folder beside this one) wins for each line it has. The games\n"
                     "# read only the inputs every game has (ls_*, rs_*, cross, start) and [mouse] from here.\n"),
}


def _portable_dir(d):
    try:
        with open(os.path.join(d, "kz3-install.ini"), encoding="utf-8", errors="replace") as f:
            t = f.read(1 << 16)
    except OSError:
        return False
    v = ini_get(t, "install", "portable")
    return v == "1"


def default_data_dir(env=None, launcher_dir=None):
    """The games' data folder as rc_settings.h finds it (see the block comment above)."""
    env = os.environ if env is None else env
    base = os.path.abspath(launcher_dir or os.path.join(HERE, "..", ".."))
    for d in (base, os.path.dirname(base)):
        if _portable_dir(d):
            return d
    if env.get("APPDATA"):
        return os.path.join(env["APPDATA"], PRODUCT)
    return os.getcwd()


def settings_folder(data, game=None):
    """<data>/shared or <data>/<game id> (game ids as rc_settings_game_folder: 1..31 of [a-z0-9_-], never "shared")."""
    if game is None:
        return os.path.join(data, SHARED_FOLDER)
    if not re.fullmatch(r"[a-z0-9_-]{1,31}", game or "") or game == SHARED_FOLDER:
        raise ValueError(f"not a game id: {game!r}")
    return os.path.join(data, game)


def _lines(text):
    return text.splitlines(keepends=True)


def _split_line(line):
    """-> (indent, body without the newline, newline)."""
    body = line.rstrip("\r\n")
    nl = line[len(body):]
    stripped = body.lstrip(" \t")
    return body[:len(body) - len(stripped)], stripped, nl


def _section_of(stripped):
    s = stripped.rstrip(" \t")
    if s.startswith("["):
        r = s.find("]")
        if r > 0:
            return s[1:r].strip().lower()
        return ""
    return None


def _key_of(stripped):
    """The key of an active "key = value" line (lower case), else None."""
    if not stripped or stripped[0] in "#;[":
        return None
    q = stripped.find("=")
    if q <= 0:
        return None
    return stripped[:q].strip().lower()


def _marked_key(stripped):
    """The key of a "# (shared) key = value" line, else None."""
    if not stripped.startswith(SHARED_MARK.rstrip()):
        return None
    return _key_of(stripped[len(SHARED_MARK.rstrip()):].lstrip(" \t"))


def _value_of(stripped, comments):
    v = stripped[stripped.find("=") + 1:]
    if comments:
        for c in "#;":
            i = v.find(c)
            if i >= 0:
                v = v[:i]
    return v.strip(" \t\r")


def ini_get(text, section, key, last=False, comments=True, first_section=None):
    """The value of key in [section] (no case), or None. last=True: the last line wins (keybinds.ini)."""
    sec, key, found = (first_section or "").lower(), key.lower(), None
    section = section.lower()
    for line in _lines(text or ""):
        _, s, _ = _split_line(line)
        hs = _section_of(s)
        if hs is not None:
            sec = hs
            continue
        if sec == section and _key_of(s) == key:
            found = _value_of(s, comments)
            if not last:
                return found
    return found


def _trailing_comment(stripped):
    v = stripped[stripped.find("=") + 1:]
    i = min([p for p in (v.find("#"), v.find(";")) if p >= 0], default=-1)
    return v[i:].rstrip(" \t\r") if i >= 0 else ""


def ini_edit(text, section, key, value, comments=True, first_section=None, head=""):
    """text with key in [section] set to value (value None: unset, the line kept as SHARED_MARK + line). One line per key
    stays; every other line is kept. A missing section is appended. -> new text."""
    lines = _lines(text or "")
    nl = "\r\n" if "\r\n" in (text or "") else "\n"
    sec, key, section = (first_section or "").lower(), key.lower(), section.lower()
    active, marked, last_in_sec, has_sec = [], [], None, False   # has_sec: an explicit [section] header
    for i, line in enumerate(lines):
        _, s, _ = _split_line(line)
        hs = _section_of(s)
        if hs is not None:
            sec = hs
            if sec == section:
                has_sec, last_in_sec = True, i
            continue
        if sec != section:
            continue
        if s:
            last_in_sec = i
        if _key_of(s) == key:
            active.append(i)
        elif _marked_key(s) == key:
            marked.append(i)
    out = list(lines)
    drop = set()

    def line_for(i, v):
        ind, s, end = _split_line(lines[i])
        if s.startswith(SHARED_MARK.rstrip()):
            s = s[len(SHARED_MARK.rstrip()):].lstrip(" \t")
        tc = _trailing_comment(s) if comments else ""
        return f"{ind}{key} = {v}" + (f"  {tc}" if tc else "") + (end or nl)

    if value is None:
        if active:
            ind, s, end = _split_line(lines[active[0]])
            out[active[0]] = f"{ind}{SHARED_MARK}{s}" + (end or nl)
            drop.update(active[1:])
    elif active:
        out[active[0]] = line_for(active[0], value)
        drop.update(active[1:])
    elif marked:
        out[marked[0]] = line_for(marked[0], value)
    elif has_sec:
        at = last_in_sec if last_in_sec is not None else -1
        if at >= 0 and not out[at].endswith(("\n", "\r")):
            out[at] += nl
        out.insert(at + 1, f"{key} = {value}{nl}")
    else:
        if not out:
            out.append(head.replace("\n", nl) if head else "")
        elif not out[-1].endswith(("\n", "\r")):
            out[-1] += nl
        if out and out[-1].strip():
            out.append(nl)
        out.append(f"[{section}]{nl}{key} = {value}{nl}")
    return "".join(x for i, x in enumerate(out) if i not in drop)


def check_setting(key, value):
    """A setting's value in its written form, or raise ValueError with a plain message."""
    if key not in SETTINGS:
        raise ValueError(f"unknown setting {key!r} (one of: {', '.join(SETTINGS)})")
    _, kind, _ = SETTINGS[key]
    v = str(value).strip()
    if isinstance(kind, tuple):
        lv = v.lower()
        if kind == ONOFF:
            lv = {"1": "on", "true": "on", "yes": "on", "0": "off", "false": "off", "no": "off"}.get(lv, lv)
        if lv not in kind:
            raise ValueError(f"{key}: give one of {', '.join(kind)}")
        return lv
    if kind == "size":
        lv = v.lower()
        if lv in SIZE_WORDS:
            return lv
        m = re.fullmatch(r"(\d{3,5})\s*x\s*(\d{3,5})", lv)
        if not m or not (320 <= int(m.group(1)) <= 16384 and 180 <= int(m.group(2)) <= 16384):
            raise ValueError(f"{key}: give WIDTHxHEIGHT (e.g. 1920x1080) or one of {', '.join(SIZE_WORDS)}")
        return f"{int(m.group(1))}x{int(m.group(2))}"
    if kind == "number":
        try:
            f = float(v)
        except ValueError:
            f = -1.0
        if not (0 < f < 1000):
            raise ValueError(f"{key}: give a number above 0 and below 1000")
        return f"{f:g}"
    if kind == "stops":
        try:
            f = float(v)
        except ValueError:
            f = -1.0
        if not (0 <= f <= 2):
            raise ValueError(f"{key}: give a number from 0 (sharpest) to 2")
        return f"{f:g}"
    if kind == "keys":
        parts = [p.strip() for p in v.split(",")] if v else []
        if not parts or len(parts) > 2:
            raise ValueError(f"{key}: give one or two keys, e.g. \"W\" or \"Up, Numpad8\" (or none)")
        names = []
        for p in parts:
            if p.lower() == "none" or p == "":
                names.append("none")
            elif p.lower() in _KEY_BY_LOWER:
                names.append(_KEY_BY_LOWER[p.lower()])
            else:
                raise ValueError(f"{key}: unknown key {p!r}")
        if names == ["none", "none"] or names == ["none"]:
            return "none"
        if len(names) == 2 and names[1] == "none":
            names = names[:1]
        return ", ".join(names)
    raise ValueError(f"{key}: no rule")


_BOM = "\ufeff"


def _read_text(path):
    """The file's text (a UTF-8 BOM kept as its first character, bytes that are not UTF-8 kept as they are), or None."""
    try:
        with open(path, "rb") as f:
            b = f.read(1 << 20)
    except OSError:
        return None
    return b.decode("utf-8", "surrogateescape")


def _write_text(path, text):
    d = os.path.dirname(os.path.abspath(path))
    os.makedirs(d, exist_ok=True)
    tmp = os.path.join(d, f".{os.path.basename(path)}.{os.getpid()}.tmp")
    try:
        with open(tmp, "wb") as f:
            f.write(text.encode("utf-8", "surrogateescape"))
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)


def _file_values(text, fname):
    rules = _FILE_RULES[fname]
    out = {}
    text = text[1:] if text.startswith(_BOM) else text
    for k, (f, _, _) in SETTINGS.items():
        if f != fname:
            continue
        sec, key = k.split(".", 1)
        v = ini_get(text, sec, key, last=fname == "keybinds.ini", comments=rules["comments"],
                    first_section=rules.get("first_section"))
        if v is not None:
            out[k] = v
    return out


def folder_settings(folder):
    """The settable keys a settings folder's files hold: {key: value as written}."""
    out = {}
    for fname in SETTINGS_FILES:
        t = _read_text(os.path.join(folder, fname))
        if t is not None:
            out.update(_file_values(t, fname))
    return out


def setting_game_ids(cat=None):
    cat = cat or load()
    return [i for e in cat["games"] for i in [e["id"]] + [c["id"] for c in e.get("children", [])]]


def read_settings(data, games):
    """-> {data, shared_folder, defaults, shared: {key: value}, games: {id: {key: value}}} (only keys a file has)."""
    return {"data": data, "shared_folder": settings_folder(data), "defaults": {k: v[2] for k, v in SETTINGS.items()},
            "shared": folder_settings(settings_folder(data)),
            "games": {g: folder_settings(settings_folder(data, g)) for g in games}}


def set_setting(data, key, value=None, game=None, unset=False):
    """Set (or with unset=True leave to the shared file / the default) one key in the shared file (game None) or a
    game's own file. Raises ValueError with a plain message. -> the value written (None when unset)."""
    if key not in SETTINGS:
        raise ValueError(f"unknown setting {key!r} (one of: {', '.join(SETTINGS)})")
    v = None if unset else check_setting(key, value)
    fname = SETTINGS[key][0]
    rules = _FILE_RULES[fname]
    path = os.path.join(settings_folder(data, game), fname)
    old = _read_text(path)
    if unset and old is None:
        return None   # nothing to leave to the shared file
    sec, k = key.split(".", 1)
    head = _SHARED_HEAD[fname] if game is None else ""
    bom = _BOM if (old or "").startswith(_BOM) else ""
    new = bom + ini_edit((old or "")[len(bom):], sec, k, v, comments=rules["comments"],
                         first_section=rules.get("first_section"), head=head)
    if new != (old or ""):
        _write_text(path, new)
    return v


# ------------------------------------------------------------------------------------------------ library.json
def read_library(path):
    try:
        with open(path, encoding="utf-8") as f:
            d = json.load(f)
        return d if d.get("schema") == 1 else None
    except (OSError, ValueError):
        return None


def make_library(games, catalog=None, prior=None):
    """`prior` (a library.json dict) lends its `locations` and `prefs` blocks, so a rescan never drops a location
    setting or a launcher preference; the games from scan() already carry their `overrides`."""
    cat = catalog or load()
    lib = {"schema": 1, "port_version": cat.get("port_version", "0.1.0"),
           "generated": datetime.datetime.now().astimezone().isoformat(timespec="seconds"), "games": games}
    if getattr(games, "problems", None):
        lib["scan_problems"] = list(games.problems)     # the files the scan skipped, each with its reason
    if isinstance((prior or {}).get("locations"), dict) and prior["locations"]:
        lib["locations"] = dict(prior["locations"])
    if isinstance((prior or {}).get("prefs"), dict) and prior["prefs"]:
        lib["prefs"] = dict(prior["prefs"])
    if isinstance((prior or {}).get("unofficial_exes"), dict) and prior["unofficial_exes"]:
        lib["unofficial_exes"] = dict(prior["unofficial_exes"])
    refresh_unofficial(lib)
    return lib


def write_library(path, lib):
    """Atomic: write a temp file in the same folder, fsync, then replace."""
    d = os.path.dirname(os.path.abspath(path))
    os.makedirs(d, exist_ok=True)
    tmp = os.path.join(d, f".{os.path.basename(path)}.{os.getpid()}.tmp")
    try:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(lib, f, indent=1, ensure_ascii=False)
            f.write("\n")
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)


# ------------------------------------------------------------------------------------------------ unofficial recomps
# ENHANCEMENT (launch only): other projects' recompiled games the player already has. Off by default
# (pref "unofficial"); when on, library.json carries an "unofficial" list (the known entries of data/titles/unofficial.json
# plus the exe the player chose, kept in "unofficial_exes"). Nothing is downloaded, built, patched or written in their
# folder: the launcher only starts the chosen exe from its own folder, as it starts the port's games.
def unofficial_known(path=None):
    try:
        with open(path or UNOFFICIAL_PATH, encoding="utf-8") as f:
            d = json.load(f)
        return [e for e in d.get("entries", []) if isinstance(e, dict) and isinstance(e.get("id"), str)]
    except (OSError, ValueError):
        return []


def unofficial_entry(known, exe):
    """One list entry: the data file's fields plus the chosen exe, its state (not_set_up | ready | missing) and, when
    the file's name differs from the README's, a warning (the pick is still allowed)."""
    e = {k: v for k, v in known.items()}
    e["unofficial"] = True
    e["exe"] = exe or None
    warn = None
    if not exe:
        e["state"], e["reason"] = "not_set_up", "Not set up: choose the game's .exe"
    elif not os.path.isfile(exe):
        e["state"], e["reason"] = "missing", "The chosen program is not there any more. Choose it again."
    else:
        e["state"], e["reason"] = "ready", "Ready to start"
        want = known.get("exe_name")
        if want and os.path.basename(exe).lower() != want.lower():
            warn = f"The README of {known.get('project', 'that project')} names {want}; you chose {os.path.basename(exe)}."
    e["warning"] = warn
    return e


def refresh_unofficial(lib, path=None):
    """Make lib['unofficial'] match the pref: absent when off (library.json is then as it always was)."""
    if (lib.get("prefs") or {}).get("unofficial") != "on":
        lib.pop("unofficial", None)
        return
    chosen = lib.get("unofficial_exes") or {}
    lib["unofficial"] = [unofficial_entry(k, chosen.get(k["id"])) for k in unofficial_known(path)]


def set_unofficial_exe(lib, uid, path, known=None):
    """-> (error text or None, warning or None). Validates only that the file exists, is not a never-read file and
    ends in .exe; an unexpected name is a warning."""
    kn = next((k for k in (known if known is not None else unofficial_known()) if k["id"] == uid), None)
    if kn is None:
        return f"Unknown unofficial game id: {uid}", None
    p = os.path.abspath(os.path.expanduser(path))
    if _forbidden(p):
        return "That place is never read or written (licence or firmware files)", None
    if not os.path.isfile(p):
        return f"Not a file: {p}", None
    if not p.lower().endswith(".exe"):
        return f"Choose the game's .exe (the README names {kn.get('exe_name', 'its exe')}).", None
    ex = dict(lib.get("unofficial_exes") or {})
    ex[uid] = p
    lib["unofficial_exes"] = ex
    refresh_unofficial(lib)
    return None, unofficial_entry(kn, p)["warning"]


def clear_unofficial_exe(lib, uid):
    ex = dict(lib.get("unofficial_exes") or {})
    ex.pop(uid, None)
    if ex:
        lib["unofficial_exes"] = ex
    else:
        lib.pop("unofficial_exes", None)
    refresh_unofficial(lib)


# ------------------------------------------------------------------------------------------------ CLI
def _find_game(lib, gid):
    for g in lib["games"]:
        if g["id"] == gid:
            return g
        for c in g.get("children", []):
            if c["id"] == gid:
                return c
    return None


def _print_game(g):
    print(f"{g['id']:<11} {g['state']:<15} {g['reason']}")
    for slot in OVERRIDE_SLOTS:
        path = (g.get("files") or {}).get(slot)
        if path:
            print(f"  {slot:<9} {path} ({(g.get('sources') or {}).get(slot, 'found')})")
    for slot, path in (g.get("suggested") or {}).items():
        print(f"  suggested {slot}: {path}")


def _edit_library(path, edit):
    """Read (or start) library.json, let `edit(lib, cat)` change overrides/locations (it returns an error text or
    None), rescan with the result, write atomically -> (exit code, lib)."""
    cat = load()
    lib = read_library(path)
    if lib is None:
        lib = make_library(scan([], None, cat), cat)
    err = edit(lib, cat)
    if err:
        print(err, file=sys.stderr)
        return BAD_OPTIONS, lib
    find = (lib.get("locations") or {}).get("rpcs3_auto") is not False
    new = make_library(scan([], lib, cat, find=find), cat, lib)
    write_library(path, new)
    return 0, new


# ------------------------------------------------------------------------------------------------ online settings
# The shared online settings (docs/ONLINE.md; folder "PS3Recomp", the same for the sister ports): player-wide online
# values in one shared folder for every port's games: repsn.ini [repsn] enabled, server, name; community.ini [community]
# enabled, active and [preset NAME] address, name. One method at a time: choosing one sets the other's enabled to 0 in the same save. Files are
# untrusted input (64 KB, 512-byte lines, unknown keys kept and counted); every write re-reads first, keeps comments and
# keys it does not own, and replaces the file atomically (temp file, fsync, os.replace). Neither file ships a host.
ONLINE_FOLDER = "PS3Recomp"
ONLINE_MAX_BYTES = 64 << 10
ONLINE_MAX_LINE = 512
ONLINE_NAME = re.compile(r"[A-Za-z0-9_-]{3,16}")
ONLINE_PRESET = re.compile(r"[a-z0-9_-]{1,32}")
ONLINE_HOST = re.compile(r"(?:\[[0-9A-Fa-f:.]+\]|[A-Za-z0-9](?:[A-Za-z0-9.-]{0,252}[A-Za-z0-9])?)(?::(\d{1,5}))?")
ONLINE_KEYS = {"repsn.ini": {"repsn": ("enabled", "server", "name", "comm_id", "p2p_port", "report_rtt")},
               "community.ini": {"community": ("enabled", "active"), "preset": ("address", "name")}}
ONLINE_HEAD = {
    "repsn.ini": ("# re-psn settings shared by every game (written by the launcher and the games' menus; a hand edit\n"
                  "# works too). Only one online method is on at a time: re-psn here or a community server in\n"
                  "# community.ini. Each game's own repsn.ini keeps its own values.\n"),
    "community.ini": ("# Community server settings shared by every game. Port-exclusive features do not work on a\n"
                      "# community server. Only one online method is on at a time: a community server here or re-psn\n"
                      "# in repsn.ini. Add a [preset NAME] section per server; [community] active names the one in use.\n"),
}


def online_dir(env=None, launcher_dir=None):
    """The shared online folder: $PS3RECOMP_SHARED_DIR (then KZ3's $KZ3_SHARED_DIR) for tests and one-off runs; a
    portable install's <install root>/shared; %APPDATA%\\PS3Recomp on Windows; $XDG_CONFIG_HOME/ps3recomp (else
    .config/ps3recomp in the home folder) elsewhere."""
    env = os.environ if env is None else env
    for k in ("PS3RECOMP_SHARED_DIR", "KZ3_SHARED_DIR"):
        if env.get(k):
            return os.path.abspath(env[k])
    base = os.path.abspath(launcher_dir or os.path.join(HERE, "..", ".."))
    if _portable_dir(base):
        return os.path.join(base, SHARED_FOLDER)
    if os.name == "nt" or env.get("APPDATA"):
        if env.get("APPDATA"):
            return os.path.join(env["APPDATA"], ONLINE_FOLDER)
    xdg = env.get("XDG_CONFIG_HOME") or os.path.join(env.get("HOME") or os.path.expanduser("~"), ".config")
    return os.path.join(xdg, ONLINE_FOLDER.lower())


def _online_read(path):
    """-> (text, rejected line count). A file over 64 KB is refused (ValueError); lines over 512 bytes are dropped
    from what is read (and kept as they are on a write: they are not ours)."""
    try:
        with open(path, "rb") as f:
            raw = f.read(ONLINE_MAX_BYTES + 1)
    except OSError:
        return "", 0
    if len(raw) > ONLINE_MAX_BYTES:
        raise ValueError(f"{os.path.basename(path)} is larger than 64 KB; it was left alone")
    return raw.decode("utf-8", "surrogateescape").lstrip("﻿"), 0


def _online_sections(text):
    """-> ({section: {key: value}}, rejected): sections lower case, the last value of a key wins, unknown keys
    counted as rejected, over-long lines skipped."""
    out, sec, rejected = {}, "", 0
    for line in _lines(text):
        if len(line.encode("utf-8", "surrogateescape")) > ONLINE_MAX_LINE:
            rejected += 1
            continue
        _, s, _ = _split_line(line)
        hs = _section_of(s)
        if hs is not None:
            sec = hs
            out.setdefault(sec, {})
            continue
        k = _key_of(s)
        if k is None:
            continue
        kind = "preset" if sec.startswith("preset ") else sec
        known = [x for f in ONLINE_KEYS.values() for x in f.get(kind, ())]
        if k not in known:
            rejected += 1
        out.setdefault(sec, {})[k] = _value_of(s, True)
    return out, rejected


def _on(v):
    return str(v or "").strip().lower() in ("1", "on", "true", "yes")


def get_online(folder):
    """The shared online settings as the launcher shows them."""
    rt, _ = _online_read(os.path.join(folder, "repsn.ini"))
    ct, _ = _online_read(os.path.join(folder, "community.ini"))
    r, rr = _online_sections(rt)
    c, cr = _online_sections(ct)
    rp, cm = r.get("repsn", {}), c.get("community", {})
    presets = [{"name": s[len("preset "):].strip(), "address": v.get("address", ""), "player_name": v.get("name", "")}
               for s, v in c.items() if s.startswith("preset ")]
    on_r, on_c = _on(rp.get("enabled")), _on(cm.get("enabled"))
    method = "both" if on_r and on_c else "repsn" if on_r else "community" if on_c else "off"
    return {"folder": folder, "method": method, "rejected": rr + cr,
            "repsn": {"enabled": on_r, "server": rp.get("server", ""), "name": rp.get("name", "")},
            "community": {"enabled": on_c, "active": cm.get("active", ""), "presets": presets}}


def _online_address(v, what):
    v = (v or "").strip()
    m = ONLINE_HOST.fullmatch(v)
    if not m or (m.group(1) and not 1 <= int(m.group(1)) <= 65535):
        raise ValueError(f"{what}: give a host name or address, with :port if it is not 36100")
    return v


def _drop_section(text, section):
    out, skip = [], False
    for line in _lines(text):
        _, s, _ = _split_line(line)
        hs = _section_of(s)
        if hs is not None:
            skip = hs == section
        if not skip:
            out.append(line)
    return "".join(out)


def set_online(folder, method=None, server=None, name=None, preset=None, address=None, preset_name=None,
               delete_preset=None, active=None):
    """Change the shared online files (read again right before the change) -> get_online(folder). ValueError on a
    bad value; nothing is written then."""
    rp, cp = os.path.join(folder, "repsn.ini"), os.path.join(folder, "community.ini")
    rt, _ = _online_read(rp)
    ct, _ = _online_read(cp)
    r0, c0 = rt, ct
    if server is not None:
        rt = ini_edit(rt, "repsn", "server", _online_address(server, "re-psn server"), head=ONLINE_HEAD["repsn.ini"])
    if name is not None:
        if not ONLINE_NAME.fullmatch(name.strip()):
            raise ValueError("Online name: 3 to 16 letters, digits, - or _")
        rt = ini_edit(rt, "repsn", "name", name.strip(), head=ONLINE_HEAD["repsn.ini"])
    if preset is not None:
        if not ONLINE_PRESET.fullmatch(preset):
            raise ValueError("Preset name: 1 to 32 of a-z, 0-9, - and _")
        sec = f"preset {preset}"
        ct = ini_edit(ct, sec, "address", _online_address(address, "Server address"), head=ONLINE_HEAD["community.ini"])
        if preset_name:
            if not ONLINE_NAME.fullmatch(preset_name.strip()):
                raise ValueError("Online name: 3 to 16 letters, digits, - or _")
            ct = ini_edit(ct, sec, "name", preset_name.strip(), head=ONLINE_HEAD["community.ini"])
    if delete_preset is not None:
        ct = _drop_section(ct, f"preset {delete_preset}")
        if _online_sections(ct)[0].get("community", {}).get("active") == delete_preset:
            ct = ini_edit(ct, "community", "active", "", head=ONLINE_HEAD["community.ini"])
            ct = ini_edit(ct, "community", "enabled", "0", head=ONLINE_HEAD["community.ini"])
    if active is not None:
        if f"preset {active}" not in _online_sections(ct)[0]:
            raise ValueError("Choose a preset that exists")
        ct = ini_edit(ct, "community", "active", active, head=ONLINE_HEAD["community.ini"])
    if method is not None:
        if method not in ("off", "repsn", "community"):
            raise ValueError("method: off, repsn or community")
        rs, cs = _online_sections(rt)[0], _online_sections(ct)[0]
        if method == "repsn" and not (rs.get("repsn", {}).get("server") and rs.get("repsn", {}).get("name")):
            raise ValueError("Give the re-psn server and your online name first")
        act = cs.get("community", {}).get("active", "")
        if method == "community" and not (act and cs.get(f"preset {act}", {}).get("address")):
            raise ValueError("Add a community server preset and choose it first")
        # one method at a time: both files in the same save (a file that does not exist stays absent when off)
        if rt or method == "repsn":
            rt = ini_edit(rt, "repsn", "enabled", "1" if method == "repsn" else "0", head=ONLINE_HEAD["repsn.ini"])
        if ct or method == "community":
            ct = ini_edit(ct, "community", "enabled", "1" if method == "community" else "0",
                          head=ONLINE_HEAD["community.ini"])
    if rt != r0:
        _write_text(rp, rt)
    if ct != c0:
        _write_text(cp, ct)
    return get_online(folder)


# ------------------------------------------------------------------------------------------------ build and play
# `build` runs tools/release/firstrun.py (the build pipeline, launcher-plan.md phase 2) as a child process, one build
# at a time (an OS file lock beside library.json), passes its lines through unchanged (LOG / PROGRESS / REASON /
# STAGED / RESULT, which the launcher parses) and records the staged exe in library.json when it succeeds. This file
# stays standard-library only and imports no tools/release module (the embeddable Python's ._pth): firstrun.py is
# started by path. `play` starts a built game's exe with the player's EBOOT and game files and reports its exit code.
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
FIRSTRUN = os.path.join(HERE, "firstrun.py")
BUILD_LOCK = ".build.lock"


class BuildBusy(Exception):
    pass


# what a game's build is made from, so a rebuild is offered only when that changed. firstrun.py's stage step
# records it in build.json (`inputs`); every scan compares it with the files of this install.
_INPUTS_CACHE = {}
INPUT_WORDS = {"port": "the port's code for this game changed", "patches": "the recompiler or its runtime changed",
               "eboot": "your EBOOT.elf changed"}


def _hash_files(root, rels, h):
    for rel in sorted(set(rels)):
        p = os.path.join(root, *rel.split("/"))
        h.update(rel.encode() + b"\0")
        with open(p, "rb") as f:
            h.update(hashlib.sha256(f.read()).digest())


def _files_under(root, rel, skip=("__pycache__", "tests")):
    out, top = [], os.path.join(root, *rel.split("/"))
    for d, dirs, fs in os.walk(top):
        dirs[:] = [x for x in dirs if x not in skip]
        for n in fs:
            if not n.endswith((".pyc", ".pyo")):
                out.append(os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/"))
    return out


def build_inputs(root, profile, eboot_sha=None):
    """-> {"port", "patches", "eboot"} for one build profile, or None when `root` holds no port sources (a launcher
    without its build kit cannot tell). port = SHA-256 (16 hex) over port/common, port/rc's own files, port/rc/<profile>,
    cmake/, the profile's data/titles/<profile>_* tables and build_profiles.json entry, tools/spu; patches = the patch
    set (port/patches) and the toolkit commit of its stamp."""
    rc = os.path.join(root, "port", "rc")
    if not profile or not os.path.isfile(os.path.join(rc, "CMakeLists.txt")):
        return None
    key = (os.path.abspath(root), profile)
    if key not in _INPUTS_CACHE:
        rels = _files_under(root, "port/common") + _files_under(root, f"port/rc/{profile}") + \
            [f"port/rc/{n}" for n in os.listdir(rc) if os.path.isfile(os.path.join(rc, n))]
        for sub, pat in (("cmake", re.compile(r".*\.cmake$")), ("data/titles", re.compile(re.escape(profile) + r"_.*")),
                         ("tools/spu", re.compile(r".*\.py$|" + re.escape(profile) + r"_.*"))):
            d = os.path.join(root, *sub.split("/"))
            if os.path.isdir(d):
                rels += [f"{sub}/{n}" for n in os.listdir(d) if pat.fullmatch(n) and os.path.isfile(os.path.join(d, n))]
        h = hashlib.sha256()
        _hash_files(root, rels, h)
        try:
            with open(os.path.join(root, "data", "titles", "build_profiles.json"), encoding="utf-8") as f:
                prof = [p for p in json.load(f).get("profiles", []) if p.get("id") == profile]
        except (OSError, ValueError):
            prof = []
        h.update(json.dumps(prof, sort_keys=True).encode())
        ph = hashlib.sha256()
        pd = os.path.join(root, "port", "patches")
        for n in sorted(os.listdir(pd)) if os.path.isdir(pd) else []:
            if n.endswith(".patch"):
                with open(os.path.join(pd, n), "rb") as f:
                    ph.update(f.read())
        commit = ""
        for st in (os.path.join(root, "ps3recomp", ".rc-patchset"), os.path.join(root, "work", "ps3recomp-patched", ".rc-patchset")):
            try:
                with open(st, encoding="utf-8") as f:
                    commit = f.read().strip().partition("-")[2]
                break
            except OSError:
                pass
        _INPUTS_CACHE[key] = {"port": h.hexdigest()[:16], "patches": f"{ph.hexdigest()[:16]}-{commit}"}
    return dict(_INPUTS_CACHE[key], eboot=eboot_sha)


def inputs_changed(build, eboot_sha=None, root=None):
    """A build record against this install -> list of plain reasons (empty = nothing changed), or None when the
    record has no inputs (built before ) or this install cannot tell (no port sources)."""
    old = (build or {}).get("inputs")
    if not isinstance(old, dict):
        return None
    now = build_inputs(root or ROOT, build.get("profile"), eboot_sha or old.get("eboot"))
    if now is None:
        return [] if old else None
    return [INPUT_WORDS[k] for k in ("port", "patches", "eboot") if old.get(k) != now.get(k)]


class _FileLock:
    """An exclusive OS lock on a file (fcntl / msvcrt); released when the process ends, so a crash never leaves it."""

    def __init__(self, path):
        self.path, self.f = path, None

    def __enter__(self):
        os.makedirs(os.path.dirname(os.path.abspath(self.path)), exist_ok=True)
        self.f = open(self.path, "a+")
        try:
            if os.name == "nt":
                import msvcrt
                self.f.seek(0)
                msvcrt.locking(self.f.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(self.f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            self.f.close()
            raise BuildBusy()
        return self

    def __exit__(self, *a):
        try:
            if os.name == "nt":
                import msvcrt
                self.f.seek(0)
                msvcrt.locking(self.f.fileno(), msvcrt.LK_UNLCK, 1)
        except OSError:
            pass
        self.f.close()


def build_targets(lib, gid):
    """The game ids one `build --game gid` builds: the game itself, or each buildable game inside the Collection."""
    g = _find_game(lib, gid)
    if g is None:
        return None
    ok = ("ready_to_build", "built", "port_updated", "needs_attention")   # needs_attention: firstrun's check says why
    if g.get("children"):
        # the Collection builds the games inside it that can be built; one that needs attention would stop the run
        # before the next game, and its own Build (or run_build's REASON line) says what it is missing
        return [c["id"] for c in g["children"] if c.get("state") in ok[:3]]
    return [gid] if g.get("state") in ok else []


def default_build_folder(env=None):
    """<root>/games on Windows (beside the launcher); on Linux $XDG_DATA_HOME/qwarks-awakening/games, because an
    installed launcher's folder is not the player's to write (linux-launcher-plan.md)."""
    if not sys.platform.startswith("linux"):
        return os.path.join(ROOT, "games")
    env = os.environ if env is None else env
    base = env.get("XDG_DATA_HOME", "")
    if not os.path.isabs(base):
        base = os.path.join(os.path.expanduser("~"), ".local", "share")
    return os.path.join(base, "qwarks-awakening", "games")


def stage_folder(lib, gid):
    """Where a game's exe goes: locations.build (the player's build folder) or default_build_folder(), then the id."""
    base = ((lib or {}).get("locations") or {}).get("build") or default_build_folder()
    return os.path.join(base, gid)


def record_build(library, gid, stage, log=None):
    """Read <stage>/build.json (written by firstrun.py's stage step) into the game's library entry, then rescan."""
    with open(os.path.join(stage, "build.json"), encoding="utf-8") as f:
        b = json.load(f)
    rec = {"exe": os.path.join(stage, b["exe"]), "port_version": b.get("port_version"), "exe_sha256": b.get("exe_sha256"),
           "built_at": b.get("built_at"), "profile": b.get("profile"), "config": b.get("config"),
           "compiler": b.get("compiler"), "disc": b.get("disc") or None, "log": log,
           # build record: release, patch set, EBOOT hash and the inputs a later scan compares
           "release": b.get("release") or b.get("port_version"), "patch_set": b.get("toolkit_stamp"),
           "eboot_sha256": b.get("eboot_sha256"), "inputs": b.get("inputs"),
           # "none" (player build), "split" (<exe>.debug beside it, never published), "embedded" (developer)
           "debug_info": b.get("debug_info"), "debug_file": b.get("debug_file")}

    def edit(lib, cat):
        g = _find_game(lib, gid)
        if g is None:
            return f"Unknown game id: {gid}"
        g["build"] = rec
        return None
    return _edit_library(library, edit)


def build_config_args(lib, config=None, debug_info=None):
    """a player's build is Release (RelWithDebInfo's -O2 without -g: no debug information in the exe). With the
    debug_info pref (or --debug-info on) it is RelWithDebInfo and firstrun.py splits the debug information into
    <exe>.debug next to the exe (--split-debug). An explicit --config wins (developers)."""
    on = (debug_info or ((lib or {}).get("prefs") or {}).get("debug_info") or "off") == "on"
    if config:
        return ["--config", config] + (["--split-debug"] if on and config == "RelWithDebInfo" else [])
    return ["--config", "RelWithDebInfo", "--split-debug"] if on else ["--config", "Release"]


def run_build(library, gid, extra=(), out=sys.stdout, python=None, firstrun=FIRSTRUN):
    """One build (or the Collection's games in turn) under the build lock -> exit code (0 built, 1 failed, 2 usage
    or busy, 130 cancelled). Lines from firstrun.py go to `out` as they come."""
    lib = read_library(library)
    if lib is None:
        lib = make_library(scan([], None, load()), load())
        write_library(library, lib)
    targets = build_targets(lib, gid)
    if targets is None:
        print(f"REASON Unknown game id: {gid}", file=out, flush=True)
        print("RESULT ok=0 step=check elapsed=0", file=out, flush=True)
        return 2
    if not targets:
        g = _find_game(lib, gid)
        if g.get("children"):     # what each game inside is missing ('Ratchet & Clank 2: decrypted program not found.')
            why = (g.get("reason") if g.get("state") == "needs_attention" else "") or \
                _children_why(g["children"], ("needs_attention", "not_added", "not_ported", "wrong_version")) or \
                "No game inside this entry can be built yet."
        else:
            why = g.get("reason") or "This game cannot be built yet."
        print(f"REASON {why}", file=out, flush=True)
        print("RESULT ok=0 step=check elapsed=0", file=out, flush=True)
        return 2
    try:
        with _FileLock(os.path.join(os.path.dirname(os.path.abspath(library)), BUILD_LOCK)):
            rc = 0
            for t in targets:
                if len(targets) > 1:
                    print(f"GAME id={t} n={targets.index(t) + 1}/{len(targets)}", file=out, flush=True)
                stage = stage_folder(lib, t)
                argv = [python or sys.executable, "-X", "utf8", firstrun, "--game", t, "--library", os.path.abspath(library),
                        "--stage", stage, *extra]
                kw = {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0)} if os.name == "nt" else {}
                p = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                     encoding="utf-8", errors="replace", bufsize=1, **kw)
                log = None
                try:
                    for line in p.stdout:
                        line = line.rstrip("\r\n")
                        if line.startswith("LOG path="):
                            log = line[len("LOG path="):]
                        print(line, file=out, flush=True)
                    rc = p.wait()
                except KeyboardInterrupt:
                    p.terminate()
                    rc = 130
                if rc != 0 or "--dry-run" in extra:   # a plan writes no build.json: nothing to record
                    return rc
                code, _ = record_build(library, t, stage, log)
                if code != 0:
                    print("REASON The game was built but could not be recorded in the library.", file=out, flush=True)
                    return 1
                print(f"RECORDED game={t}", file=out, flush=True)
            return rc
    except BuildBusy:
        print("REASON Another game is being built. Wait for it to finish, then try again.", file=out, flush=True)
        print("RESULT ok=0 step=busy elapsed=0", file=out, flush=True)
        return 2


def play_command(lib, gid):
    """-> (argv, env additions, cwd) to start a built game, or raises ValueError(player message)."""
    u = next((x for x in lib.get("unofficial") or [] if x.get("id") == gid), None)
    if u is not None:   # ENHANCEMENT: another project's build: just its exe, in its own folder, nothing added
        exe = u.get("exe")
        if not exe or not os.path.isfile(exe):
            raise ValueError("Choose this game's .exe first (it is not set up, or the program was removed).")
        return [exe], {}, os.path.dirname(exe)
    g = _find_game(lib, gid)
    if g is None:
        raise ValueError(f"Unknown game id: {gid}")
    if g.get("children"):
        raise ValueError("Choose which game of the collection to play.")
    b = g.get("build") or {}
    exe = b.get("exe")
    if not exe or not os.path.isfile(exe):
        raise ValueError("This game has not been built yet (or its program was removed). Build it first.")
    eboot = (g.get("files") or {}).get("eboot")
    if not eboot or not os.path.isfile(eboot):
        raise ValueError("The game's EBOOT is not there any more. Choose it again in Game files.")
    env = {}
    disc = b.get("disc") or (g.get("files") or {}).get("disc")
    if disc and not os.path.exists(disc):
        raise ValueError("The game files are not there any more. Choose them again in Game files (Play needs them).")
    if disc and os.path.isdir(disc):
        # the folder that holds PS3_GAME (main.cpp derive_vfs_root); a PSN game folder holds PARAM.SFO + USRDIR itself
        env["PS3_VFS_ROOT"] = disc
    uprob = update_problem((g.get("files") or {}).get("update")) if (g.get("files") or {}).get("update") else None
    if uprob:
        raise ValueError(uprob)
    # saves: the game's own saves override is its dev_hdd0; the global saves folder gets one dev_hdd0 per game;
    # neither = the game's default (gamedata/dev_hdd0 under its working folder, main.cpp)
    own, glob_saves = (g.get("files") or {}).get("saves"), (lib.get("locations") or {}).get("saves")
    if own:
        env["PS3_HDD0_ROOT"] = own
    elif glob_saves:
        env["PS3_HDD0_ROOT"] = os.path.join(glob_saves, gid, "dev_hdd0")
    lower = update_lower(g)
    if lower:
        env["PS3_HDD0_LOWER"] = lower
    return [exe, eboot], env, os.path.dirname(exe)


def update_lower(g):
    """the read-only layer that makes an installed title update visible at /dev_hdd0/game/<TITLE_ID>, as the
    console reads it (the update's files win over the disc because the game reads them there; the game's writes still
    go to its own PS3_HDD0_ROOT, patch 7014). Only an installed update folder named <...>/game/<TITLE_ID> can be
    layered without copying: its grandparent is the lower dev_hdd0. A PKG (its files are encrypted) or a folder with
    another name -> None (update_problem refuses both before Play or Build)."""
    upd = (g.get("files") or {}).get("update")
    if not upd or not os.path.isdir(upd):
        return None
    p = os.path.normpath(os.path.abspath(upd))
    parent = os.path.dirname(p)
    tid = os.path.basename(p).upper()
    if os.path.basename(parent).lower() == "game" and re.fullmatch(r"[A-Z]{4}\d{5}", tid):
        return os.path.dirname(parent)
    return None


def stop_tree(p):
    """End a started game and what it started: taskkill /T on Windows (a terminate() leaves child processes), else
    SIGTERM to its process group (run_play starts it in a new session)."""
    try:
        if os.name == "nt":
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        else:
            os.killpg(p.pid, 15)
    except (OSError, AttributeError):
        p.terminate()


def run_play(library, gid, out=sys.stdout, dry_run=False, popen=subprocess.Popen, stop_file=None,
             exit_with_game=False, result_out=None):
    """Report a game's status after waiting, optionally returning it in direct play."""
    lib = read_library(library)
    if lib is None:
        print("REASON The library has not been made yet; start the launcher once.", file=out, flush=True)
        return STARTUP_FAILURE if exit_with_game else 2
    try:
        argv, env, cwd = play_command(lib, gid)
    except ValueError as e:
        print(f"REASON {e}", file=out, flush=True)
        return STARTUP_FAILURE if exit_with_game else 2
    if dry_run:
        print(json.dumps({"argv": argv, "env": env, "cwd": cwd}, indent=1, ensure_ascii=False), file=out)
        return 0
    e = dict(os.environ)
    e.update(env)
    t0 = datetime.datetime.now()
    kw = {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0)} if os.name == "nt" else {"start_new_session": True}
    if stop_file and os.path.exists(stop_file):
        os.remove(stop_file)
    try:
        p = popen(argv, cwd=cwd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                  encoding="utf-8", errors="replace", bufsize=1, **kw)
    except OSError:
        print("REASON The game program could not be started on this PC.", file=out, flush=True)
        return STARTUP_FAILURE if exit_with_game else 3
    print(f"STARTED game={gid} pid={p.pid}", file=out, flush=True)
    # Stop: the launcher writes stop_file; the game (and what it started) is ended
    done, stopped = threading.Event(), threading.Event()

    def watch():
        while not done.wait(0.25):
            if os.path.exists(stop_file):
                stopped.set()
                stop_tree(p)
                return
    if stop_file:
        threading.Thread(target=watch, daemon=True).start()
    try:
        for line in p.stdout:
            print(line.rstrip("\r\n"), file=out, flush=True)
        rc = p.wait()
    finally:
        done.set()
        if stop_file and os.path.exists(stop_file):
            os.remove(stop_file)
    if stopped.is_set():
        print(f"STOPPED game={gid}", file=out, flush=True)
    secs = int((datetime.datetime.now() - t0).total_seconds())
    print(f"EXITED game={gid} code={rc} seconds={secs}", file=out, flush=True)
    return game_status(gid, rc, result_out) if exit_with_game else 0


# ------------------------------------------------------------------------------------------------ program names
def make_target(entry):
    """-> (the encrypted program's file name, the made program's file name): EBOOT.BIN -> EBOOT.elf, RC1.ppu.self ->
    RC1.ppu.elf (the names firstrun expects)."""
    f = next((r.get("file") for r in entry.get("eboots", []) if r.get("file")), None) or "EBOOT.BIN"
    return f, os.path.splitext(f)[0] + ".elf"


def program_name(entry):
    """The decrypted program's file name as the player sees it: EBOOT.elf, RC1.ppu.elf; for an entry with games inside
    (the Collection) each game's own, "RC1.ppu.elf, RC2.ppu.elf or RC3.ppu.elf"."""
    kids = [make_target(c)[1] for c in entry.get("children") or ()]
    if kids:
        return ", ".join(kids[:-1]) + " or " + kids[-1] if len(kids) > 1 else kids[0]
    return make_target(entry)[1]


def _parse_bool(v):
    return {"true": True, "yes": True, "1": True, "on": True, "false": False, "no": False, "0": False,
            "off": False}.get(str(v).lower())


LINUX_TOOLS = {"proton": "proton.py", "linux-kit": "linux_kit.py"}   # Linux-only helpers, run as their own programs


def run_linux_tool(name, args):
    script = os.path.join(HERE, LINUX_TOOLS[name])
    if not os.path.isfile(script):
        print(f"REASON The launcher is missing {LINUX_TOOLS[name]}. Unpack the download again.",
              file=sys.stderr, flush=True)
        return STARTUP_FAILURE
    sys.stdout.flush()
    return subprocess.call([sys.executable, script, *args])


def main(argv=None):
    argv = sys.argv[1:] if argv is None else list(argv)
    if argv and argv[0] in LINUX_TOOLS:   # the launcher talks to one engine command; these verbs go to their scripts
        if not sys.platform.startswith("linux"):
            print("REASON This is for the Linux launcher only.", flush=True)
            return BAD_OPTIONS
        rc = run_linux_tool(argv[0], argv[1:])
        return tool_status(rc) if argv[0] == "linux-kit" else rc
    ap = LauncherArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("scan")
    s.add_argument("dirs", nargs="*")
    s.add_argument("--rpcs3", action="append", default=[], metavar="FOLDER", help="an RPCS3 folder (repeatable)")
    s.add_argument("--find-rpcs3", action="store_true", help="look for RPCS3 folders in the usual places")
    s.add_argument("--library")
    s.add_argument("--json", action="store_true")
    s.add_argument("--depth", type=int, default=DEFAULT_DEPTH)
    o = sub.add_parser("override", help="use this path for one slot of one game instead of what a scan finds")
    c = sub.add_parser("clear-override", help="drop an override: the slot is detected again")
    for sp in (o, c):
        sp.add_argument("--library", required=True)
        sp.add_argument("--game", required=True)
        sp.add_argument("--slot", required=True, choices=OVERRIDE_SLOTS)
    o.add_argument("path")
    sl = sub.add_parser("set-location", help="set, add/remove (list keys) or reset a global location")
    sl.add_argument("--library", required=True)
    sl.add_argument("key", choices=LOCATION_KEYS)
    sl.add_argument("value", nargs="?")
    sl.add_argument("--add", action="store_true")
    sl.add_argument("--remove", action="store_true")
    sl.add_argument("--reset", action="store_true", help="back to the default (drops the key)")
    sp = sub.add_parser("set-pref", help="set or reset a launcher preference (no rescan)")
    sp.add_argument("--library", required=True)
    sp.add_argument("key", choices=sorted(PREFS))
    sp.add_argument("value", nargs="?")
    sp.add_argument("--reset", action="store_true", help="back to the default (drops the key)")
    us = sub.add_parser("unofficial-set", help="point an unofficial card at the player's own built exe (nothing is started)")
    uc = sub.add_parser("unofficial-clear", help="forget the exe chosen for an unofficial card")
    for x in (us, uc):
        x.add_argument("--library", required=True)
        x.add_argument("--game", required=True)
    us.add_argument("path")
    gs = sub.add_parser("get-settings", help="print the shared and per-game display and control settings (JSON)")
    ss = sub.add_parser("set-setting", help="set one display or control key, shared or for one game; --unset to fall back")
    for x in (gs, ss):
        x.add_argument("--data", help="the games' data folder (default: as the games find it)")
    gs.add_argument("--game", help="only this game (and the shared values)")
    who = ss.add_mutually_exclusive_group(required=True)
    who.add_argument("--game")
    who.add_argument("--shared", action="store_true")
    ss.add_argument("key", help="e.g. display.mode, keyboard.cross, mouse.sensitivity")
    ss.add_argument("value", nargs="?")
    ss.add_argument("--unset", action="store_true", help="per game: use the shared value; shared: use the default")
    ce = sub.add_parser("check-eboot", help="say which build an EBOOT is for one game (exit 90 when it cannot be used)")
    ce.add_argument("--game", required=True)
    ce.add_argument("--title-id", help="the title ID of the player's game files, for the region note")
    ce.add_argument("--json", action="store_true")
    ce.add_argument("path")
    bp = sub.add_parser("build", help="build one game (or the Collection's games in turn) with firstrun.py; one at a time")
    bp.add_argument("--library", required=True)
    bp.add_argument("--game", required=True)
    bp.add_argument("--stop-file", help="the launcher's Cancel: firstrun.py stops when this file appears")
    bp.add_argument("--jobs", type=int)
    bp.add_argument("--toolchain")
    bp.add_argument("--config", choices=("RelWithDebInfo", "Release"), help="default: Release, or what "
                    "the debug_info pref asks for")
    bp.add_argument("--debug-info", choices=("off", "on"), help="override the debug_info pref for this build")
    bp.add_argument("--dry-run", action="store_true", help="firstrun.py's plan only: writes nothing, records nothing")
    go = sub.add_parser("get-online", help="print the shared online settings (repsn.ini, community.ini) as JSON")
    so = sub.add_parser("set-online", help="change the shared online settings (one method at a time)")
    for x in (go, so):
        x.add_argument("--shared-dir", help="the shared folder (default: online_dir())")
    so.add_argument("--method", choices=("off", "repsn", "community"))
    so.add_argument("--server")
    so.add_argument("--name")
    so.add_argument("--preset")
    so.add_argument("--address")
    so.add_argument("--preset-name")
    so.add_argument("--delete-preset")
    so.add_argument("--active")
    pp = sub.add_parser("play", help="start a built game and wait for it; prints STARTED and EXITED code=N")
    pp.add_argument("--library", required=True)
    pp.add_argument("--game", required=True)
    pp.add_argument("--exit-with-game", action="store_true", help="return the game's exit status after reporting it")
    pp.add_argument("--dry-run", action="store_true", help="print the command, environment and folder only")
    pp.add_argument("--stop-file", help="the launcher's Stop: the game is ended when this file appears")
    pp.add_argument("--data", help="Linux: the launcher's settings folder, linked into the game folder (proton.py)")
    a = ap.parse_args(argv)

    if a.cmd == "build":
        extra = []
        for k in ("stop_file", "jobs", "toolchain"):
            v = getattr(a, k)
            if v:
                extra += ["--" + k.replace("_", "-"), str(v)]
        if a.dry_run:
            extra.append("--dry-run")
        if not a.toolchain and sys.platform.startswith("linux"):   # the Linux build tools, once the player fetched them
            r = subprocess.run([sys.executable, os.path.join(HERE, "linux_kit.py"), "toolchain"], capture_output=True,
                               text=True)
            if r.returncode == 0 and r.stdout.strip():
                extra += ["--toolchain", r.stdout.strip()]
                # can the downloaded tools start here (NixOS without nix-ld or steam-run: no)? REASON lines if not
                c = subprocess.run([sys.executable, os.path.join(HERE, "linux_kit.py"), "check"], capture_output=True,
                                   text=True)
                if c.returncode != 0:
                    print(c.stdout.rstrip() or "REASON The Linux build tools could not be started.", flush=True)
                    print("RESULT ok=0 step=check elapsed=0", flush=True)
                    return STARTUP_FAILURE
        extra += build_config_args(read_library(a.library), a.config, a.debug_info)
        return tool_status(run_build(a.library, a.game, extra))

    if a.cmd == "play":
        if sys.platform.startswith("linux") and not a.dry_run:   # the Windows game through Proton (proton.py)
            args = ["play", "--library", a.library, "--game", a.game]
            for k in ("data", "stop_file"):
                if getattr(a, k):
                    args += ["--" + k.replace("_", "-"), getattr(a, k)]
            if a.exit_with_game:
                args.append("--exit-with-game")
            return run_linux_tool("proton", args)
        direct = a.exit_with_game and not a.dry_run
        rc = run_play(a.library, a.game, out=sys.stderr if direct else sys.stdout, dry_run=a.dry_run,
                      stop_file=a.stop_file, exit_with_game=a.exit_with_game, result_out=sys.stdout if direct else None)
        return rc if a.exit_with_game or rc == 0 else STARTUP_FAILURE

    if a.cmd in ("get-online", "set-online"):
        folder = os.path.abspath(a.shared_dir) if a.shared_dir else online_dir()
        try:
            if a.cmd == "get-online":
                res = get_online(folder)
            else:
                if a.preset is not None and a.address is None:
                    raise ValueError("--preset needs --address")
                res = set_online(folder, a.method, a.server, a.name, a.preset, a.address, a.preset_name,
                                 a.delete_preset, a.active)
        except (ValueError, OSError) as e:
            print(str(e), file=sys.stderr)
            return BAD_OPTIONS
        print(json.dumps(res, indent=1, ensure_ascii=False))
        return 0

    if a.cmd == "check-eboot":
        cat = load()
        known = eboot_index(cat)
        entry = next((g for g, _ in known if g["id"] == a.game), None) or \
            next((g for e in cat["games"] for g in [e] + list(e.get("children", [])) if g["id"] == a.game), None)
        if entry is None:
            print(f"Unknown game id: {a.game}", file=sys.stderr)
            return BAD_OPTIONS
        chk = check_eboot(entry, a.path, known, a.title_id)
        if a.json:
            print(json.dumps(chk, indent=1, ensure_ascii=False))
        else:
            print(f"{chk['level'].upper()} [{chk['tag']}] {chk['message']}")
        return STARTUP_FAILURE if chk["level"] == "fail" else 0

    if a.cmd in ("get-settings", "set-setting"):
        data = os.path.abspath(a.data) if a.data else default_data_dir()
        ids = setting_game_ids()
        if a.game is not None and a.game not in ids:
            print(f"Unknown game id: {a.game}", file=sys.stderr)
            return BAD_OPTIONS
        if a.cmd == "set-setting":
            if not a.unset and a.value is None:
                print(f"set-setting {a.key}: give a VALUE (or --unset)", file=sys.stderr)
                return BAD_OPTIONS
            try:
                set_setting(data, a.key, a.value, None if a.shared else a.game, a.unset)
            except (ValueError, OSError) as e:
                print(str(e), file=sys.stderr)
                return BAD_OPTIONS
        print(json.dumps(read_settings(data, [a.game] if a.game and a.cmd == "get-settings" else ids), indent=1,
                         ensure_ascii=False))
        return 0

    if a.cmd == "set-pref":
        allowed = PREFS[a.key]
        if not a.reset and a.value not in allowed:
            print(f"set-pref {a.key}: give one of {', '.join(allowed)} (or --reset)", file=sys.stderr)
            return BAD_OPTIONS
        lib = read_library(a.library)
        if lib is None:
            lib = make_library(scan([], None, load()))
        prefs = dict(lib.get("prefs") or {})
        if a.reset:
            prefs.pop(a.key, None)
        else:
            prefs[a.key] = a.value
        if prefs:
            lib["prefs"] = prefs
        else:
            lib.pop("prefs", None)
        if a.key == "unofficial":
            refresh_unofficial(lib)
        write_library(a.library, lib)
        print(json.dumps(prefs, ensure_ascii=False))
        return 0

    if a.cmd in ("unofficial-set", "unofficial-clear"):
        lib = read_library(a.library)
        if lib is None:
            lib = make_library(scan([], None, load()))
        if a.cmd == "unofficial-set":
            err, warn = set_unofficial_exe(lib, a.game, a.path)
            if err:
                print(err, file=sys.stderr)
                return BAD_OPTIONS
            if warn:
                print("WARN " + warn)
        else:
            if not any(k["id"] == a.game for k in unofficial_known()):
                print(f"Unknown unofficial game id: {a.game}", file=sys.stderr)
                return BAD_OPTIONS
            clear_unofficial_exe(lib, a.game)
        write_library(a.library, lib)
        print(json.dumps(lib.get("unofficial_exes") or {}, ensure_ascii=False))
        return 0

    if a.cmd in ("override", "clear-override"):
        def edit(lib, cat):
            g = _find_game(lib, a.game)
            if g is None:
                return f"Unknown game id: {a.game}"
            def put(g, slot, path):
                ov = dict(g.get("overrides") or {})
                if path:
                    ov[slot] = path
                else:
                    ov.pop(slot, None)
                if ov:
                    g["overrides"] = ov
                else:
                    g.pop("overrides", None)
            entry = next((e for e in cat["games"] if e["id"] == a.game), None)
            if a.slot == "eboot" and (entry or {}).get("children"):
                # the Collection has one program slot but each game inside needs its own program: one that matches a
                # game (by hash) becomes that game's choice, so RC1, RC2 and RC3 can be chosen in turn on the
                # Collection; one that matches none stays on the Collection, where the scan names the problem.
                # Clearing it on the Collection clears the games' programs too.
                if a.cmd == "override":
                    p = os.path.abspath(a.path)
                    _, hit, _ = _collection_overrides(entry, {"eboot": p}, eboot_index(cat))
                    kid = next((c for c in g.get("children", []) if c["id"] == hit), None)
                    if kid is not None:
                        put(kid, "eboot", p)
                        put(g, "eboot", None)
                        return None
                else:
                    for c in g.get("children", []):
                        put(c, "eboot", None)
            put(g, a.slot, os.path.abspath(a.path) if a.cmd == "override" else None)
            return None
        rc, lib = _edit_library(a.library, edit)
        if rc == 0:
            _print_game(_find_game(lib, a.game))
        return rc

    if a.cmd == "set-location":
        def edit(lib, cat):
            loc = lib.setdefault("locations", {})
            k = a.key
            if a.reset:
                loc.pop(k, None)
            elif a.value is None:
                return f"set-location {k}: give a VALUE (or --reset)"
            elif k == "rpcs3_auto":
                b = _parse_bool(a.value)
                if b is None:
                    return "rpcs3_auto takes true or false"
                loc[k] = b
            else:
                v = os.path.abspath(a.value)
                if _forbidden(v):
                    return f"{k}: that place is never read or written (licence or firmware files)"
                if k in LOCATION_LISTS:
                    if a.add == a.remove:
                        return f"{k} is a list: use --add or --remove"
                    cur = [x for x in loc.get(k) or [] if os.path.normcase(os.path.normpath(x)) !=
                           os.path.normcase(os.path.normpath(v))]
                    loc[k] = cur + [v] if a.add else cur
                    if not loc[k]:
                        del loc[k]
                else:
                    loc[k] = v
            if not loc:
                lib.pop("locations", None)
            return None
        rc, lib = _edit_library(a.library, edit)
        if rc == 0:
            print(json.dumps(lib.get("locations") or {}, indent=1, ensure_ascii=False))
            for g in lib["games"]:
                print(f"{g['id']:<11} {g['state']:<15} {g['reason']}")
        return rc

    prior = read_library(a.library) if a.library else None
    loc = (prior or {}).get("locations") or {}
    rp = list(a.rpcs3)
    if a.find_rpcs3 and loc.get("rpcs3_auto") is not False:
        for f in find_rpcs3(rp + list(loc.get("rpcs3_folders") or [])):
            if f["path"] not in rp:
                rp.append(f["path"])
            print(f"RPCS3 folder: {f['path']}", file=sys.stderr)
    # --find-rpcs3 alone is a complete request even when no RPCS3 folder turns up: the launcher's first start runs
    # `scan --library FILE --find-rpcs3` to create library.json (every game listed, "not added" until found).
    if not a.dirs and not rp and not a.find_rpcs3 and not loc.get("library_folders") and not loc.get("rpcs3_folders"):
        ap.error("give a folder, --rpcs3 FOLDER or --find-rpcs3")
    games = scan(a.dirs, prior, depth=a.depth, rpcs3=rp)
    lib = make_library(games, prior=prior)
    if a.library:
        write_library(a.library, lib)
    if a.json:
        print(json.dumps(lib, indent=1, ensure_ascii=False))
        return 0
    for g in games:
        print(f"{g['order']}  {g['id']:<11} {g['state']:<15} {g['reason']}")
        for c in g["children"]:
            print(f"     {c['id']:<11} {c['state']:<15} {c['reason']}")
    for line in lib.get("scan_problems") or ():
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(launcher_cli(main))
