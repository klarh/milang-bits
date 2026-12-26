#!/usr/bin/env python3
"""What the next release of milang-bits should be, from its modules' APIs.

Compares each module's public names with the newest release tag
(milang api MODULE --since last) and prints the release the changes call
for: major (something removed or changed), minor (something added) or
patch. Run it before tagging a release.

Usage:
    python tests/api.py -m ./milang
    python tests/api.py -m ./milang -v    # what changed, module by module
"""

import argparse
import glob
import os
import re
import subprocess
import sys

parser = argparse.ArgumentParser(description="The release milang-bits' changes call for")
parser.add_argument("-m", "--milang", default="./milang", help="Milang executable")
parser.add_argument("-v", "--verbose", action="store_true", help="Show each module's changes")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = {"tests", "benchmarks", "examples", "milang"}
LEVELS = ["patch", "minor", "major"]


def modules():
    """The package modules: */*.mi, outside tests, benchmarks and examples."""
    for path in sorted(glob.glob(os.path.join(ROOT, "*", "*.mi"))):
        rel = os.path.relpath(path, ROOT)
        if rel.split(os.sep)[0] not in SKIP:
            yield rel


def last_tag():
    out = subprocess.run(["git", "describe", "--tags", "--abbrev=0", "--match", "v[0-9]*.[0-9]*.[0-9]*"],
                         cwd=ROOT, capture_output=True, text=True)
    return out.stdout.strip() or None


def main():
    args = parser.parse_args()
    milang = os.path.abspath(args.milang) if os.sep in args.milang else args.milang
    tag = last_tag()
    if tag is None:
        print("no release tag yet (vX.Y.Z): the first release is v0.1.0")
        return 0
    tagged = set(subprocess.run(["git", "ls-tree", "-r", "--name-only", tag], cwd=ROOT,
                                capture_output=True, text=True).stdout.split())
    worst, why, failed = "patch", {}, 0
    for mod in modules():
        if mod.replace(os.sep, "/") not in tagged:
            level, text = "minor", "a new module"
        else:
            r = subprocess.run([milang, "api", mod, "--since", tag], cwd=ROOT,
                               capture_output=True, text=True)
            m = re.search(r"^release: (\w+)", r.stdout, re.M)
            if r.returncode != 0 or not m:
                print("FAIL: " + mod + ": " + (r.stderr or r.stdout).strip())
                failed += 1
                continue
            level, text = m.group(1), r.stdout.strip()
        if level != "patch":
            why[mod] = (level, text)
        if LEVELS.index(level) > LEVELS.index(worst):
            worst = level
    for mod, (level, text) in why.items():
        print(level + ": " + mod)
        if args.verbose:
            print("  " + text.replace("\n", "\n  "))
    nums = [int(x) for x in tag.lstrip("v").split(".")]
    # (before 1.0.0 everything shifts down one: a breaking change is the
    # second number, anything else the third)
    if nums[0] == 0:
        bump = {"major": 1, "minor": 2, "patch": 2}[worst]
    else:
        bump = {"major": 0, "minor": 1, "patch": 2}[worst]
    nums = nums[:bump] + [nums[bump] + 1] + [0] * (2 - bump)
    print("release: %s (%s -> v%s)" % (worst, tag, ".".join(map(str, nums))))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
