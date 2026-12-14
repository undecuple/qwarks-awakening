#!/usr/bin/env python3
"""Host test of tools/release/shortcuts.py (per-game Start-menu and applications-menu entries) and the parts of
launcher/linux/install.sh and installer/rc.iss that clean them up. No network, no game data, no Windows: the Windows
half checks the PowerShell command and its environment without running it.

  - names: PRODUCT and LAUNCHER_EXE equal names.py; standard library imports only, no module of tools/release/
    (the Windows download runs it with the Python embeddable package, like catalog.py);
  - titles: Windows file names drop what Windows refuses (':' in 'Ratchet & Clank: All 4 One'); the Collection's games
    keep their short names;
  - targets: a game that is not built is refused, a Collection gives its built games, an unknown id is refused;
  - Linux: the entry in $XDG_DATA_HOME/applications starts `<launcher> --play <id>` (quoted when the path has a space),
    carries the game and install markers, is 0755, is remade in place, never replaces a file it did not make; NixOS
    puts steam-run (installed) or appimage-run (AppImage) in front when found; $APPIMAGE wins over the mount, a mount
    alone is refused; remove takes only its own entries; list names only its own;
  - Windows: the script text holds no value (titles and paths reach PowerShell as QA_* variables), the .lnk goes into
    the setup's Start-menu folder, a PowerShell failure is a REASON;
  - catalog.py's `shortcut` verb runs shortcuts.py as its own program, end to end;
  - install.sh --uninstall removes the per-game entries that start the launcher it removes and leaves the others;
    rc.iss's [UninstallDelete] removes the per-game .lnk files in its Start-menu folder.

    python3 tools/release/test_shortcuts.py
"""
import ast
import io
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import names  # noqa: E402
import shortcuts  # noqa: E402

FAILS = []


def check(cond, what, detail=""):
    print(("ok   " if cond else "FAIL ") + what + ("" if cond else f"  {detail}"[:800]))
    if not cond:
        FAILS.append(what)


