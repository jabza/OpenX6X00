#!/usr/bin/env python3
"""This fork's builds of OpenX6X00 for the Xiegu X6200: an official release (or the official main up to the commit in
settings.json, while no release has it), the branches in changes.txt on top, and the radio's updater pointed at this
repository. The workflow .github/workflows/build.yml runs it.

  plan      what to build: the official source, the changes, the next version; whether a build is needed
  prepare   the source tree of a plan, in a folder
  sign      the update bundle signed (the one step that has the key: it runs none of the source's code)
  verify    the signed bundle checked with the radio's own updater code, and against the plan
  publish   the source as the release's tag, and the release

SPDX-License-Identifier: LGPL-2.1-or-later
"""
import argparse
import hashlib
import importlib.machinery
import importlib.util
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MODEL = "x6200"
PUB = os.path.join(HERE, "update.pub")
PUB_IN_TREE = "rootfs/usr/share/x6100/update.pub"
UPDATER = "rootfs/usr/sbin/x6100-update"


def run(*cmd, cwd=None, check=True, data=None):
    r = subprocess.run(cmd, cwd=cwd, input=data, capture_output=True)
    if check and r.returncode:
        sys.exit(f"failed: {' '.join(cmd)}\n{r.stdout.decode(errors='replace')}{r.stderr.decode(errors='replace')}")
    return r


def out(*cmd, cwd=None):
    return run(*cmd, cwd=cwd).stdout.decode().strip()


def api(path, missing=None):
    """GitHub's answer; missing when there is no such thing (404)"""
    r = run("gh", "api", path, check=False)
    if r.returncode:
        if b"HTTP 404" in r.stderr and missing is not None:
            return missing
        sys.exit(f"GitHub, {path}: {r.stderr.decode(errors='replace').strip()}")
    return json.loads(r.stdout)


def settings():
    with open(os.path.join(HERE, "settings.json")) as f:
        return json.load(f)


def branches():
    with open(os.path.join(HERE, "changes.txt")) as f:
        lines = [x.split("#")[0].strip() for x in f]
    return [x for x in lines if x]


def fetch_all(repo, upstream, folder):
    """The official main and tags, and this fork's branches (as refs/fork/*), in a clone in folder"""
    if not os.path.isdir(os.path.join(folder, ".git")):
        run("git", "clone", "-q", "--no-checkout", f"https://github.com/{upstream}.git", folder)
    for b in branches():
        run("git", "fetch", "-q", f"https://github.com/{repo}.git", f"+refs/heads/{b}:refs/fork/{b}", cwd=folder)


def own_commits(folder, branch):
    """The branch's own commits, oldest first. Since the newest commit of main's own line (first parents) the branch
    has: so they are found too once the branch is merged into main but in no release yet, and main merged into the
    branch brings nothing of main's"""
    has = set(out("git", "rev-list", f"refs/fork/{branch}", cwd=folder).split())
    base = next((c for c in out("git", "rev-list", "--first-parent", "origin/main", cwd=folder).split() if c in has), None)
    if not base:
        sys.exit(f"{branch}: has nothing in common with the official main")
    return out("git", "rev-list", "--reverse", "--topo-order", "--no-merges", f"{base}..refs/fork/{branch}", cwd=folder).split()


def contains(folder, ref, commit):
    return run("git", "merge-base", "--is-ancestor", commit, ref, cwd=folder, check=False).returncode == 0


def official_has(folder, ref, commit):
    """A fix of the official project's brought over (git cherry-pick -x) that ref has: not to be applied again, it may
    no longer be word for word the same there"""
    note = re.findall(r"^\(cherry picked from commit ([0-9a-f]{40})\)$", out("git", "log", "-1", "--format=%B", commit, cwd=folder), re.M)
    return any(contains(folder, ref, c) for c in note)


def official_base(folder, tag, commit):
    """What to build on: the release, or the commit of the official main settings.json names, tested with this fork's
    changes, until a release has it"""
    release = out("git", "rev-parse", f"{tag}^{{commit}}", cwd=folder)
    if not commit:
        return release
    if not re.fullmatch(r"[0-9a-f]{40}", commit) or not contains(folder, "origin/main", commit):
        sys.exit(f"settings.json: {commit} is no commit of the official main")
    return release if contains(folder, release, commit) else commit


def source_name(plan):
    """The official source in words: v0.3.17, or v0.3.17 and the main after it"""
    return plan["official"] + (f" and the official main after it, up to {plan['main'][:8]}" if plan["main"] else "")


