#!/usr/bin/env python3
"""Host test for the GitHub workflows and dependabot.yml (public/.github in this repository, .github in the public
tree). Text checks only (standard library, no YAML parser, no network). Adapted from the Killzone 2 and Killzone 3
ports' tools/release/test_workflows.py (same author, MIT).

  - every `uses:` of an action is pinned to a full 40-hex commit SHA with its version in a comment; every checkout
    keeps no credentials (persist-credentials: false); top-level permissions are set; no secret beyond the run's own
    token; no privileged trigger (pull_request_target, workflow_run);
  - release.yml: a launcher-vX.Y.Z or <catalogue game id>-vX.Y.Z tag push or workflow_dispatch only; read-only by default and every job sets its own
    permissions; only the publish job can write, it runs on tag pushes only and checks out no code; concurrency per
    ref without cancel-in-progress; the tag must be v + names.VERSION in the build and in publish; the notes come from
    the CHANGELOG (release_notes.py) before the toolchain is fetched and travel in the artifact as release-body.md;
    every file publish uses is in the artifact the launcher job uploads; `gh release create TAG --draft --latest
    --verify-tag --title TAG --notes-file release-body.md`, never --prerelease; an existing release is refused;
    no --clobber, upload, edit or delete, no tag or push; SHA256SUMS (setup exe + three zips + the Linux tarball, no
    per-file .sha256 since 0.3.1) checked before the release is created; the gh CLI runs outside a checkout with GH_REPO set; the zip bundles the pinned Python
    embeddable package (PSF credited in the header); the toolchain manifest is checked
    --strict; only the imgui and ps3recomp submodules are fetched and the native Python patcher prepares the toolkit;
    no game file is named;
  - release.yml (2026-11-03 review): the version mirrors are grepped with the dots escaped (the step is run in a temp
    tree: 0x2x0 must not pass for 0.2.0); the built exe's imports are checked (pe_imports.py --allow SDL3.dll);
    the Windows-host toolchain only; the 14-day artifact retention is explained;
  - release.yml installer job (0.3.1): after the launcher job, read-only plus actions: read, no rebuild (the
    full build zip from the launcher artifact), Inno Setup pinned by version and SHA-256 from toolchain.json build_tools,
    ISCC on installer/rc.iss with the payload and version, the setup exe (names.setup_exe_name) uploaded and published;
  - release.yml linux job (0.4.0): launcher tags and the dry run, read-only, ubuntu-22.04, the version checked, the
    pinned SDL3 source / CMake / Ninja and the apt list from the repository, then test, build, import check (glibc
    2.35 at most), pack, smoke test, upload; publish takes the tarball from this run;
  - ci.yml: runs the release tools' host tests (every tools/release/test_*.py through run-host-tests.sh in strict mode,
    so a SKIP or a silent exit 0 fails; the step is run on a fixture tree here; the launcher navigation test runs with
    --launcher on the native launcher that the launcher-linux job builds) and fetch_toolchain.py --check --strict,
    prepares the patched toolkit on native Windows, and cross-compiles the launcher (launcher-build) with the pinned
    Linux llvm-mingw and checks its imports;
  - release.yml build provenance (0.4.3, 2026-12-11 review F1): a separate attest job (needs launcher, installer and
    linux; launcher tags and the dry run) with no checkout and no run step downloads only their three artifacts
    (actions/download-artifact, no GitHub token) and runs actions/attest-build-provenance (ATTEST_PIN, a 40-hex commit
    with its tag in a comment) once, its subject-path naming exactly the six files publish releases (no glob);
    the permission table PERMS is exact for every job: attest alone holds `id-token: write` and `attestations:
    write`, the two publish jobs alone `contents: write`, the build jobs are back to their 0.4.2 permissions, nothing
    else writes; publish needs attest; the docs tell players how to run `gh attestation verify`;
  - release.yml tag on main (0.4.3, 2026-12-11 review F5): the launcher, linux and game-notes jobs (every job that
    checks out code; publish and game-publish need them) run the same "Tag on main" step as their first step after the
    checkout, before any build; run here against a fixture repository: a tag on main's head and on an older main commit
    pass (one commit deep, as the checkout; main fetched as the step does), a tag on a side branch fails, a dispatch on a branch is not checked;
  - the Windows host-test list (0.4.3; Project Helghast 0.1.13): release.yml's launcher job and ci.yml's release-tools-windows job
    run the same script on tools/release/windows-tests.txt (every listed test exists, tools/release/test_*.py, once);
    the ci job sets up as the launcher job does (windows-latest, LF, submodules, python3, PYTHONUTF8, bash) with
    contents: read only; the script is run here on a fixture list (pass, a failing test named, an empty list, CRLF);
  - dependabot.yml: github-actions updates, weekly, grouped.

    python3 tools/release/test_workflows.py
"""
import glob
import json
import os
import re
import shutil
import subprocess
import tempfile
import textwrap
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
GH = os.path.join(ROOT, "public", ".github")
if not os.path.isdir(GH):
    GH = os.path.join(ROOT, ".github")          # the public tree ships public/ at its root
WF = os.path.join(GH, "workflows")
FAILS = []
USES = re.compile(r"^\s*(?:-\s+)?uses:\s*(\S+)(.*)$")
# actions/attest-build-provenance v4.2.2 (tag v4.2.2 = commit 4d101475..., read with gh api on 2026-12-14; the
# sibling ports pin the same commit). A Dependabot bump changes both the pin and this line.
ATTEST_PIN = "actions/attest-build-provenance@4d101475d8b20a2381f78447822ac1eab6504dd8"
DOWNLOAD_PIN = "actions/download-artifact@9000827ccba6bdab643e8b6fd33ac0654aef8333"   # v8.0.2 (gh api, 2026-12-14)
# The exact permission block of every release.yml job, in order (F1: attest alone signs: the publish jobs alone
# write contents; the build jobs as in 0.4.2).
PERMS = {
    "launcher": [("contents", "read")],
    "linux": [("contents", "read")],
    "installer": [("contents", "read"), ("actions", "read")],
    "attest": [("contents", "read"), ("id-token", "write"), ("attestations", "write")],
    "publish": [("contents", "write"), ("actions", "read")],
    "game-notes": [("contents", "read")],
    "game-publish": [("contents", "write"), ("actions", "read")],
}


def check(cond, what, detail=""):
    print(("ok   " if cond else "FAIL ") + what + ("" if cond else f"\n     {str(detail)[:600]}"))
    if not cond:
        FAILS.append(what)


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def jobs(text):
    """-> {job name: its text} for a workflow's top-level `jobs:` block (two-space indented job keys)."""
    m = re.search(r"^jobs:\n", text, re.M)
    if not m:
        return {}
    body, out = text[m.end():], {}
    parts = re.split(r"^  ([A-Za-z0-9_-]+):\s*\n", body, flags=re.M)
    for i in range(1, len(parts) - 1, 2):
        out[parts[i]] = parts[i + 1]
    return out


def code(text):
    """The text without comment lines (so a comment naming a forbidden command does not count)."""
    return "\n".join(ln for ln in text.splitlines() if not ln.lstrip().startswith("#"))


