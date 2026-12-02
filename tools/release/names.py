"""The product's public name (Qwark's Awakening: a fan project's name, after a character from the series; not
official), its tag, links and release asset names in one place, as the Killzone 3 port's tools/release/names.py (same
author, MIT). The release tools take their names from here; public/README.md carries the same name and tag by hand.
"""

# The release version: vMAJOR.MINOR.PATCH tags, a pre-release while the major version is 0. Mirrors:
# port/rc/CMakeLists.txt project VERSION (the exe; tools/build-rc.sh checks RC_RELEASE_TAG against it) and
# CITATION.cff version. tools/release/bump_version.py edits them together; --agree checks. A release tag must be
# "v" + VERSION (the release workflow refuses any other).
VERSION = "0.4.2"
# The game the setup accepts (tools/lift.sh lifts this EBOOT): Tools of Destruction, US disc, PARAM.SFO VERSION
# 02.00, no update. The recomp card (.recomp.json) original.serial / revision repeat these.
SERIAL = "BCUS98127"
REGION = "US"
DISC_VERSION = "02.00"
UPDATE_VERSION = None                               # no update PKG is applied (none exists in the library for ToD)

PRODUCT = "Qwark's Awakening"                       # every title a player reads (art, later installer and launcher)
TAG = "Ratchet & Clank (PS3) // Unofficial PC Port"   # the "GAME // UNOFFICIAL PC PORT" tag (art: upper case)
DESCRIPTION = f"{TAG} (static recompilation)"        # public/README.md's second line
WORDMARK = ("QWARK'S", "AWAKENING")                 # the art's wordmark: gold word, steel word
OWNER = "undecuple"
REPO_SLUG = "qwarks-awakening"                       # github.com/OWNER/REPO_SLUG

REPO_URL = f"https://github.com/{OWNER}/{REPO_SLUG}"
NAME_NOTE = ("Qwark's Awakening is a fan project, not affiliated with or endorsed by Sony Interactive Entertainment "
             "or Insomniac Games.")

# Release assets (the release workflow and pack_zip.py; test_names.py checks the shapes). The launcher zip carries the
# launcher preview only: never a game program, never a game file.
ASSET_STEM = "Qwarks-Awakening"                    # PRODUCT without the apostrophe, words joined by '-'
LAUNCHER_EXE = "Qwarks-Awakening-launcher.exe"      # the launcher's name inside the zip


def launcher_zip_name(version):
    """The bare launcher's release asset: Qwarks-Awakening-<version>-launcher-only.zip (listed in SHA256SUMS). 2026-11-26
    (RecompLauncher review): no system/processor words in its name, so RecompLauncher, which picks the Windows file
    of a release by those words, takes the full build zip (build_zip_name) and never this one."""
    return f"{ASSET_STEM}-{version}-launcher-only.zip"


def launcher_zip_top(version):
    """The one folder every zip entry sits under."""
    return f"{ASSET_STEM}-{version}-launcher"


# Launcher phase 4 (one release vX.Y.Z, two downloads from the same file list). The full build zip holds the bare
# launcher's files plus the build kit (the release's source subset, the patched ps3recomp, llvm-mingw, CMake, Ninja,
# their licences and KIT_MANIFEST). The bare launcher downloads the same full zip on the player's first Build, only
# after asking, and installs the kit files listed in KIT_MANIFEST, each checked against the hash built into it.
KIT_MANIFEST = "kit.json"
REPO_API = f"https://api.github.com/repos/{OWNER}/{REPO_SLUG}"   # the opt-in "check for new releases" (releases list)


def build_zip_name(version):
    """The full build download: Qwarks-Awakening-<version>-Windows-x64.zip (listed in SHA256SUMS). 2026-11-26
    (RecompLauncher review): the one release file named for Windows x64, the shape RecompLauncher's docs ask for
    (`MyRecomp-v1.2.0-Windows-x64.zip`); was ...-build-windows-x64.zip up to 0.4.1."""
    return f"{ASSET_STEM}-{version}-Windows-x64.zip"


def build_zip_top(version):
    """The one folder every entry of the full build zip sits under."""
    return f"{ASSET_STEM}-{version}"


def symbols_zip_name(version):
    """the launcher's own debug information (split from the release exe), an optional asset fetched on request."""
    return f"{ASSET_STEM}-{version}-launcher-symbols.zip"


def setup_exe_name(version):
    """0.3.1: the installer, the main download: Qwarks-Awakening-<version>-setup-windows-x64.exe. installer/rc.iss
    builds it from the full build zip's folder (OutputBaseFilename = this name without .exe; test_rc_iss.py)."""
    return f"{ASSET_STEM}-{version}-setup-windows-x64.exe"


# The Linux launcher (0.4.0, linux-launcher-plan.md s.6): one tarball with the native launcher, its engine, the build
# files and install.sh (tools/release/pack_linux.py). Lower case, as Linux packages are named.
LINUX_STEM = "qwarks-awakening"
LINUX_PROGRAM = "qwarks-awakening"                  # the launcher program inside the tarball (and the command install.sh links)


def linux_tar_name(version):
    """The Linux download: qwarks-awakening-launcher-<version>-linux-x86_64.tar.gz (listed in SHA256SUMS)."""
    return f"{LINUX_STEM}-launcher-{version}-linux-x86_64.tar.gz"


def linux_appimage_name(version):
    """The Linux launcher's AppImage (pack_appimage.py): the same contents as the tarball, run in place."""
    return f"{LINUX_STEM}-launcher-{version}-x86_64.AppImage"


def linux_tar_top(version):
    """The one folder every tarball entry sits under."""
    return f"{LINUX_STEM}-launcher-{version}"


def release_tag(version):
    """the release that carries the downloads is the launcher's, tag launcher-v<version> (games have notes-only
    releases <id>-v<version>; releases before 0.3.0 were tagged v<version>)."""
    return f"launcher-v{version}"


def release_asset_url(version, asset):
    """Where GitHub serves a release asset of the launcher release of <version>."""
    return f"{REPO_URL}/releases/download/{release_tag(version)}/{asset}"
