# Verified trees: a check that passed (a build, the tests) writes down the
# content it passed on, so a merge whose result is that same content need not
# run the check again. The content is the files the check reads, as git would
# commit them (ignored files left out), a submodule's files read through the
# commit it stands at: a document, a plan or a page changing beside them
# leaves the key as it was. Kept in the repository's common git directory,
# shared by its worktrees and never committed: `<kind> <key> <when>` a line.
#
# The same file is kept in project-engine (ghost-engine-source/), project-sands
# (tools/) and project-workflow (scripts/): a change to it is made in all three.

import datetime, hashlib, os, subprocess, tempfile


def _engine_build(path):
    if path == "CMakeLists.txt":
        return True
    if path.startswith("ghost-engine-source/") or path.startswith("project-gui/bend-gui-source/"):
        return not path.endswith((".md", ".py"))
    return False


def _sands_tests(path):
    return path.startswith(("src/Core/", "tests/", "assets/text/")) or path == "tools/check-text.py"


def _sands_module(path):
    return path.startswith("src/") or path == "project.json"


# What each check reads; a kind not named here reads everything.
READS = {"engine-build": _engine_build, "sands-tests": _sands_tests, "sands-module": _sands_module}


def _git(repository, *arguments, environment=None):
    completed = subprocess.run(["git", "-C", repository] + list(arguments), capture_output=True,
                               text=True, encoding="utf-8", errors="replace", env=environment)
    return completed.stdout.strip() if completed.returncode == 0 else None


def _working_tree(repository):
    """The tree the working tree would commit, through a copy of the index."""
    index = _git(repository, "rev-parse", "--git-path", "index")
    if index is None:
        return None
    if not os.path.isabs(index):
        index = os.path.join(repository, index)
    handle, temporaryIndex = tempfile.mkstemp(prefix="verified-index-")
    os.close(handle)
    try:
        with open(index, "rb") as source, open(temporaryIndex, "wb") as target:
            target.write(source.read())
        environment = dict(os.environ, GIT_INDEX_FILE=temporaryIndex)
        if _git(repository, "add", "-A", environment=environment) is None:
            return None
        return _git(repository, "write-tree", environment=environment)
    finally:
        os.remove(temporaryIndex)


def _lines(repository, tree, prefix, reads, workingTree):
    listing = _git(repository, "ls-tree", "-r", "--full-tree", tree)
    if listing is None:
        return None
    lines = []
    for line in listing.splitlines():
        meta, path = line.split("\t", 1)
        mode, kind, objectId = meta.split()
        full = prefix + path
        if kind == "commit":
            submodule = os.path.join(repository, path)
            if workingTree and _git(submodule, "status", "--porcelain"):
                return None
            inner = _lines(submodule, objectId + "^{tree}", full + "/", reads, False)
            if inner is None:
                return None
            lines += inner
        elif reads(full):
            lines.append("%s %s\t%s" % (mode, objectId, full))
    return lines


def content_key(repository, revision=None, kind=None):
    """The key of what `kind` reads in `revision`'s tree, or in the working
    tree when None; None when a submodule has changes no commit holds."""
    tree = _working_tree(repository) if revision is None else _git(repository, "rev-parse", revision + "^{tree}")
    if tree is None:
        return None
    lines = _lines(repository, tree, "", READS.get(kind, lambda path: True), revision is None)
    if lines is None:
        return None
    return hashlib.sha1(("%s\n" % kind + "\n".join(lines)).encode("utf-8")).hexdigest()


def _record_file(repository):
    common = _git(repository, "rev-parse", "--git-common-dir")
    if common is None:
        return None
    if not os.path.isabs(common):
        common = os.path.join(repository, common)
    return os.path.join(common, "verified-trees")


def record(repository, kind, key=None):
    key = key or content_key(repository, None, kind)
    path = _record_file(repository)
    if key is None or path is None:
        return None
    with open(path, "a", encoding="utf-8", newline="\n") as file:
        file.write("%s %s %s\n" % (kind, key, datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")))
    return key


def is_verified(repository, kind, key):
    path = _record_file(repository)
    if key is None or path is None or not os.path.isfile(path):
        return False
    with open(path, encoding="utf-8") as file:
        return any(line.split()[:2] == [kind, key] for line in file if line.strip())