def test_common(files):
    for p in files:
        name = os.path.basename(p)
        t = read(p)
        check(re.search(r"^permissions:", t, re.M) is not None, f"{name}: top-level permissions set")
        for line in t.splitlines():
            m = USES.match(line)
            if not m or m.group(1).startswith("./"):
                continue
            ref, rest = m.group(1), m.group(2)
            ok = re.fullmatch(r"[\w.-]+/[\w./-]+@[0-9a-f]{40}", ref) is not None and re.search(r"#\s*v\d", rest)
            check(bool(ok), f"{name}: {ref.split('@')[0]} pinned to a commit SHA with its version", line.strip())
        secrets = set(re.findall(r"secrets\.([A-Za-z_][A-Za-z0-9_]*)", t)) - {"GITHUB_TOKEN"}
        if name == "release-notify.yml":  # its one secret is the Discord webhook, checked in test_release_notify
            secrets -= {"DISCORD_RELEASE_WEBHOOK"}
        check(not secrets, f"{name}: no secret beyond the run's own token", secrets)
        for m in re.finditer(r"uses: actions/checkout@\S+[^\n]*\n((?:\s{8,}[^\n]*\n)*)", t):
            check("persist-credentials: false" in m.group(1), f"{name}: checkout keeps no credentials", m.group(0))
        check("pull_request_target" not in t and "workflow_run" not in t, f"{name}: no privileged trigger")


def upload_paths(job):
    m = re.search(r"uses: actions/upload-artifact@\S+[^\n]*\n(?:.*\n)*?\s+path: \|\n((?:\s{12,}\S[^\n]*\n)+)", job)
    return [ln.strip() for ln in m.group(1).splitlines()] if m else []


def job_perms(job):
    """-> [(scope, level)] of a job's own `permissions:` block (comments after a value are ignored)."""
    perms = re.search(r"^    permissions:\n((?:      [^\n]*\n)+)", job, re.M)
    return re.findall(r"^      (\w[\w-]*):\s*(\w+)", perms.group(1), re.M) if perms else []


def test_attest(js):
    """F1 (2026-12-11 review): provenance for every published file, signed by a job that runs no build code."""
    t = read(os.path.join(WF, "release.yml"))
    top = re.search(r"^permissions:\n((?:  [^\n]*\n)+)", t, re.M)
    tp = re.findall(r"^  (\w[\w-]*):\s*(\w+)", top.group(1), re.M) if top else []
    check(tp == [("contents", "read")], "release.yml: top-level permissions are contents: read only", tp)
    check(set(js) == set(PERMS), "release.yml: the permission table covers every job", sorted(js))
    for job, body in js.items():
        check(job_perms(body) == PERMS.get(job), f"release.yml: job {job} permissions are exactly {PERMS.get(job)}",
              job_perms(body))
    # every `: write` of the file sits in those blocks (none in a step, a with: or a second permissions block)
    allw = re.findall(r"^\s+[\w-]+:\s*write\b", code(t), re.M)
    check(len(allw) == sum(lv == "write" for v in PERMS.values() for _, lv in v) and "write-all" not in t,
          "release.yml: no write permission outside the job permission blocks", allw)
    signers = [j for j, b in js.items() if {("id-token", "write"), ("attestations", "write")} & set(job_perms(b))]
    check(signers == ["attest"], "release.yml: attest is the only job with id-token: write or attestations: write", signers)
    at = js.get("attest", "")
    check("needs: [launcher, installer, linux]\n" in at
          and "if: github.event_name == 'workflow_dispatch' || startsWith(github.ref_name, 'launcher-v')" in at,
          "release.yml: attest runs after the three build jobs, on launcher tags and the dry run")
    steps = re.findall(r"^      - (?:name: [^\n]*\n        )?(uses|run): ?(\S*)", at, re.M)
    check(steps == [("uses", DOWNLOAD_PIN)] * 3 + [("uses", ATTEST_PIN)],
          "release.yml: attest is three artifact downloads, then one attest step; no checkout, no run step", steps)
    check("actions/checkout" not in at and "run:" not in code(at) and "github-token" not in at and "secrets." not in at
          and "GH_TOKEN" not in at and "env:" not in at,
          "release.yml: attest checks out nothing, runs no script and passes no token (the actions' defaults only)")
    names = re.findall(r"^          name: ([^\n]+)", at, re.M)
    check(names == ["${{ needs.launcher.outputs.artifact }}", "${{ needs.installer.outputs.artifact }}",
                    "${{ needs.linux.outputs.artifact }}"]
          and at.count("path: ${{ runner.temp }}/release-assets\n") == 3,
          "release.yml: attest downloads only the launcher, installer and linux artifacts, outside any checkout", names)
    a = at.find(ATTEST_PIN)
    w = re.search(r"subject-path: \|\n((?:            \S[^\n]*\n)+)", at[a:]) if a >= 0 else None
    subj = [ln.strip() for ln in w.group(1).splitlines()] if w else []
    # the files publish releases (all but SHA256SUMS, which publish makes from them), each by its job output
    pub = js.get("publish", "")
    cmd = re.search(r"gh release create ((?:[^\n]*\\\n)*[^\n]*)", code(pub))
    rel = re.findall(r'"\$(\w+)"', re.sub(r"\\\n\s*", " ", cmd.group(1))) if cmd else []
    env = dict(re.findall(r"^          (\w+): \$\{\{ (needs\.[\w.-]+) \}\}", pub, re.M))
    want = ["${{ runner.temp }}/release-assets/${{ " + env.get(v, "?") + " }}" for v in rel if v != "GITHUB_REF_NAME"]
    check(len(want) == 6 and subj == want and all("*" not in s for s in subj),
          "release.yml: attest names exactly the six files publish releases (named by the jobs' outputs, no glob)",
          (subj, want))
    # each subject is a file its job uploads: the launcher zips, the setup exe, the tarball and the AppImage
    up = {"launcher": upload_paths(js.get("launcher", "")), "linux": upload_paths(js.get("linux", ""))}
    for s in subj:
        m = re.search(r"needs\.(\w+)\.outputs\.(\w+)", s)
        job, out = m.groups() if m else ("?", "?")
        if out == "setup_exe":
            ok = "path: build/release-out/${{ needs.launcher.outputs.setup_exe }}" in js.get("installer", "")
        else:
            ok = f"build/release-out/${{{{ steps.ver.outputs.{out} }}}}" in up.get(job, [])
        check(ok, f"release.yml: attest subject {out} is a file its job uploads", s)
    check("needs: [launcher, installer, linux, attest]" in pub,
          "release.yml: publish needs attest (nothing is published unattested)")
    for job in ("launcher", "linux", "installer", "publish", "game-notes", "game-publish"):
        check("attest-build-provenance" not in js.get(job, ""), f"release.yml: {job} signs nothing")
    docs = os.path.join(os.path.dirname(GH), "docs", "KNOWN_ISSUES.md")
    check(os.path.isfile(docs) and "gh attestation verify FILE -R undecuple/qwarks-awakening" in read(docs),
          "docs/KNOWN_ISSUES.md: players are told how to verify a download (gh attestation verify)")


def tag_on_main_script(body):
    m = re.search(r"- name: Tag on main[^\n]*\n\s+run: \|\n((?:          [^\n]*\n|\n)+)", body)
    return textwrap.dedent(m.group(1)) if m else None