def write(path, data, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(data)
    os.chmod(path, mode)


def library(built=("tods", "rc2")):
    def game(gid, title):
        g = {"id": gid, "title": title, "state": "built" if gid in built else "ready_to_build"}
        if gid in built:
            g["build"] = {"exe": f"/games/{gid}/{gid}.exe"}
        return g
    coll = {"id": "collection", "title": "Ratchet & Clank Collection", "state": "built",
            "children": [game("rc1", "Ratchet & Clank 1 (Collection)"), game("rc2", "Ratchet & Clank 2 (Collection)"),
                         game("rc3", "Ratchet & Clank 3 (Collection)")]}
    return {"schema": 1, "games": [game("tods", "Ratchet & Clank Future: Tools of Destruction"),
                                   game("a4o", "Ratchet & Clank: All 4 One"), coll]}


def refused(fn, *a, **kw):
    try:
        fn(*a, **kw)
    except shortcuts.Refused as ex:
        return str(ex)
    return None


def test_names_and_imports():
    check(shortcuts.PRODUCT == names.PRODUCT, "PRODUCT equals names.py")
    check(shortcuts.LAUNCHER_EXE == names.LAUNCHER_EXE, "LAUNCHER_EXE equals names.py")
    with open(os.path.join(HERE, "shortcuts.py"), encoding="utf-8") as f:
        tree = ast.parse(f.read())
    roots = set()
    for n in ast.walk(tree):
        if isinstance(n, ast.Import):
            roots |= {a.name.split(".")[0] for a in n.names}
        elif isinstance(n, ast.ImportFrom):
            roots.add((n.module or "").split(".")[0] if not n.level else ".")
    local = {os.path.splitext(n)[0] for n in os.listdir(HERE) if n.endswith(".py")}
    check(not (roots & local) and "." not in roots, "imports no module of tools/release/", sorted(roots & local))
    std = getattr(sys, "stdlib_module_names", None)
    if std is not None:
        check(roots <= set(std), "standard library imports only", sorted(roots - set(std)))


def test_titles():
    check(shortcuts.file_title("Ratchet & Clank: All 4 One") == "Ratchet & Clank - All 4 One", "':' becomes ' - '")
    check(shortcuts.file_title("Ratchet & Clank 2 (Collection)") == "Ratchet & Clank 2", "Collection game: short name")
    check(shortcuts.file_title('A<b>c"d/e\\f|g?h*i.') == "A b c d e f g h i", "Windows' refused characters go",
          shortcuts.file_title('A<b>c"d/e\\f|g?h*i.'))
    check(shortcuts.file_title("") == "Game", "an empty title still names a file")


def test_targets():
    lib = library()
    check(shortcuts.targets(lib, "tods") == [("tods", "Ratchet & Clank Future: Tools of Destruction")], "a built game")
    check(shortcuts.targets(lib, "collection") == [("rc2", "Ratchet & Clank 2 (Collection)")],
          "the Collection: only its built games", shortcuts.targets(lib, "collection"))
    check(shortcuts.targets(lib, "rc2") == [("rc2", "Ratchet & Clank 2 (Collection)")], "a Collection game by its own id")
    check("not built" in (refused(shortcuts.targets, lib, "a4o") or ""), "a game not built: refused")
    check("Unknown" in (refused(shortcuts.targets, lib, "zzz") or ""), "an unknown id: refused")
    none = library(built=())
    check("collection" in (refused(shortcuts.targets, none, "collection") or ""), "a Collection with nothing built: refused")


def test_linux(tmp):
    home = os.path.join(tmp, "home dir")
    env = {"HOME": home, "XDG_DATA_HOME": os.path.join(home, "data")}
    app = os.path.join(home, "data", "qwarks-awakening", "launcher")
    launcher = os.path.join(app, "qwarks-awakening")
    write(launcher, "#!/bin/sh\n", 0o755)
    apps = os.path.join(home, "data", "applications")
    lib = library()
    made = shortcuts.add(lib, "tods", launcher=launcher, platform="linux", env=env, is_nixos=False)
    want = os.path.join(apps, "qwarks-awakening-tods.desktop")
    check(made == [want], "the entry goes into $XDG_DATA_HOME/applications", made)
    text = open(want, encoding="utf-8").read()
    check(f'Exec="{launcher}" --play tods\n' in text, "Exec starts the launcher's direct play (path quoted: a space)", text)
    check("Name=Ratchet & Clank Future: Tools of Destruction\n" in text, "Name is the game's title")
    check("X-Qwarks-Awakening-Game=tods\n" in text and f"X-Qwarks-Awakening-Install={app}\n" in text,
          "game and install markers (install.sh --uninstall reads the second)")
    check("Icon=qwarks-awakening\n" in text and "Categories=Game;\n" in text, "the launcher's icon, a game category")
    check(stat.S_IMODE(os.stat(want).st_mode) == 0o755, "the entry is executable (GNOME and KDE start only those)")
    again = shortcuts.add(lib, "tods", launcher=launcher, platform="linux", env=env, is_nixos=False)
    check(again == [want] and open(want, encoding="utf-8").read() == text, "adding again remakes it in place")

    coll = shortcuts.add(lib, "collection", launcher=launcher, platform="linux", env=env, is_nixos=False)
    check(coll == [os.path.join(apps, "qwarks-awakening-rc2.desktop")], "the Collection: one entry per built game", coll)
    check("Name=Ratchet & Clank 2\n" in open(coll[0], encoding="utf-8").read(), "a Collection game's entry: short name")

    foreign = os.path.join(apps, "qwarks-awakening-a4o.desktop")
    write(foreign, "[Desktop Entry]\nName=mine\n")
    lib2 = library(built=("a4o",))
    r = refused(shortcuts.add, lib2, "a4o", launcher=launcher, platform="linux", env=env, is_nixos=False)
    check(r is not None and "left alone" in r and open(foreign).read().endswith("Name=mine\n"),
          "a file it did not make is never replaced", r)
    check(shortcuts.remove(lib2, "a4o", platform="linux", env=env) == [] and os.path.exists(foreign),
          "remove leaves a file it did not make")

    # NixOS: steam-run for the installed launcher, appimage-run for the AppImage, nothing when neither is found
    which = {"steam-run": "/run/current-system/sw/bin/steam-run", "appimage-run": "/run/current-system/sw/bin/appimage-run"}.get
    t = shortcuts.desktop_text("tods", "T", launcher, shortcuts.fhs_wrapper(launcher, True, which))
    check(f'Exec=/run/current-system/sw/bin/steam-run "{launcher}" --play tods\n' in t, "NixOS: steam-run in front", t)
    img = os.path.join(home, "Games", "qwarks-awakening-launcher-0.4.2-x86_64.AppImage")
    t = shortcuts.desktop_text("tods", "T", img, shortcuts.fhs_wrapper(img, True, which))
    check("Exec=/run/current-system/sw/bin/appimage-run " in t and f"X-Qwarks-Awakening-Install={img}\n" in t,
          "NixOS AppImage: appimage-run in front; the install marker is the AppImage itself", t)
    check(shortcuts.fhs_wrapper(launcher, True, lambda _n: None) == [], "NixOS without steam-run: plain start")
    check(shortcuts.fhs_wrapper(launcher, False, which) == [], "not NixOS: plain start")

    # which launcher: $APPIMAGE over a mount; a mount alone is refused; the installed program beside tools/
    write(img, "x", 0o755)
    mount = os.path.join(tmp, ".mount_qwarksXYZ", "usr", "share", "qwarks-awakening")
    check(shortcuts.find_launcher("linux", {"APPIMAGE": img}, root=mount) == img, "$APPIMAGE: the AppImage's own file")
    check(shortcuts.find_launcher("linux", {}, root=mount) is None, "inside an AppImage mount without $APPIMAGE: none")
    check(shortcuts.find_launcher("linux", {}, root=app) == launcher, "installed: the program beside tools/")
    check(shortcuts.find_launcher("linux", {}, root=os.path.join(tmp, "checkout")) is None, "a source checkout: none")
    r = refused(shortcuts.add, lib, "tods", platform="linux", env={**env, "APPIMAGE": ""}, is_nixos=False)
    check(r is not None and "launcher program was not found" in r, "no launcher found: a REASON, nothing written", r)

    check(shortcuts.listing("linux", env) == sorted([want, coll[0]]), "list: only its own entries",
          shortcuts.listing("linux", env))
    gone = shortcuts.remove(lib, "collection", platform="linux", env=env)
    check(gone == [coll[0]] and not os.path.exists(coll[0]), "remove: the Collection's game entries", gone)
    check(shortcuts.remove(library(built=()), "tods", platform="linux", env=env) == [want],
          "remove works for a game whose build is gone")
    check("Unknown" in (refused(shortcuts.remove, lib, "../x", platform="linux", env=env) or ""), "a bad id is refused")


def test_windows(tmp):
    env = {"APPDATA": os.path.join(tmp, "Roaming"), "SystemRoot": r"C:\Windows"}
    launcher = r"C:\Users\p\AppData\Local\Programs\Qwark's Awakening\Qwarks-Awakening-launcher.exe"
    lnk = shortcuts.entry_path("a4o", "Ratchet & Clank: All 4 One", "win32", env)
    check(lnk == os.path.join(env["APPDATA"], "Microsoft", "Windows", "Start Menu", "Programs", "Qwark's Awakening",
                              "Ratchet & Clank - All 4 One.lnk"), "the .lnk goes into the setup's Start-menu folder", lnk)
    argv, e = shortcuts.windows_command(lnk, "a4o", "Ratchet & Clank: All 4 One", launcher, env)
    check(argv[0].endswith(os.path.join("System32", "WindowsPowerShell", "v1.0", "powershell.exe")) and
          argv[1:4] == ["-NoProfile", "-NonInteractive", "-Command"], "Windows PowerShell from SystemRoot, no profile", argv)
    script = argv[-1]
    check(script == shortcuts.PS_SCRIPT and all(v not in script for v in (lnk, launcher, "a4o", "All 4 One", "'s")),
          "the script text holds no title, path or id")
    check(e["QA_LNK"] == lnk and e["QA_TARGET"] == launcher and e["QA_ARGS"] == "--play a4o"
          and e["QA_ICON"] == launcher + ",0" and e["QA_WORK"] == os.path.dirname(launcher), "values as QA_* variables", e)
    seen = []

    class R:
        returncode, stderr = 0, ""

    def run(a, **kw):
        seen.append((a, kw))
        return R()
    lib = library(built=("a4o",))
    made = shortcuts.add(lib, "a4o", launcher=launcher, platform="win32", env=env, run=run)
    check(made == [lnk] and seen and seen[0][1]["env"]["QA_ARGS"] == "--play a4o", "add runs PowerShell once", made)

    class Bad:
        returncode, stderr = 1, "Exception calling Save\nAccess is denied.\n"
    r = refused(shortcuts.add, lib, "a4o", launcher=launcher, platform="win32", env=env, run=lambda a, **k: Bad())
    check(r is not None and "Access is denied." in r, "a PowerShell failure is a REASON", r)
    root = os.path.join(tmp, "win-app")
    write(os.path.join(root, names.LAUNCHER_EXE), "MZ")
    check(shortcuts.find_launcher("win32", {}, root=root) == os.path.join(root, names.LAUNCHER_EXE),
          "Windows: the launcher beside tools/")
    os.makedirs(os.path.dirname(lnk), exist_ok=True)
    for n in ("Qwark's Awakening.lnk", "Uninstall Qwark's Awakening.lnk", "Ratchet & Clank - All 4 One.lnk"):
        write(os.path.join(os.path.dirname(lnk), n), "lnk")
    check(shortcuts.listing("win32", env) == [lnk], "list: the game entries, not the setup's own")
    check(shortcuts.remove(lib, "a4o", platform="win32", env=env) == [lnk] and not os.path.exists(lnk), "remove the .lnk")


def test_engine_verb(tmp):
    home = os.path.join(tmp, "verb")
    lib_path = os.path.join(home, "library.json")
    write(lib_path, json.dumps(library()))
    launcher = os.path.join(home, "app", "qwarks-awakening")
    write(launcher, "#!/bin/sh\n", 0o755)
    env = dict(os.environ, HOME=home, XDG_DATA_HOME=os.path.join(home, "data"), APPIMAGE="")
    cat = os.path.join(HERE, "catalog.py")
    p = subprocess.run([sys.executable, cat, "shortcut", "add", "--library", lib_path, "--game", "tods",
                        "--launcher", launcher], env=env, capture_output=True, text=True)
    want = os.path.join(home, "data", "applications", "qwarks-awakening-tods.desktop")
    if sys.platform.startswith("linux"):
        check(p.returncode == 0 and f"OK {want}" in p.stdout and os.path.isfile(want),
              "catalog.py shortcut add: runs shortcuts.py", p.stdout + p.stderr)
    p = subprocess.run([sys.executable, cat, "shortcut", "add", "--library", lib_path, "--game", "a4o"], env=env,
                       capture_output=True, text=True)
    check(p.returncode == shortcuts.STARTUP_FAILURE and p.stdout.startswith("REASON "), "a refusal: REASON, exit 90",
          p.stdout + p.stderr)
    p = subprocess.run([sys.executable, cat, "shortcut", "add", "--library", os.path.join(home, "none.json"), "--game",
                        "tods"], env=env, capture_output=True, text=True)
    check(p.returncode == shortcuts.STARTUP_FAILURE and "library has not been made" in p.stdout, "no library: REASON")
    p = subprocess.run([sys.executable, cat, "shortcut", "frob"], env=env, capture_output=True, text=True)
    check(p.returncode == shortcuts.BAD_OPTIONS, "a bad verb: exit 91", p.returncode)


def test_install_sh_uninstall(tmp):
    if not sys.platform.startswith("linux") or not shutil.which("bash"):
        print("ok   install.sh half not run here (Linux only)")
        return
    home = os.path.join(tmp, "uninst")
    data = os.path.join(home, ".local", "share")
    app = os.path.join(data, "qwarks-awakening", "launcher")
    write(os.path.join(app, ".qwarks-awakening-install"), f"version=0\nlauncher={app}\n")
    apps = os.path.join(data, "applications")
    mine = os.path.join(apps, "qwarks-awakening-tods.desktop")
    other = os.path.join(apps, "qwarks-awakening-a4o.desktop")
    hand = os.path.join(apps, "qwarks-awakening-notes.desktop")
    write(mine, shortcuts.desktop_text("tods", "ToD", os.path.join(app, "qwarks-awakening")))
    write(other, shortcuts.desktop_text("a4o", "A4O", os.path.join(home, "Games", "x.AppImage")))
    write(hand, f"[Desktop Entry]\nName=notes\nX-Qwarks-Awakening-Install={app}\n")
    env = {"HOME": home, "PATH": os.environ.get("PATH", "/usr/bin:/bin")}
    p = subprocess.run(["bash", os.path.join(ROOT, "launcher", "linux", "install.sh"), "--uninstall"], env=env,
                       capture_output=True, text=True)
    check(p.returncode == 0 and not os.path.exists(mine), "install.sh --uninstall removes this launcher's game entries",
          p.stdout + p.stderr)
    check(os.path.exists(other) and os.path.exists(hand), "it leaves another launcher's entries and files it did not make")
    with open(os.path.join(ROOT, "launcher", "linux", "install.sh"), encoding="utf-8") as f:
        sh = f.read()
    check("/etc/NIXOS" in sh and "steam-run" in sh, "install.sh: the menu entry starts through steam-run on NixOS")


def test_rc_iss():
    with open(os.path.join(ROOT, "installer", "rc.iss"), encoding="utf-8") as f:
        iss = f.read()
    sec = iss.split("\n[UninstallDelete]\n", 1)[1].split("\n[", 1)[0]
    check('Type: files; Name: "{group}\\*.lnk"' in sec, "rc.iss: the uninstaller removes the per-game Start-menu entries")


def test_launcher_src():
    """The launcher's Manage menu runs the engine verb with the arguments shortcuts.py takes, and both add and remove."""
    with open(os.path.join(ROOT, "launcher", "src", "main.cpp"), encoding="utf-8") as f:
        src = f.read()
    for verb in ("add", "remove"):
        want = '{"shortcut", "%s", "--library", A.libPath, "--game", g.id}' % verb
        check(want in src, f"main.cpp: Manage runs 'shortcut {verb} --library --game'")
    check("AnyBuilt(g)" in src, "main.cpp: Add is offered only once something of the game is built")
    check('"Add to Start menu"' in src and '"Add to applications menu"' in src, "main.cpp: the item is named per system")


def main():
    tmp = tempfile.mkdtemp(prefix="test_shortcuts.")
    try:
        test_names_and_imports()
        test_titles()
        test_targets()
        test_linux(tmp)
        test_windows(tmp)
        test_engine_verb(tmp)
        test_install_sh_uninstall(tmp)
        test_rc_iss()
        test_launcher_src()
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("test_shortcuts:", "FAIL" if FAILS else "PASS")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