def make_plan(repo, folder):
    conf = settings()
    up = conf["upstream"]
    tag = api(f"repos/{up}/releases/latest")["tag_name"]
    # Three numbers: the fourth is this fork's
    if not re.fullmatch(r"v\d+\.\d+\.\d+", tag):
        sys.exit(f"the official release {tag}: not a version this fork can number")
    fetch_all(repo, up, folder)
    base = official_base(folder, tag, conf.get("commit"))
    main = base if base == conf.get("commit") else ""
    changes, taken = [], set()
    for b in branches():
        own = own_commits(folder, b)
        # A branch may stand on the one before it in changes.txt: that one's commits come once
        todo = [c for c in own if c not in taken and not contains(folder, base, c) and not official_has(folder, base, c)]
        taken.update(todo)
        changes.append({"branch": b, "commits": todo,
                        "titles": [out("git", "log", "-1", "--format=%s", c, cwd=folder) for c in todo]})
    pub = ""
    if os.path.exists(PUB):
        with open(PUB, "rb") as f:
            pub = hashlib.sha256(f.read()).hexdigest()
    else:
        print("::warning::no update.pub yet: only a test build is possible (make-update-key.sh)", file=sys.stderr)
    recipe = hashlib.sha256(json.dumps([base, [c["commits"] for c in changes], pub, conf["rebuild"]]).encode()).hexdigest()
    last = api(f"repos/{repo}/releases/latest", missing={})
    done = re.search(r"recipe: ([0-9a-f]{64})", last.get("body") or "")
    refs = api(f"repos/{repo}/git/matching-refs/tags/{tag}.?per_page=100")
    if len(refs) >= 100:
        sys.exit(f"{len(refs)} builds on {tag}: more than one page of tags, the next number would be wrong")
    used = [int(m.group(1)) for r in refs if (m := re.fullmatch(rf"refs/tags/{re.escape(tag)}\.(\d+)", r["ref"]))]
    return {"repo": repo, "upstream": up, "official": tag, "base": base, "main": main, "changes": changes, "recipe": recipe,
            "version": f"{tag[1:]}.{max(used, default=0) + 1}", "needed": bool(pub) and (not done or done.group(1) != recipe)}


def replace_once(path, old, new):
    with open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    if s.count(old) != 1:
        sys.exit(f"{path}: expected once, found {s.count(old)} times: {old}")
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(s.replace(old, new))


def prepare(plan, folder):
    """The plan's source in folder; returns its tree"""
    repo, up, official = plan["repo"], plan["upstream"], plan["official"]
    fetch_all(repo, up, folder)
    git = lambda *a, **k: run("git", "-c", "user.name=fork build", "-c", "user.email=fork-build@localhost", *a, cwd=folder, **k)
    git("checkout", "-q", "--force", "--detach", plan["base"])
    for ch in plan["changes"]:
        for c in ch["commits"]:
            # A branch pushed anew since the plan (an amended commit) no longer leads to the planned one: GitHub
            # still gives it by its name, so the jobs after the build get the very source that was built
            if git("cat-file", "-e", f"{c}^{{commit}}", check=False).returncode:
                git("fetch", "-q", f"https://github.com/{repo}.git", c, check=False)
                if git("cat-file", "-e", f"{c}^{{commit}}", check=False).returncode:
                    sys.exit(f"::error::{ch['branch']} was pushed anew while this build ran and the commit it was "
                             f"planned with ({c[:8]}) is gone. Nothing was released: start the build again")
            if git("cherry-pick", c, check=False).returncode == 0:
                continue
            if not git("status", "--porcelain", "--untracked-files=no").stdout.strip():
                git("cherry-pick", "--skip")        # the release has the same change already
                continue
            files = out("git", "diff", "--name-only", "--diff-filter=U", cwd=folder)
            sys.exit(f"::error::{ch['branch']} does not fit on the official {source_name(plan)} any more, in: "
                     f"{' '.join(files.split())}. Nothing was released; the last release stays. Rebase the branch onto "
                     f"the official main (merging main into it does not help: merge commits are left out), or take "
                     f"it out of changes.txt")
    at = lambda p: os.path.join(folder, p)
    replace_once(at(UPDATER), f'"X6100_UPDATE_REPO", "{up}"', f'"X6100_UPDATE_REPO", "{repo}"')
    replace_once(at("webserver/src/x6100_webserver/views/update.html"), f"https://github.com/{up}/releases/latest",
                 f"https://github.com/{repo}/releases/latest")
    replace_once(at("src/settings_window.cpp"), f'"Source", "github.com/{up}"', f'"Source", "github.com/{repo}"')
    replace_once(at("src/main.h"), f'"OpenX6X00 - {official}"', f'"OpenX6X00 - v{plan["version"]}"')
    if os.path.exists(PUB):         # not there: a test build, which is never signed or released
        with open(PUB, "rb") as f, open(at(PUB_IN_TREE), "wb") as g:
            g.write(f.read())
    git("commit", "-q", "-a", "-m", f"Fork build v{plan['version']}: version, update source and update key")
    return out("git", "rev-parse", "HEAD^{tree}", cwd=folder)