def test_tag_on_main(js):
    """F5 (2026-12-11 review): a release tag's commit must be on main, checked before anything is built."""
    scripts = {}
    for job in ("launcher", "linux", "game-notes"):
        body = js.get(job, "")
        steps = re.findall(r"^      - (?:name: ([^\n]+)|uses: (\S+))", body, re.M)
        names = [n or u.split("@")[0] for n, u in steps]
        i = next((k for k, n in enumerate(names) if n.startswith("Tag on main")), -1)
        check(names.count(names[i]) == 1 if i >= 0 else False, f"release.yml: {job} has one Tag on main step", names)
        check(i >= 0 and [n for n in names[:i] if n != "Line endings as committed"] == ["actions/checkout"],
              f"release.yml: {job} checks the tag right after the checkout, before any other step", names[:i + 1])
        s = tag_on_main_script(body)
        check(s is not None and "git merge-base --is-ancestor \"$GITHUB_SHA\" origin/main" in s
              and "+refs/heads/main:refs/remotes/origin/main" in s and '[ "$GITHUB_REF_TYPE" = tag ]' in s,
              f"release.yml: {job} fetches main and refuses a tag whose commit is not on origin/main", s)
        scripts[job] = s
    check(len(set(scripts.values())) == 1, "release.yml: the three Tag on main steps are the same script")
    check("needs: launcher" in js.get("installer", "") and "needs: [launcher, installer, linux, attest]" in js.get("publish", "")
          and "needs: game-notes" in js.get("game-publish", ""),
          "release.yml: every job that builds or publishes needs a job that ran Tag on main")
    s = scripts.get("launcher")
    bash, git = shutil.which("bash"), shutil.which("git")
    check(bool(s and bash and git), "release.yml Tag on main: script, bash and git found for the run", (bash, git))
    if not (s and bash and git):
        return
    with tempfile.TemporaryDirectory() as d:
        env = dict(os.environ, GIT_CONFIG_NOSYSTEM="1", GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@example.invalid",
                   GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@example.invalid", GIT_TERMINAL_PROMPT="0")

        def g(*a, cwd):
            r = subprocess.run([git, "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", *a], cwd=cwd, env=env,
                               capture_output=True, text=True, timeout=60)
            if r.returncode:
                raise RuntimeError(f"git {a}: {r.stderr}")
            return r.stdout.strip()

        src, bare = os.path.join(d, "src"), os.path.join(d, "origin.git")
        os.makedirs(src)
        g("-c", "init.defaultBranch=main", "init", "-q", cwd=src)
        sha = {}
        for n in ("m1", "m2", "m3"):
            g("commit", "-q", "--allow-empty", "-m", n, cwd=src)
            sha[n] = g("rev-parse", "HEAD", cwd=src)
        g("checkout", "-q", "-b", "side", sha["m1"], cwd=src)
        g("commit", "-q", "--allow-empty", "-m", "s1", cwd=src)
        sha["s1"] = g("rev-parse", "HEAD", cwd=src)
        for tag, c in (("launcher-v9.9.9", "m3"), ("launcher-v9.9.8", "m2"), ("launcher-v9.9.7", "s1")):
            g("tag", "-a", "-m", tag, tag, sha[c], cwd=src)
        g("clone", "-q", "--bare", src, bare, cwd=d)

        def run(tag, ref_type="tag", commit=None):
            w = tempfile.mkdtemp(dir=d)
            g("init", "-q", cwd=w)
            g("remote", "add", "origin", bare, cwd=w)
            # as actions/checkout: the one commit, one deep
            g("fetch", "-q", "--no-tags", "--depth", "1", "origin", f"+refs/tags/{tag}:refs/tags/{tag}", cwd=w)
            g("checkout", "-q", "--detach", tag, cwd=w)
            # inside .git (not a work-tree file) and named relative to cwd, as test_version_step does on Windows
            sp = os.path.join(w, ".git", "step.sh")
            with open(sp, "w", newline="\n") as f:
                f.write(s)
            r = subprocess.run([bash, "-e", ".git/step.sh"], cwd=w, capture_output=True, text=True, timeout=120,
                               env=dict(env, GITHUB_REF_TYPE=ref_type, GITHUB_REF_NAME=tag,
                                        GITHUB_SHA=commit or g("rev-parse", "HEAD", cwd=w)))
            fetched = subprocess.run([git, "rev-parse", "-q", "--verify", "origin/main"], cwd=w, env=env,
                                     capture_output=True, text=True).returncode == 0
            return r.returncode, r.stdout + r.stderr, fetched

        rc, out, _ = run("launcher-v9.9.9")
        check(rc == 0 and "is on origin/main" in out, "release.yml Tag on main: a tag on main's head passes", out)
        rc, out, _ = run("launcher-v9.9.8")
        check(rc == 0 and "is on origin/main" in out,
              "release.yml Tag on main: a tag on an older main commit passes (one commit deep, main fetched)", out)
        rc, out, _ = run("launcher-v9.9.7")
        check(rc != 0 and "not on main" in out and sha["s1"] in out,
              "release.yml Tag on main: a tag on a side branch fails with a clear error", out)
        rc, out, fetched = run("launcher-v9.9.7", ref_type="branch")
        check(rc == 0 and not fetched, "release.yml Tag on main: a dispatch on a branch is not checked (nothing fetched)",
              out)


WINLIST = "tools/release/windows-tests.txt"


def host_tests_script(body):
    m = re.search(r"- name: Host tests of the release tools\n(?:\s+#[^\n]*\n)*\s+run: \|\n((?:          [^\n]*\n)+)", body)
    return textwrap.dedent(m.group(1)) if m else None


def test_windows_tests(lj, cw):
    """One list of Windows host tests, run by release.yml at a tag and by ci.yml on every push (Project Helghast 0.1.13)."""
    lp = os.path.join(ROOT, *WINLIST.split("/"))
    with open(lp, encoding="utf-8") as f:
        listed = [ln.strip() for ln in f if ln.strip() and not ln.lstrip().startswith("#")]
    check(listed and len(set(listed)) == len(listed) and all(re.fullmatch(r"tools/release/test_\w+\.py", x) for x in listed),
          f"{WINLIST}: tools/release/test_*.py paths, each once", listed)
    missing = [x for x in listed if not os.path.isfile(os.path.join(ROOT, *x.split("/")))]
    check(not missing, f"{WINLIST}: every listed test exists", missing)
    check("tools/release/test_workflows.py" in listed, f"{WINLIST}: lists test_workflows.py (it failed on Windows at the "
          "0.4.2 tag)")
    rs, cs = host_tests_script(lj), host_tests_script(cw)
    check(rs is not None and WINLIST in rs and "for t in test_" not in rs,
          f"release.yml: the launcher job's host tests come from {WINLIST}", rs)
    check(cs is not None and cs == rs, "ci.yml: release-tools-windows runs release.yml's host-test script unchanged", (rs, cs))
    check("runs-on: windows-latest" in cw and "runs-on: windows-latest" in lj and job_perms(cw) == [("contents", "read")]
          and 'PYTHONUTF8: "1"' in cw and "shell: bash" in cw
          and "git config --global core.autocrlf false" in cw and cw.index("core.autocrlf") < cw.index("actions/checkout")
          and "git submodule update --init --depth 1 third_party/imgui third_party/ps3recomp" in cw
          and "exec python" in cw and "pull_request" in read(os.path.join(WF, "ci.yml")).split("\njobs:")[0],
          "ci.yml: release-tools-windows sets up as the launcher job (windows-latest, LF, submodules, python3, "
          "PYTHONUTF8, bash), contents: read only, on push and pull_request")
    if rs is None or not shutil.which("bash"):
        check(False, "release.yml host-test script found and bash present for the run")
        return
    py = sys.executable.replace("\\", "/")
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "tools", "release"))
        for n, body in {"test_a.py": "print('a ok')", "test_b.py": "print('b ok')",
                        "test_bad.py": "raise SystemExit(1)"}.items():
            with open(os.path.join(d, "tools", "release", n), "w") as f:
                f.write(body + "\n")

        def run(lines, crlf=False):
            with open(os.path.join(d, *WINLIST.split("/")), "w", newline="\r\n" if crlf else "\n") as f:
                f.write("\n".join(lines) + "\n")
            with open(os.path.join(d, "step.sh"), "w", newline="\n") as f:
                f.write(rs.replace("python3 ", f'"{py}" '))
            r = subprocess.run([shutil.which("bash"), "-e", "step.sh"], cwd=d, capture_output=True, text=True, timeout=120)
            return r.returncode, r.stdout + r.stderr

        rc, out = run(["# c", "", "tools/release/test_a.py", "tools/release/test_b.py"])
        check(rc == 0 and "a ok" in out and "b ok" in out and "2 Windows host tests passed" in out,
              "host-test script: every listed test runs, comments and blank lines skipped", out)
        rc, out = run(["tools/release/test_a.py", "tools/release/test_bad.py", "tools/release/test_b.py"])
        check(rc != 0 and "test_bad.py" in out and "b ok" in out,
              "host-test script: a failing test fails the step at the end and is named; the rest still run", out)
        rc, out = run(["# nothing"])
        check(rc != 0 and "no test listed" in out, "host-test script: an empty list fails", out)
        rc, out = run(["tools/release/test_a.py"], crlf=True)
        check(rc == 0 and "a ok" in out, "host-test script: a CRLF list still runs", out)


