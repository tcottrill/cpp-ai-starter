#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks that the indexes match the module folders. Run from anywhere:

    python tools/check_index.py

Every module folder at the repository root must have a README.md, a row in the
module table and a section in AGENTS.md, a row in the root README.md, and a
line in llms.txt. No committed text file may contain an absolute path from the
maintainer's machine. Exit code 0 when everything matches, 1 otherwise.
Standard library only.
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NOT_MODULES = {"examples", "tools"}
MACHINE_PATHS = re.compile(r"[A-Za-z]:\\(?:Source|Users)|/mnt/c/Source|/home/[a-z0-9_]+/", re.I)
TEXT_SUFFIXES = {".md", ".txt", ".h", ".hpp", ".c", ".cpp", ".py", ".bat", ".sh", ".cmake", ".json", ".yml"}


def tracked_files():
    """Files git would commit: tracked plus untracked-but-not-ignored."""
    try:
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-co", "--exclude-standard"],
                             capture_output=True, text=True, check=True).stdout
        return [ROOT / line for line in out.splitlines() if line]
    except (OSError, subprocess.CalledProcessError):
        return [p for p in ROOT.rglob("*") if p.is_file() and ".git" not in p.parts]


def main():
    files = tracked_files()
    modules = sorted({p.relative_to(ROOT).parts[0] for p in files
                      if len(p.relative_to(ROOT).parts) > 1
                      and not p.relative_to(ROOT).parts[0].startswith(".")
                      and p.relative_to(ROOT).parts[0] not in NOT_MODULES})
    agents = (ROOT / "AGENTS.md").read_text(encoding="utf-8")
    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    llms = (ROOT / "llms.txt").read_text(encoding="utf-8")
    problems = []

    for m in modules:
        if not (ROOT / m / "README.md").is_file():
            problems.append(f"{m}: no README.md in the module folder")
        if f"| `{m}` |" not in agents:
            problems.append(f"{m}: no row in the module table of AGENTS.md")
        if not re.search(rf"^## {re.escape(m)}\s*$", agents, re.M):
            problems.append(f"{m}: no '## {m}' section in AGENTS.md")
        if f"]({m}/README.md)" not in readme:
            problems.append(f"{m}: no row linking {m}/README.md in the root README.md")
        if f"]({m}/README.md)" not in llms:
            problems.append(f"{m}: no line linking {m}/README.md in llms.txt")

    for name, text in (("AGENTS.md", agents), ("README.md", readme), ("llms.txt", llms)):
        for m in re.findall(r"\]\(([a-z0-9_]+)/README\.md\)", text):
            if m not in modules:
                problems.append(f"{name}: links {m}/README.md but there is no such module folder")

    for p in files:
        if p.suffix.lower() not in TEXT_SUFFIXES or p.resolve() == Path(__file__).resolve():
            continue
        try:
            text = p.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for n, line in enumerate(text.splitlines(), 1):
            if MACHINE_PATHS.search(line):
                problems.append(f"{p.relative_to(ROOT).as_posix()}:{n}: absolute path from one machine")
                break

    if problems:
        print(f"check_index: {len(problems)} problem(s)")
        for line in problems:
            print("  " + line)
        return 1
    print(f"check_index: {len(modules)} modules, all indexed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
