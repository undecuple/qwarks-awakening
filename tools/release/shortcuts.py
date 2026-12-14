#!/usr/bin/env python3
"""Per-game shortcuts: one menu entry per built game that starts it straight away (`launcher --play <id>`, the
launcher's direct play), so a player who built a game finds it in the Start menu or the applications menu by its own
name, as an installed game. Nothing is downloaded, nothing of a game is read or copied: a shortcut only names the
launcher and a game id.

  Windows  <Start menu>\\Programs\\Qwark's Awakening\\<game title>.lnk (the setup's own Start-menu folder, {group} in
           installer/rc.iss, so the uninstaller removes them with the launcher's own entries). Made through the
           Windows Script Host's shortcut object, run by PowerShell; every value reaches PowerShell in an environment
           variable, never in the command text, so no title or path is ever parsed as code.
  Linux    $XDG_DATA_HOME/applications/qwarks-awakening-<id>.desktop, marked X-Qwarks-Awakening-Game=<id> and
           X-Qwarks-Awakening-Install=<the launcher it starts>, so launcher/linux/install.sh --uninstall removes the
           ones that start the launcher it removes. On NixOS the launcher needs an FHS environment (docs/LINUX.md): the
           entry starts it through steam-run (installed launcher) or appimage-run (AppImage) when that is on PATH.

The launcher it names: LAUNCHER_EXE beside the release's tools folder (Windows), $APPIMAGE (the AppImage's own
file; never its temporary mount), or the installed program beside the tools folder (Linux, install.sh's layout). A
source checkout has no launcher there: give --launcher.

    shortcuts.py add    --library FILE --game ID [--launcher PATH]   OK <path> per entry made (a Collection: its built games)
    shortcuts.py remove --library FILE --game ID                     OK <path> per entry removed
    shortcuts.py list                                                 the entries this module made, one path per line

Exit codes as catalog.py: 0 done, 90 refused (REASON line: not built, no launcher, unknown game), 91 bad options.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Standard library only, and no module of this folder: the Windows download runs this with the Python embeddable
# package, whose python313._pth keeps the script's folder off sys.path (test_launcher_src.py). The names below repeat
# names.py (test_shortcuts.py checks they agree).
PRODUCT = "Qwark's Awakening"
LAUNCHER_EXE = "Qwarks-Awakening-launcher.exe"
STARTUP_FAILURE = 90
BAD_OPTIONS = 91
APPNAME = "qwarks-awakening"                 # the Linux program, its menu entry and icon (launcher/linux/install.sh)
GAME_KEY = "X-Qwarks-Awakening-Game"
INSTALL_KEY = "X-Qwarks-Awakening-Install"
GAME_ID = re.compile(r"^[a-z0-9]{1,16}$")    # catalog.json ids (tods, a4o, rc1, ...)
WIN_BAD = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


class Refused(Exception):
    """A player-facing reason (printed as REASON, exit 90)."""


# ------------------------------------------------------------------------------------------------------ names
def short_title(title):
    """'Ratchet & Clank 2 (Collection)' -> 'Ratchet & Clank 2' (catalog._short_title's rule)."""
    return re.sub(r"\s*\([^)]*\)$", "", title or "").strip() or (title or "")


def file_title(title):
    """A game title as a Windows file name: 'Ratchet & Clank: All 4 One' -> 'Ratchet & Clank - All 4 One'. The
    characters Windows refuses in a name go; a trailing dot or space too (Explorer drops them)."""
    t = short_title(title).replace(": ", " - ")
    t = WIN_BAD.sub(" ", t)
    t = re.sub(r"\s+", " ", t).strip().rstrip(". ")
    return t or "Game"


def start_menu_dir(env=None):
    """The setup's Start-menu folder for this user ({group} with PrivilegesRequired=lowest)."""
    env = os.environ if env is None else env
    appdata = env.get("APPDATA") or os.path.join(env.get("USERPROFILE") or os.path.expanduser("~"), "AppData", "Roaming")
    return os.path.join(appdata, "Microsoft", "Windows", "Start Menu", "Programs", PRODUCT)


def applications_dir(env=None):
    env = os.environ if env is None else env
    x = env.get("XDG_DATA_HOME") or ""
    base = x if x.startswith("/") else os.path.join(env.get("HOME") or os.path.expanduser("~"), ".local", "share")
    return os.path.join(base, "applications")


def entry_path(gid, title, platform=None, env=None):
    platform = platform or sys.platform
    if platform.startswith("win"):
        return os.path.join(start_menu_dir(env), file_title(title) + ".lnk")
    return os.path.join(applications_dir(env), f"{APPNAME}-{gid}.desktop")


# ------------------------------------------------------------------------------------------------- the launcher
def find_launcher(platform=None, env=None, root=None):
    """The launcher program a shortcut starts, or None. root: the release's top folder (tools/release/../..)."""
    platform = platform or sys.platform
    env = os.environ if env is None else env
    root = root or os.path.dirname(os.path.dirname(HERE))
    if platform.startswith("win"):
        p = os.path.join(root, LAUNCHER_EXE)
        return p if os.path.isfile(p) else None
    appimage = env.get("APPIMAGE") or ""
    if appimage.startswith("/") and os.path.isfile(appimage):
        return appimage
    if "/.mount_" in root.replace("\\", "/"):     # inside a mounted AppImage without $APPIMAGE: the path goes away
        return None
    p = os.path.join(root, APPNAME)
    return p if os.path.isfile(p) and os.access(p, os.X_OK) else None


def fhs_wrapper(launcher, is_nixos=None, which=shutil.which):
    """[] or the program that gives the launcher the usual Linux folder layout on NixOS (docs/LINUX.md)."""
    if is_nixos is None:
        is_nixos = os.path.exists("/etc/NIXOS") or os.path.isdir("/run/current-system/sw")
    if not is_nixos:
        return []
    tool = "appimage-run" if launcher.endswith(".AppImage") else "steam-run"
    w = which(tool)
    return [w] if w else []


# ---------------------------------------------------------------------------------------------- the library
def targets(lib, gid):
    """[(id, title)] a shortcut is made for: the game when built, or each built game inside the Collection."""
    for g in lib.get("games") or []:
        for e in [g] + list(g.get("children") or []):
            if e.get("id") != gid:
                continue
            kids = e.get("children") or []
            if kids:
                out = [(c["id"], c.get("title") or c["id"]) for c in kids if (c.get("build") or {}).get("exe")]
                if not out:
                    raise Refused("No game of this collection is built yet. Build one first.")
                return out
            if not (e.get("build") or {}).get("exe"):
                raise Refused("This game is not built yet. Build it first, then add its shortcut.")
            return [(e["id"], e.get("title") or e["id"])]
    raise Refused(f"Unknown game id: {gid}")


# --------------------------------------------------------------------------------------------------- Linux
def desktop_quote(arg):
    """One Exec argument (Desktop Entry spec): double-quoted when it needs it, with \\ " ` $ escaped and % doubled."""
    a = arg.replace("%", "%%")
    if not re.search(r"[\s\"'\\><~|&;$*?#()`=%]", arg):
        return a
    for ch in ("\\", '"', "`", "$"):
        a = a.replace(ch, "\\" + ch)
    return f'"{a}"'


def desktop_text(gid, title, launcher, wrapper=()):
    clean = re.sub(r"[\r\n]+", " ", short_title(title))
    exe = " ".join(desktop_quote(x) for x in [*wrapper, launcher, "--play", gid])
    return ("[Desktop Entry]\n"
            "Type=Application\n"
            f"Name={clean}\n"
            f"Comment={PRODUCT}: your own copy, built on this PC\n"
            f"Exec={exe}\n"
            f"Icon={APPNAME}\n"
            "Terminal=false\n"
            "Categories=Game;\n"
            "StartupNotify=true\n"
            f"{GAME_KEY}={gid}\n"
            f"{INSTALL_KEY}={os.path.dirname(launcher) if not launcher.endswith('.AppImage') else launcher}\n")


def ours(path, gid=None):
    """True when the file is a shortcut this module made (for this game when gid is given)."""
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except (OSError, UnicodeDecodeError):
        return False
    vals = [x.split("=", 1)[1] for x in lines if x.startswith(GAME_KEY + "=")]
    return bool(vals) and (gid is None or vals[0] == gid)


def _write_atomic(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = f"{path}.{os.getpid()}.tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(tmp, path)


def _refresh_menu(folder):
    if shutil.which("update-desktop-database"):
        subprocess.run(["update-desktop-database", "-q", folder], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


# ------------------------------------------------------------------------------------------------- Windows
# The values arrive as QA_* environment variables; the script text is fixed (test_shortcuts.py checks it holds no
# value). The Windows Script Host shortcut object is part of every Windows 10 and 11.
PS_SCRIPT = ("$ErrorActionPreference='Stop';"
             "New-Item -ItemType Directory -Force -Path $env:QA_DIR | Out-Null;"
             "$s=(New-Object -ComObject WScript.Shell).CreateShortcut($env:QA_LNK);"
             "$s.TargetPath=$env:QA_TARGET;$s.Arguments=$env:QA_ARGS;$s.WorkingDirectory=$env:QA_WORK;"
             "$s.IconLocation=$env:QA_ICON;$s.Description=$env:QA_DESC;$s.Save()")


def windows_command(lnk, gid, title, launcher, env=None):
    """(argv, env) for PowerShell to write one .lnk."""
    e = dict(os.environ if env is None else env)
    e.update(QA_DIR=os.path.dirname(lnk), QA_LNK=lnk, QA_TARGET=launcher, QA_ARGS=f"--play {gid}",
             QA_WORK=os.path.dirname(launcher), QA_ICON=f"{launcher},0",
             QA_DESC=f"{short_title(title)} ({PRODUCT})")
    root = e.get("SystemRoot") or r"C:\Windows"
    ps = os.path.join(root, "System32", "WindowsPowerShell", "v1.0", "powershell.exe")
    return [ps, "-NoProfile", "-NonInteractive", "-Command", PS_SCRIPT], e


# ------------------------------------------------------------------------------------------------- commands
def add(lib, gid, launcher=None, platform=None, env=None, run=subprocess.run, is_nixos=None, which=shutil.which):
    """Make (or remake) the shortcut(s); -> [paths]."""
    platform = platform or sys.platform
    if not GAME_ID.match(gid or ""):
        raise Refused(f"Unknown game id: {gid}")
    todo = targets(lib, gid)
    launcher = launcher or find_launcher(platform, env)
    if not launcher:
        raise Refused("The launcher program was not found beside its tools, so no shortcut can name it. Start the "
                      "installed launcher (or the AppImage) and try again.")
    made = []
    for tid, title in todo:
        path = entry_path(tid, title, platform, env)
        if platform.startswith("win"):
            argv, e = windows_command(path, tid, title, launcher, env)
            r = run(argv, env=e, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            if r.returncode != 0:
                raise Refused("Windows did not make the shortcut: " + ((r.stderr or "").strip().splitlines() or ["?"])[-1])
        else:
            if os.path.exists(path) and not ours(path):
                raise Refused(f"{path} exists and was not made by {PRODUCT}; it was left alone.")
            _write_atomic(path, desktop_text(tid, title, launcher, fhs_wrapper(launcher, is_nixos, which)))
            os.chmod(path, 0o755)   # some desktops (GNOME's, KDE's) start only entries marked executable
            _refresh_menu(os.path.dirname(path))
        made.append(path)
    return made


def remove(lib, gid, platform=None, env=None):
    """Remove the shortcut(s) of a game (built or not: a removed build can leave one); -> [paths removed]."""
    platform = platform or sys.platform
    if not GAME_ID.match(gid or ""):
        raise Refused(f"Unknown game id: {gid}")
    ids = []
    for g in lib.get("games") or []:
        for e in [g] + list(g.get("children") or []):
            if e.get("id") == gid:
                kids = e.get("children") or []
                ids = [(c["id"], c.get("title") or c["id"]) for c in kids] or [(e["id"], e.get("title") or e["id"])]
    if not ids:
        raise Refused(f"Unknown game id: {gid}")
    gone = []
    for tid, title in ids:
        p = entry_path(tid, title, platform, env)
        if os.path.isfile(p) and (platform.startswith("win") or ours(p, tid)):
            os.remove(p)
            gone.append(p)
    if gone and not platform.startswith("win"):
        _refresh_menu(os.path.dirname(gone[0]))
    return gone


def listing(platform=None, env=None):
    platform = platform or sys.platform
    if platform.startswith("win"):
        d = start_menu_dir(env)
        launcher = file_title(PRODUCT) + ".lnk"
        return sorted(os.path.join(d, f) for f in (os.listdir(d) if os.path.isdir(d) else [])
                      if f.lower().endswith(".lnk") and f != launcher and not f.startswith("Uninstall "))
    d = applications_dir(env)
    return sorted(os.path.join(d, f) for f in (os.listdir(d) if os.path.isdir(d) else [])
                  if f.startswith(APPNAME + "-") and f.endswith(".desktop") and ours(os.path.join(d, f)))


def read_library(path):
    """library.json (catalog.write_library's file) or None (missing, unreadable, another schema)."""
    try:
        with open(path, encoding="utf-8") as f:
            d = json.load(f)
        return d if isinstance(d, dict) and d.get("schema") == 1 else None
    except (OSError, ValueError):
        return None


def main(argv=None, out=sys.stdout):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("add", "remove"):
        p = sub.add_parser(name)
        p.add_argument("--library", required=True)
        p.add_argument("--game", required=True)
        if name == "add":
            p.add_argument("--launcher", help="the launcher program to start (default: found beside the tools)")
    sub.add_parser("list")
    try:
        a = ap.parse_args(argv)
    except SystemExit as ex:
        return 0 if ex.code == 0 else BAD_OPTIONS
    if a.cmd == "list":
        for p in listing():
            print(p, file=out)
        return 0
    lib = read_library(a.library)
    try:
        if lib is None:
            raise Refused("The library has not been made yet; start the launcher once.")
        paths = add(lib, a.game, a.launcher) if a.cmd == "add" else remove(lib, a.game)
    except Refused as ex:
        print(f"REASON {ex}", file=out, flush=True)
        return STARTUP_FAILURE
    for p in paths:
        print(f"OK {p}", file=out)
    if not paths:
        print("OK none", file=out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