def test_installer_job(ij, pub):
    """The installer job (0.3.1)."""
    check("needs: launcher" in ij and "if: github.event_name == 'workflow_dispatch' || startsWith(github.ref_name, 'launcher-v')" in ij,
          "release.yml: installer runs after the launcher job, on launcher tags and the dry run")
    pl = job_perms(ij)
    check(sorted(pl) == [("actions", "read"), ("contents", "read")],
          "release.yml: installer is read-only (contents: read, actions: read for gh run download)", pl)
    check("runs-on: windows-2022" in ij and "core.autocrlf false" in ij and ij.index("core.autocrlf") < ij.index("actions/checkout"),
          "release.yml: installer on windows-2022, LF kept before checkout")
    check('gh run download "$GITHUB_RUN_ID" --name "$ARTIFACT"' in ij and "ARTIFACT: ${{ needs.launcher.outputs.artifact }}" in ij
          and "BUILD_ZIP: ${{ needs.launcher.outputs.build_zip }}" in ij and "-m zipfile -e" in ij
          and "build_launcher.sh" not in ij and "pack_zip.py" not in ij and "fetch_toolchain.py" not in ij,
          "release.yml: installer unpacks the launcher job's full build zip, no rebuild")
    with open(os.path.join(ROOT, "tools", "release", "toolchain.json"), encoding="utf-8") as f:
        pin = [b for b in json.load(f).get("build_tools", []) if b["name"] == "innosetup"]
    ver = re.search(r'INNO_VERSION: "([\d.]+)"', ij)
    check(len(pin) == 1 and re.fullmatch(r"[0-9a-f]{64}", pin[0]["sha256"]) and ver and ver.group(1) == pin[0]["version"]
          and pin[0]["url"].startswith("https://github.com/jrsoftware/issrc/releases/download/"),
          "release.yml: INNO_VERSION equals the toolchain.json build_tools pin (official jrsoftware/issrc release, SHA-256)",
          (pin, ver and ver.group(1)))
    check("ConvertFrom-Json).build_tools" in ij and "Get-FileHash $exe -Algorithm SHA256" in ij
          and "if ($got -ne $pin.sha256)" in ij and ij.index("if ($got -ne $pin.sha256)") < ij.index("Start-Process $exe"),
          "release.yml: the Inno Setup download is hash-checked before it runs")
    check('"/DAppVersion=$env:VERSION" "/DPayload=$env:PAYLOAD"' in ij and "installer\\rc.iss" in ij
          and "SETUP_EXE: ${{ needs.launcher.outputs.setup_exe }}" in ij and "names.setup_exe_name(sys.argv[1])" in js_launcher_text(),
          "release.yml: ISCC compiles installer/rc.iss with the version and payload; the setup name comes from names.py")
    check("python3 tools/release/test_rc_iss.py" in ij, "release.yml: installer runs the rc.iss checks first")
    check("path: build/release-out/${{ needs.launcher.outputs.setup_exe }}" in ij and "name: ${{ steps.names.outputs.artifact }}" in ij
          and "artifact: ${{ steps.names.outputs.artifact }}" in ij and "SETUP_ARTIFACT: ${{ needs.installer.outputs.artifact }}" in pub
          and 'gh run download "$GITHUB_RUN_ID" --name "$SETUP_ARTIFACT"' in pub,
          "release.yml: the setup exe travels in its own artifact to publish")