def tree_ref(folder):
    """The buildroot tree the official release's own workflow builds the X6200's image from"""
    with open(os.path.join(folder, ".github/workflows/main.yml")) as f:
        m = re.search(r"- model: x6200\s+tree: (\S+)\s+tree_ref: ([0-9a-f]{40})\s", f.read())
    if not m:
        sys.exit("main.yml: no pinned buildroot tree for the x6200")
    return m.group(1), m.group(2)


def updater_accepts(folder, bundle, pub):
    """The radio's own check (x6100-update of the source built), as an X6200 with this public key: None, or why not"""
    loader = importlib.machinery.SourceFileLoader("x6100_update", os.path.join(folder, UPDATER))
    mod = importlib.util.module_from_spec(importlib.util.spec_from_loader("x6100_update", loader))
    sys.dont_write_bytecode = True
    loader.exec_module(mod)
    with tempfile.TemporaryDirectory() as work, tarfile.open(bundle) as tar:
        mod.WORK, mod.ALLOW_UNSIGNED, mod.PUB = work, os.path.join(work, "allow-unsigned"), pub
        mod.radio_model = lambda: MODEL
        try:
            return None if mod.read_manifest(tar)["version"] else "no version"
        except mod.Fail as e:
            return str(e)


def manifest_of(tar, plan):
    """The bundle's manifest, its bytes and what it says; it must be this plan's"""
    raw = tar.extractfile("manifest.json").read()
    m = json.loads(raw)
    if (m.get("product"), m.get("model"), m.get("version")) != ("OpenX6X00", MODEL, plan["version"]):
        sys.exit(f"the bundle is {m.get('product')} {m.get('model')} {m.get('version')}, not {MODEL} {plan['version']}")
    return raw, m


def sign(plan, bundle, key, dest):
    """Only this fork's own code runs here, on the bundle as data: this is where the key is"""
    with tarfile.open(bundle) as src:
        names = src.getnames()
        if "manifest.sig" in names:
            sys.exit(f"{bundle}: signed already")
        manifest, _ = manifest_of(src, plan)
        with open(PUB, "rb") as f:
            if src.extractfile("files/usr/share/x6100/update.pub").read() != f.read():
                sys.exit("the bundle does not carry this fork's public key")
        sig = run("openssl", "dgst", "-sha256", "-sign", key, data=manifest).stdout
        with tarfile.open(dest, "w:gz") as dst:
            for m in src.getmembers():
                dst.addfile(m, src.extractfile(m) if m.isfile() else None)
                if m.name == "manifest.json":
                    ti = tarfile.TarInfo("manifest.sig")
                    ti.size, ti.mode, ti.mtime = len(sig), 0o644, m.mtime
                    dst.addfile(ti, io.BytesIO(sig))
    print(f"{dest}: signed")


def verify(plan, folder, signed, unsigned, official_pub):
    """The signed bundle is this plan's, whole, looks for its updates here, and the radio's updater takes it and no
    other. The updater's code is the official project's: this runs where there is no key and no write access"""
    with tarfile.open(signed) as tar:
        _, m = manifest_of(tar, plan)
        for e in m["files"]:
            if hashlib.sha256(tar.extractfile("files" + e["path"]).read()).hexdigest() != e["sha256"]:
                sys.exit(f"{e['path']} does not match its checksum")
        with open(PUB, "rb") as f:
            if tar.extractfile("files/usr/share/x6100/update.pub").read() != f.read():
                sys.exit("the bundle does not carry this fork's public key")
        if f'"X6100_UPDATE_REPO", "{plan["repo"]}"' not in tar.extractfile("files/usr/sbin/x6100-update").read().decode():
            sys.exit("the bundle's updater does not look for updates in this repository")
    why = updater_accepts(folder, signed, PUB)
    if why:
        sys.exit(f"the radio would refuse {signed}: {why}")
    if not updater_accepts(folder, unsigned, PUB):
        sys.exit("the updater takes an unsigned bundle: the check above means nothing")
    if not updater_accepts(folder, signed, official_pub):
        sys.exit("the updater takes another key's signature: the check above means nothing")
    print(f"{signed}: {len(m['files'])} files as the manifest says; the radio's updater takes it, and no other")


