"""Steps the engine's version forward by one: the number on the first line of
version.txt, beside this script, and below it the branch the checkout is on
(`branch: <name>`; "detached at <commit>" for a detached HEAD, "unknown" where
git cannot read the checkout). A build never steps it: it numbers what it
makes with the number version.txt holds (bump-version.cmake, bump-version.sh),
so a new number is taken here, before the build that is to carry it.

    python ghost-engine-source/next-version.py          # Windows
    python3 ghost-engine-source/next-version.py         # macOS
    python ghost-engine-source/next-version.py --back   # one down, after a build that failed
    python ghost-engine-source/next-version.py --set <n>  # that number: the last build that worked

--back takes the number one down instead (never below 0): a number stepped for
a build that then failed was never built, and is given back this way. --set
writes a given number, the one the last build that worked carried.

Prints the number and the branch. Writes LF and no BOM, as the build reads it.
Pure Python, any platform."""

import os
import subprocess
import sys

SCRIPT_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
VERSION_FILE = os.path.join(SCRIPT_DIRECTORY, "version.txt")


def git_output(*arguments):
    """What git answers in this checkout, stripped, or "" when it cannot."""
    try:
        answer = subprocess.run(["git", "-C", SCRIPT_DIRECTORY] + list(arguments),
                                capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return ""
    return answer.stdout.strip() if answer.returncode == 0 else ""


def current_branch():
    """The branch as write-build-branch.cmake names it."""
    branch = git_output("branch", "--show-current")
    if branch:
        return branch
    commit = git_output("rev-parse", "--short", "HEAD")
    return "detached at " + commit if commit else "unknown"


def main():
    stepsBack = False
    setVersion = None
    if len(sys.argv) == 2 and sys.argv[1] == "--back":
        stepsBack = True
    elif len(sys.argv) == 3 and sys.argv[1] == "--set":
        setVersion = sys.argv[2]
        if not setVersion.isdigit():
            print("next-version.py: --set takes a whole number, not '%s'" % setVersion)
            return 1
    elif len(sys.argv) != 1:
        print("usage: next-version.py [--back | --set <number>]")
        return 1
    try:
        with open(VERSION_FILE, "r", encoding="utf-8-sig") as handle:
            firstLine = handle.readline().strip()
    except OSError as failure:
        print("next-version.py: cannot read %s (%s)" % (VERSION_FILE, failure))
        return 1
    if not firstLine.isdigit():
        print("next-version.py: version.txt does not start with a whole number ('%s')" % firstLine)
        return 1
    if stepsBack and int(firstLine) == 0:
        print("next-version.py: version.txt is at 0 already; there is no number below it")
        return 1
    if setVersion is not None:
        nextVersion = int(setVersion)
    elif stepsBack:
        nextVersion = int(firstLine) - 1
    else:
        nextVersion = int(firstLine) + 1
    branch = current_branch()
    with open(VERSION_FILE, "w", encoding="utf-8", newline="\n") as handle:
        handle.write("%d\nbranch: %s\n" % (nextVersion, branch))
    print("Version %d on %s" % (nextVersion, branch))
    return 0


if __name__ == "__main__":
    sys.exit(main())