def test_linux_job(lx, pub):
    """The Linux launcher job (0.4.0, linux-launcher-plan.md s.6)."""
    check("if: github.event_name == 'workflow_dispatch' || startsWith(github.ref_name, 'launcher-v')" in lx,
          "release.yml: linux runs on launcher tags and the dry run only")
    pl = job_perms(lx)
    check(pl == [("contents", "read")], "release.yml: linux is read-only", pl)
    check("runs-on: ubuntu-22.04" in lx, "release.yml: linux on ubuntu-22.04 (the oldest hosted Ubuntu: glibc 2.35)")
    check('[ "$v" != "$want" ]' in lx and "names.VERSION" in lx and "bump_version.py --agree" in lx,
          "release.yml: linux checks tag == names.VERSION and the version mirrors")
    check("git submodule update --init --depth 1 third_party/imgui third_party/ps3recomp" in lx
          and "submodules:" not in code(lx) and "bash tools/ps3recomp-patched.sh" in lx,
          "release.yml: linux fetches the imgui and ps3recomp submodules only and patches ps3recomp")
    check("tools/release/linux-build-packages.txt" in lx and "fetch_toolchain.py --check --strict" in lx
          and "fetch_toolchain.py --only sdl3-source,cmake-linux,ninja-linux,appimagetool,appimage-runtime,"
              "appimage-runtime-license" in lx,
          "release.yml: linux takes the apt list from the repository and the pinned SDL3 source, CMake, Ninja, "
          "appimagetool and the AppImage runtime with its licence")
    for n in ("appimagetool", "appimage-runtime", "appimage-runtime-license"):
        a = comps_all().get(n, {})
        check(a.get("linux") == "release" and re.fullmatch(r"[0-9a-f]{64}", a.get("sha256", "")) is not None
              and a.get("pin") == "confirmed", f"toolchain.json: {n} pinned (version and SHA-256), release-build only", a)
    ai = lx[lx.index("pack_appimage.py --program"):] if "pack_appimage.py --program" in lx else ""
    check('--appimagetool "$trees/appimagetool/appimagetool-x86_64.AppImage"' in ai
          and '--runtime "$trees/appimage-runtime/runtime-x86_64"' in ai
          and '--runtime-license "$trees/appimage-runtime-license/LICENSE"' in ai and "--glibc-max 2.35" in ai
          and "names.linux_appimage_name(sys.argv[1])" in lx,
          "release.yml: the AppImage from the pinned appimagetool and runtime (glibc 2.35 at most); its name from names.py")
    with open(os.path.join(ROOT, "tools", "release", "toolchain.json"), encoding="utf-8") as f:
        comps = {c["name"]: c for c in json.load(f)["components"]}
    s = comps.get("sdl3-source", {})
    check(s.get("linux") == "release" and s.get("version") == comps.get("sdl3", {}).get("version")
          and re.fullmatch(r"[0-9a-f]{64}", s.get("sha256", "")) is not None,
          "toolchain.json: sdl3-source pinned, the same SDL version as the Windows package, release-build only", s)
    order = ["test_pack_linux.py", "build_launcher_linux.sh build/launcher-linux",
             "pack_linux.py --check-elf build/launcher-linux/qwarks-awakening --glibc-max 2.35",
             "test_launcher_navigation.py --launcher build/launcher-linux/qwarks-awakening",
             "pack_linux.py --program build/launcher-linux/qwarks-awakening", "smoke_linux.sh",
             "pack_appimage.py --program build/launcher-linux/qwarks-awakening", "smoke_appimage.sh"]
    check(all(o in lx for o in order) and [lx.index(o) for o in order] == sorted(lx.index(o) for o in order),
          "release.yml: linux tests, builds, checks the imports, runs the launcher navigation test, packs, "
          "installs/starts/removes the tarball, then packs and starts the AppImage", order)
    check("test_pack_appimage.py" in lx and lx.index("test_pack_appimage.py") < lx.index("build_launcher_linux.sh"),
          "release.yml: linux runs the AppImage packaging test before the build")
    check("--glibc-max 2.35" in lx[lx.index("pack_linux.py --program"):] and "names.linux_tar_name(sys.argv[1])" in lx,
          "release.yml: the tarball is refused above glibc 2.35; its name comes from names.py")
    paths = upload_paths(lx)
    check(paths == ["build/release-out/${{ steps.ver.outputs.tarball }}", "build/release-out/${{ steps.ver.outputs.appimage }}"]
          and "retention-days: 14" in lx
          and "name: ${{ steps.ver.outputs.artifact }}" in lx and "artifact: ${{ steps.ver.outputs.artifact }}" in lx
          and "tarball: ${{ steps.ver.outputs.tarball }}" in lx and "appimage: ${{ steps.ver.outputs.appimage }}" in lx,
          "release.yml: linux uploads the tarball and the AppImage only", paths)
    check("LINUX_ARTIFACT: ${{ needs.linux.outputs.artifact }}" in pub and "LINUX_TAR: ${{ needs.linux.outputs.tarball }}" in pub
          and "LINUX_APPIMAGE: ${{ needs.linux.outputs.appimage }}" in pub
          and 'gh run download "$GITHUB_RUN_ID" --name "$LINUX_ARTIFACT"' in pub,
          "release.yml: publish downloads the Linux tarball and AppImage from this run")


def comps_all():
    with open(os.path.join(ROOT, "tools", "release", "toolchain.json"), encoding="utf-8") as f:
        return {c["name"]: c for c in json.load(f)["components"]}


def js_launcher_text():
    return jobs(read(os.path.join(WF, "release.yml"))).get("launcher", "")