def notes(plan):
    up, official = plan["upstream"], plan["official"]
    lines = [f"Unofficial build for the Xiegu X6200: OpenX6X00 {source_name(plan)}, with this fork's changes. "
             f"Not made or checked by the OpenX6X00 project; please don't report problems with it there.", "",
             f"Official release: https://github.com/{up}/releases/tag/{official}", ""]
    if plan["main"]:
        lines += ["Not in an official release yet, so less tried than one: what the official project has added since: "
                  f"https://github.com/{up}/compare/{official}...{plan['main']}", ""]
    lines += ["Added:"]
    # What only the tests or the build for the PC have is no news for the radio
    added = [f"- {t}" for c in plan["changes"] for t in c["titles"] if not t.startswith(("Tests: ", "PC build: "))]
    lines += added or ["- nothing: every change is in the official release"]
    return "\n".join(lines + ["", f"<!-- recipe: {plan['recipe']} -->", ""])


def publish(plan, folder, files):
    """The source without its workflows as one commit under the tag (a workflow's token may not push workflow files),
    then the release. The radio reads image-required at the tag"""
    repo, tag = plan["repo"], f"v{plan['version']}"
    run("git", "rm", "-r", "-q", "--cached", ".github/workflows", cwd=folder)
    tree = out("git", "write-tree", cwd=folder)
    run("git", "reset", "-q", cwd=folder)
    msg = f"OpenX6X00 {tag}, unofficial X6200 build\n\nThe official {source_name(plan)} ({plan['base']}) and:\n" + \
          "".join(f"- {t}\n" for c in plan["changes"] for t in c["titles"])
    who = ["-c", "user.name=github-actions[bot]", "-c", "user.email=41898282+github-actions[bot]@users.noreply.github.com"]
    commit = out("git", *who, "commit-tree", tree, "-m", msg, cwd=folder)
    run("git", "-c", "credential.helper=", "-c", "credential.helper=!gh auth git-credential", "push", "-q",
        f"https://github.com/{repo}.git", f"{commit}:refs/tags/{tag}", cwd=folder)
    run("gh", "release", "create", tag, *files, "-R", repo, "--verify-tag", "--latest", "--notes-file", "-",
        "--title", f"{tag} (unofficial): {plan['official']}{' and newer' if plan['main'] else ''} with this fork's changes", data=notes(plan).encode())
    print(f"released {tag}")


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("plan", "prepare", "sign", "verify", "publish"):
        p = sub.add_parser(name)
        p.add_argument("--source", required=name != "sign", help="the folder of the source tree")
        p.add_argument("--plan", required=name != "plan", help="the plan's file")
        if name == "plan":
            p.add_argument("--repo", required=True)
        if name == "sign":
            p.add_argument("--bundle", required=True)
            p.add_argument("--key", required=True)
            p.add_argument("--out", required=True)
        if name == "verify":
            p.add_argument("--bundle", required=True, help="the signed one")
            p.add_argument("--unsigned", required=True)
        if name == "publish":
            p.add_argument("files", nargs="+")
    a = ap.parse_args()
    if a.cmd == "plan":
        plan = make_plan(a.repo, a.source)
        text = json.dumps(plan, indent=1)
        if a.plan:
            with open(a.plan, "w") as f:
                f.write(text)
        print(text)
        return
    with open(a.plan) as f:
        plan = json.load(f)
    if a.cmd == "prepare":
        tree = prepare(plan, a.source)
        br, ref = tree_ref(a.source)
        print(f"tree={tree}\nbuildroot={br}\nbuildroot_ref={ref}")
    elif a.cmd == "sign":
        sign(plan, a.bundle, a.key, a.out)
    elif a.cmd == "verify":
        with tempfile.NamedTemporaryFile(suffix=".pub") as f:
            f.write(run("git", "show", f"{plan['base']}:{PUB_IN_TREE}", cwd=a.source).stdout)
            f.flush()
            verify(plan, a.source, a.bundle, a.unsigned, f.name)
    else:
        publish(plan, a.source, a.files)


if __name__ == "__main__":
    main()