def test_release():
    t = read(os.path.join(WF, "release.yml"))
    c = code(t)
    head = "\n".join(t.splitlines()[:3])
    check("adapted from Project Helghast" in head and "Killzone 3" in head and "MIT" in head,
          "release.yml: header credits the Killzone 3 port's workflow (MIT)")
    on = t[t.index("\non:"):t.index("\npermissions:")]
    tags = re.findall(r'^      - "([^"]+)"', on, re.M)
    with open(os.path.join(ROOT, "data", "titles", "catalog.json"), encoding="utf-8") as f:
        cat = json.load(f)
    ids = [g["id"] for e in cat["games"] for g in [e] + list(e.get("children", [])) if not g.get("children")]
    check(tags == [f"{i}-v[0-9]+.[0-9]+.[0-9]+" for i in ["launcher"] + ids] and "workflow_dispatch:" in on
          and "branches" not in on and "pull_request" not in on,
          "release.yml: runs on launcher-vX.Y.Z, <catalogue game id>-vX.Y.Z (every id, in catalogue order) or a dispatch only",
          (tags, ids))
    check(re.search(r"^permissions:\n  contents: read", t, re.M) is not None, "release.yml: read-only by default")
    check(re.search(r"^concurrency:\n  group: release-\$\{\{ github\.ref \}\}\n  cancel-in-progress: false", t, re.M)
          is not None, "release.yml: one run per ref, never cancelled half-way")
    js = jobs(t)
    check(set(js) == {"launcher", "linux", "installer", "attest", "publish", "game-notes", "game-publish"},
          "release.yml: launcher, linux, installer, attest, publish, game-notes and game-publish jobs", list(js))
    for job, body in js.items():
        check(re.search(r"^    permissions:", body, re.M) is not None, f"release.yml: job {job} sets its own permissions")
    writers = [j for j, b in js.items() if ("contents", "write") in job_perms(b)]
    check(sorted(writers) == ["game-publish", "publish"], "release.yml: only the two publish jobs can write contents",
          writers)
    lj, pub = js.get("launcher", ""), js.get("publish", "")
    check(job_perms(lj) == [("contents", "read")], "release.yml: the build job is read-only", job_perms(lj))
    test_attest(js)
    test_tag_on_main(js)
    check("if: github.event_name == 'push' && github.ref_type == 'tag' && startsWith(github.ref_name, 'launcher-v')" in pub
          and "actions/checkout" not in pub and "needs: [launcher, installer, linux, attest]" in pub,
          "release.yml: publish runs on launcher tag pushes only, after the build, with no checkout")
    check("if: github.event_name == 'workflow_dispatch' || startsWith(github.ref_name, 'launcher-v')" in lj,
          "release.yml: the launcher builds on a launcher tag or the dry run only (a game tag builds nothing)")
    test_game_jobs(js.get("game-notes", ""), js.get("game-publish", ""))
    test_installer_job(js.get("installer", ""), pub)
    test_linux_job(js.get("linux", ""), pub)
    check("runs-on: windows-latest" in lj and "git config --global core.autocrlf false" in lj
          and lj.index("core.autocrlf") < lj.index("actions/checkout"), "release.yml: Windows runner, LF kept before checkout")
    # version: tag == names.VERSION in both jobs
    check('if [ "$v" != "$want" ]' in lj and "names.VERSION" in lj, "release.yml: build job checks tag == names.VERSION")
    check('[ "$GITHUB_REF_NAME" = "launcher-v$VERSION" ]' in pub, "release.yml: publish checks tag == launcher-v + VERSION")
    check('release_notes.py --tag "launcher-v$VERSION"' in lj, "release.yml: launcher notes from release_notes.py --tag launcher-vX.Y.Z")
    # notes early and in the artifact
    check("release_notes.py" in lj and lj.index("release_notes.py") < lj.index("fetch_toolchain.py"),
          "release.yml: the notes are written before the toolchain and the build")
    check("--out build/release-out/release-body.md" in lj, "release.yml: notes file is release-body.md")
    paths = upload_paths(lj)
    check(paths != [], "release.yml: the build uploads an artifact with a path list", paths)
    need = {"release-body.md": "release-body.md", '"$ZIP"': "${{ steps.ver.outputs.zip }}",
            '"$BUILD_ZIP"': "${{ steps.ver.outputs.build_zip }}",
            '"$SYMBOLS_ZIP"': "${{ steps.ver.outputs.symbols_zip }}"}
    for used, path in need.items():
        check(used in pub and any(p.endswith(path) for p in paths),
              f"release.yml: publish uses {used}, and the artifact carries it", paths)
    check("--name \"$ARTIFACT\"" in pub and "artifact: ${{ steps.ver.outputs.artifact }}" in lj
          and "name: ${{ steps.ver.outputs.artifact }}" in lj, "release.yml: publish downloads the artifact the build named")
    check("ZIP: ${{ needs.launcher.outputs.zip }}" in pub and "zip: ${{ steps.ver.outputs.zip }}" in lj
          and "BUILD_ZIP: ${{ needs.launcher.outputs.build_zip }}" in pub and "build_zip: ${{ steps.ver.outputs.build_zip }}" in lj
          and "SYMBOLS_ZIP: ${{ needs.launcher.outputs.symbols_zip }}" in pub
          and "symbols_zip: ${{ steps.ver.outputs.symbols_zip }}" in lj
          and "names.symbols_zip_name(sys.argv[1])" in lj,
          "release.yml: all three zip names (names.py) travel as job outputs")
    # the release command
    cmd = re.search(r"gh release create ((?:[^\n]*\\\n)*[^\n]*)", c)
    rc = cmd.group(1) if cmd else ""
    check(cmd is not None and re.match(r'"\$GITHUB_REF_NAME" --draft --latest --verify-tag --title "Launcher v\$VERSION" '
                                       r"--notes-file release-body\.md", rc) is not None,
          "release.yml: gh release create TAG --draft --latest --verify-tag --title 'Launcher vX.Y.Z' --notes-file release-body.md", rc)
    check("--prerelease" not in pub and "$pre" not in pub,
          "release.yml: the launcher release is a full release at every version, never a pre-release")
    check(re.search(r'"\$SETUP_EXE" "\$ZIP" "\$BUILD_ZIP" "\$SYMBOLS_ZIP" "\$LINUX_TAR" "\$LINUX_APPIMAGE" SHA256SUMS\s*$', rc)
          is not None, "release.yml: assets are the setup exe, the launcher, build and symbols zips, the Linux tarball, "
          "the AppImage and SHA256SUMS", rc)
    check(not re.search(r"(?<!pin)\.sha256\b", code(t)), "release.yml: no per-file .sha256 is made, uploaded or published (0.3.1)")
    check(not re.search(r"--clobber|gh release (upload|edit|delete)|git (tag|push)|git push", c),
          "release.yml: no clobber, upload, edit or delete; no tag or push")
    check("gh release view" in pub and pub.index("gh release view") < pub.rindex("gh release create"),
          "release.yml: an existing release is refused before anything is created")
    check('sha256sum "$SETUP_EXE" "$ZIP" "$BUILD_ZIP" "$SYMBOLS_ZIP" "$LINUX_TAR" "$LINUX_APPIMAGE" > SHA256SUMS' in pub
          and "sha256sum -c SHA256SUMS" in pub and pub.index("sha256sum -c SHA256SUMS") < pub.rindex("gh release create"),
          "release.yml: SHA256SUMS lists the setup exe, the three zips, the Linux tarball and the AppImage and is verified "
          "before the release")
    check("> SHA256SUMS" in pub, "release.yml: SHA256SUMS written beside the assets")
    check('"$RUNNER_TEMP/release-assets"' in pub and "GH_REPO: ${{ github.repository }}" in pub,
          "release.yml: assets downloaded outside any checkout, gh told the repository")
    check("sha256sum ./*.zip" in lj, "release.yml: the build prints each zip's SHA-256")
    # toolchain and inputs
    check("fetch_toolchain.py --check --strict" in lj, "release.yml: the toolchain manifest is checked --strict")
    check("bump_version.py --agree" in lj, "release.yml: shared version checker covers the catalog mirror")
    check("git submodule update --init --depth 1 third_party/imgui third_party/ps3recomp" in lj
          and "submodules:" not in code(lj) and "python3 tools/ps3recomp_patched.py" in lj,
          "release.yml: the imgui and ps3recomp submodules only; the patched ps3recomp is the build kit's toolkit")
    kit = "pack_zip.py --make-kit-manifest build/kit/kit.json"
    check(kit in lj and "LAUNCHER_KIT_MANIFEST: build/kit/kit.json" in lj
          and lj.index("ps3recomp_patched.py") < lj.index(kit) < lj.index("build_launcher.sh")
          and "--kit-manifest build/kit/kit.json --toolkit work/ps3recomp-patched" in lj,
          "release.yml: kit.json is made before the launcher, which is built with it, and the full zip is packed with it")
    check(not re.search(r"EBOOT|\.elf\b|\.self\b|\.psarc|library/", c), "release.yml: no game file named")
    # version mirrors: the version goes into the regular expressions with its dots escaped
    greps = re.findall(r'grep -qE? "((?:[^"\\]|\\.)*)"', lj)
    check(len(greps) == 3 and all("$ve" in g and not re.search(r"\$v(?![e\w])", g) for g in greps)
          and "ve=$(printf '%s' \"$v\" | sed 's/[.]/\\\\./g')" in lj,
          "release.yml: version greps use $ve (dots escaped), never a bare $v", greps)
    test_version_step(lj)
    # imports of the built exe: after the build, before the zip
    pe = "python3 tools/release/pe_imports.py --allow SDL3.dll build/launcher-release/launcher.exe"
    check(pe in lj and lj.index("build_launcher.sh") < lj.index(pe) < lj.index("pack_zip.py --exe"),
          "release.yml: the built exe's imports are checked (system DLLs + SDL3.dll) before it is zipped")
    check(re.search(r"fetch_toolchain\.py --only llvm-mingw,sdl3,sdl3-source,cmake,ninja,python,[a-z0-9,.-]+\n", lj) is not None,
          "release.yml: fetches the Windows-host toolchain only (plus SDL3's source for its part licences)")
    st = "stage_sdl3.py --dll"
    check(st in lj and "--source work/release/toolchain-cache/trees/sdl3-source" in lj[lj.index(st):lj.index("pack_zip.py --exe")],
          "release.yml: SDL3.dll is staged with the HIDAPI and yuv2rgb licence texts (stage_sdl3.py --source) before the zips")
    check(re.search(r"#[^\n]*14 days[^\n]*\n(?:\s*#[^\n]*\n)*\s*retention-days: 14", lj) is not None,
          "release.yml: the 14-day artifact retention is explained")
    check('LAUNCHER_SYMBOLS: "1"' in lj and "--symbols build/launcher-release/launcher.exe.debug" in lj
          and lj.index("pe_imports.py") < lj.index("pack_zip.py --exe"),
          "release.yml: the launcher is built with its debug file split off and the symbols zip is packed from it")
    check("--python work/release/toolchain-cache/trees/python" in lj and "Python Software Foundation" in t[:t.index("\nname:")],
          "release.yml: the zip bundles the pinned Python embeddable package, credited to the PSF in the header")
    test_windows_tests(lj, jobs(read(os.path.join(WF, "ci.yml"))).get("release-tools-windows", ""))


def test_game_jobs(gn, gp):
    """Game tags: notes only, a read-only notes job and a write job with no checkout; never latest; no asset."""
    cond = "if: github.event_name == 'push' && github.ref_type == 'tag' && !startsWith(github.ref_name, 'launcher-v')"
    check(cond in gn and cond in gp and "needs: game-notes" in gp, "release.yml: game jobs run on game tag pushes only")
    check("contents: read" in gn and "contents: write" not in gn and "actions/checkout" not in gp,
          "release.yml: game-notes is read-only; game-publish checks out no code")
    check('if [ "$v" != "$want" ]' in gn and "names.VERSION" in gn,
          "release.yml: a game tag's version must equal names.VERSION (the release whose kit builds it)")
    check('release_notes.py --tag "$GITHUB_REF_NAME"' in gn and "--title-out build/release-out/release-title.txt" in gn,
          "release.yml: game notes and title from release_notes.py --tag")
    paths = upload_paths(gn)
    check(paths == ["build/release-out/release-body.md", "build/release-out/release-title.txt"]
          and "--name game-release-notes" in gp and "name: game-release-notes" in gn,
          "release.yml: the game notes travel in their own artifact", paths)
    c = code(gp)
    cmd = re.search(r"gh release create ((?:[^\n]*\\\n)*[^\n]*)", c)
    rc = re.sub(r"\\\n\s*", "", cmd.group(1)) if cmd else ""
    check(rc.strip() == '"$GITHUB_REF_NAME" --draft --prerelease --latest=false --verify-tag --title "$title" '
                        '--notes-file release-body.md',
          "release.yml: a game release is a draft pre-release, never latest, notes only, no asset", rc)
    check("gh release view" in gp and gp.index("gh release view") < gp.rindex("gh release create")
          and not re.search(r"--clobber|gh release (upload|edit|delete)|git (tag|push)", c),
          "release.yml: game-publish refuses an existing release; no clobber, upload, edit, delete, tag or push")


def test_version_step(lj):
    """Run the build job's version step (bash) in a temp tree: the right mirrors pass; a mirror whose version only
    matches with unescaped dots (0x2y0 for 0.2.0) and a wrong tag fail."""
    bash = shutil.which("bash")
    m = re.search(r"id: ver\n\s+run: \|\n((?:          .*\n|\n)+)", lj)
    if not bash or not m:
        check(m is not None, "release.yml: version step found")
        print("skip version step run (no bash)")
        return
    script = textwrap.dedent(m.group(1))
    names_py = os.path.join(os.path.dirname(os.path.abspath(__file__)), "names.py")

    def run(cmake_ver, tag, catalog_ver=lambda v: v):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "tools", "release"))
            os.makedirs(os.path.join(d, "launcher"))
            os.makedirs(os.path.join(d, "port", "rc"))
            os.makedirs(os.path.join(d, "data", "titles"))
            shutil.copy(names_py, os.path.join(d, "tools", "release", "names.py"))
            shutil.copy(os.path.join(os.path.dirname(names_py), "bump_version.py"),
                        os.path.join(d, "tools", "release", "bump_version.py"))
            sys.path.insert(0, os.path.dirname(names_py))
            import names
            v = names.VERSION
            with open(os.path.join(d, "data", "titles", "catalog.json"), "w") as f:
                json.dump({"port_version": catalog_ver(v)}, f)
            with open(os.path.join(d, "launcher", "CMakeLists.txt"), "w") as f:
                f.write(f"project(qwark_launcher VERSION {cmake_ver(v)} LANGUAGES CXX)\n")
            with open(os.path.join(d, "port", "rc", "CMakeLists.txt"), "w") as f:
                f.write(f"project(x\n    VERSION {v}\n)\n")
            with open(os.path.join(d, "CITATION.cff"), "w") as f:
                f.write(f"version: {v}\n")
            env = dict(os.environ, GITHUB_OUTPUT=os.path.join(d, "out.txt"), GITHUB_EVENT_NAME="push",
                       GITHUB_REF_TYPE="tag", GITHUB_REF_NAME=tag(v))
            # the script goes in a file, as the runner does: run as a -c argument, the Windows runner's check failed
            # (0x2x0 matched); ASSUMPTION: the MSYS runtime re-parses the argument and turns the sed replacement's \\ into \
            sp = os.path.join(d, "step.sh")
            with open(sp, "w", newline="\n") as f:
                f.write(script)
            r = subprocess.run([bash, "-e", "step.sh"], cwd=d, env=env, capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout + r.stderr

    rc, out = run(lambda v: v, lambda v: "launcher-v" + v)
    check(rc == 0, "release.yml version step: matching tag and mirrors pass", out)
    rc, out = run(lambda v: v.replace(".", "x"), lambda v: "launcher-v" + v)
    check(rc != 0 and "launcher/CMakeLists.txt" in out, "release.yml version step: 0x2x0 is not 0.2.0 (dots escaped)", out)
    rc, out = run(lambda v: v, lambda v: "launcher-v9" + v)
    check(rc != 0, "release.yml version step: a tag that is not names.VERSION fails", out)
    rc, out = run(lambda v: v, lambda v: "v" + v)
    check(rc != 0 and "launcher-v" in out, "release.yml version step: a bare vX.Y.Z tag fails", out)
    rc, out = run(lambda v: v, lambda v: "tods-v" + v)
    check(rc != 0, "release.yml version step: a game tag does not build the launcher", out)
    rc, out = run(lambda v: v, lambda v: "launcher-v" + v, lambda v: "0.0.0")
    check(rc != 0 and "catalog.json" in out, "release.yml version step: stale catalog mirror refused", out)


def check_step(m, what):
    check(m is not None, what)
    return m is not None


def test_ci():
    t = read(os.path.join(WF, "ci.yml"))
    check("tools/release/test_*.py" in t, "ci.yml: runs every release-tool host test")
    check("fetch_toolchain.py --check --strict" in t, "ci.yml: checks the toolchain manifest --strict")
    nw = jobs(t).get("windows-native-setup", "")
    check("runs-on: windows-latest" in nw and "core.autocrlf true" in nw
          and "git submodule update --init --depth 1 third_party/ps3recomp" in nw
          and "python tools/ps3recomp_patched.py" in nw
          and "python tools/release/test_ps3recomp_patched.py" in nw
          and "ParseFile" in nw,
          "ci.yml: native Windows setup prepares the real toolkit and checks its PowerShell entry point")
    # release-tools (audit 2026-11-25 M8): the loop took "SKIP" + exit 0 as a pass, so the launcher navigation test
    # never tested anything in CI. Now run-host-tests.sh in strict mode; the navigation test runs where a launcher is.
    rt = jobs(t).get("release-tools", "")
    check("RC_HOST_TESTS_STRICT=1 nix develop .#ci --command bash tools/run-host-tests.sh" in rt
          and "for t in tools/release/test_*.py; do" in rt and "ls tools/release" not in rt
          and "git submodule update --init --depth 1 third_party/imgui" in rt,
          "ci.yml: release-tools runs every release test through run-host-tests.sh in strict mode (SKIP fails)")
    # (a glob loop, not `ls | grep`: shellcheck SC2010, 2026-12-14)
    excl = re.findall(r'\[ "\$t" = (tools/release/test_\w+\.py) \] \|\| echo "\$t"', rt)
    check(excl == ["tools/release/test_launcher_navigation.py"],
          "ci.yml: release-tools leaves out only the launcher navigation test", excl)
    allow = re.findall(r"#:allow-skip (\S+) (.+?)\"", rt)
    check([a for a, _ in allow] == ["tools/release/test_pe_imports.py"] and all(len(r) > 20 for _, r in allow),
          "ci.yml: release-tools allow-lists only test_pe_imports.py's partial SKIP, with a reason", allow)
    ll = jobs(t).get("launcher-linux", "")
    order = ["git submodule update --init --depth 1 third_party/imgui", "tools/release/linux-build-packages.txt",
             "fetch_toolchain.py --only sdl3-source,cmake-linux,ninja-linux",
             "tools/release/build_launcher_linux.sh build/launcher-linux",
             "test_launcher_navigation.py --launcher build/launcher-linux/qwarks-awakening"]
    check("runs-on: ubuntu-22.04" in ll and all(o in ll for o in order)
          and [ll.index(o) for o in order] == sorted(ll.index(o) for o in order),
          "ci.yml: launcher-linux builds the native launcher and runs the navigation test with --launcher", order)
    # behaviour: the release-tools step, run on a fixture tree, fails on a test that only prints SKIP
    m = re.search(r"- name: Host tests of the release tools[^\n]*\n(?:\s+#[^\n]*\n)*\s+run: \|\n((?:\s{10}[^\n]*\n)+)", rt)
    if check_step(m, "ci.yml: the release-tools step script is found"):
        script = textwrap.dedent(m.group(1)).replace("nix develop .#ci --command ", "")
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, "tools", "release"))
            shutil.copy(os.path.join(ROOT, "tools", "run-host-tests.sh"), os.path.join(d, "tools"))
            fx = {"test_good.py": 'print("test_good: PASS")', "test_pe_imports.py": 'print("ok   self-test")\n'
                  'print("SKIP launcher.exe: not built")\nprint("test_pe_imports: PASS")',
                  "test_launcher_navigation.py": 'print("SKIP: pass --launcher")'}

            def run_step(extra):
                for n, body in {**fx, **extra}.items():
                    with open(os.path.join(d, "tools", "release", n), "w") as f:
                        f.write(body + "\n")
                # shutil.which, as test_version_step does: on a Windows runner a bare "bash" makes CreateProcess take
                # C:\Windows\System32\bash.exe (the WSL launcher, no distribution) before Git's bash on PATH.
                r = subprocess.run([shutil.which("bash") or "bash", "-eo", "pipefail", "-c", script], cwd=d,
                                   capture_output=True, text=True,
                                   env=dict(os.environ, RUNNER_TEMP=d))
                return r.returncode, r.stdout + r.stderr
            rc, out = run_step({})
            check(rc == 0, "ci.yml release-tools step: passes a fixture tree (allowed partial SKIP, nav test left out)", out)
            rc, out = run_step({"test_skips.py": 'print("SKIP test_skips (no input)")'})
            check(rc != 0 and "test_skips.py" in out, "ci.yml release-tools step: a test that only SKIPs fails it", out)
            os.remove(os.path.join(d, "tools", "release", "test_skips.py"))
            rc, out = run_step({"test_silent.py": "pass"})
            check(rc != 0, "ci.yml release-tools step: a test that exits 0 with no pass line fails it", out)
    lb = jobs(t).get("launcher-build", "")
    check("fetch_toolchain.py --only llvm-mingw-linux,sdl3" in lb and "tools/release/build_launcher.sh" in lb
          and "pe_imports.py --allow SDL3.dll build/launcher-release/launcher.exe" in lb
          and "git submodule update --init --depth 1 third_party/imgui" in lb and "submodules:" not in lb,
          "ci.yml: launcher-build cross-compiles the launcher with the pinned toolchain and checks its imports")


def test_dependabot():
    t = read(os.path.join(GH, "dependabot.yml"))
    check("version: 2" in t and "package-ecosystem: github-actions" in t, "dependabot.yml: github-actions updates")
    check("interval: weekly" in t and "groups:" in t, "dependabot.yml: weekly, grouped")


def test_release_notify(t):
    """release-notify.yml (shared release-notify rules, 2026-11-17): one Discord message per published release."""
    check(re.search(r"^on:\n  release:\n    types: \[published\]\n", t, re.M) is not None,
          "release-notify.yml: triggered by release published only")
    check(re.search(r"^permissions: \{\}$", t, re.M) is not None, "release-notify.yml: no token permissions")
    check("uses:" not in t, "release-notify.yml: no third-party action (curl and jq only)")
    check(set(re.findall(r"secrets\.(\w+)", t)) == {"DISCORD_RELEASE_WEBHOOK"}, "release-notify.yml: only DISCORD_RELEASE_WEBHOOK")
    check('if [ -z "$WEBHOOK" ]' in t, "release-notify.yml: a missing secret (forks) exits 0")
    check("allowed_mentions: {parse: [], roles: [$role]}" in t, "release-notify.yml: the message pings the project role only")
    check('content: ("<@&" + $role + ">")' in t, "release-notify.yml: the post pings the project role")
    check(re.search(r'ROLE: "\d{17,20}"', t) is not None, "release-notify.yml: ROLE is one numeric role ID")
    check("@everyone" not in t and "@here" not in t, "release-notify.yml: never @everyone or @here")
    check(r'thread_name: (("Qwark\u0027s Awakening " + $tag) | .[0:100])' in t, "release-notify.yml: the forum webhook gets a thread name (400 without one)")
    run = t.split("run: |", 1)[-1]
    check("${{" not in run, "release-notify.yml: event text reaches the script through env only")
    check(not re.search(r"release\.name", t), "release-notify.yml: the release title is not posted")
    check("BODY: ${{ github.event.release.body }}" in t and "--arg body \"$BODY\"" in t and ".[0:1800]" in t,
          "release-notify.yml: the notes come in through env and jq --arg, cut to 1,800 characters")


def main():
    files = sorted(glob.glob(os.path.join(WF, "*.yml")))
    have = {os.path.basename(p) for p in files}
    check({"ci.yml", "release.yml"} <= have, "workflows present: ci.yml, release.yml", sorted(have))
    test_common(files)
    rn = [p for p in files if os.path.basename(p) == "release-notify.yml"]
    check(len(rn) == 1, "release-notify.yml present")
    if rn:
        test_release_notify(read(rn[0]))
    test_release()
    test_ci()
    test_dependabot()
    print("test_workflows:", "FAIL" if FAILS else "PASS")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
