#!/usr/bin/env python3
"""Fails when a user-facing text calls the PS5 a "console" (or "Konsole"): the projects say "PS5".

    python .github/scripts/check_wording.py <file or folder> ...

Folders are searched for README*.md, docs/*.md, strings.json, translations/*.json, services.yaml and blueprint
YAML files. A line may opt out with "wording: allow" in a comment, for an identifier or a quoted API field.
"""

import re
import sys
from pathlib import Path

WORD = re.compile(r"\b(consoles?|konsolen?)\b", re.IGNORECASE)
# Identifiers and API names that contain the word but are not prose.
ALLOWED = re.compile(
    r"console_id|console\.py|`[^`]*console[^`]*`|\"console\"|Console\(|/console|console\.log|^\s*console:|[\w/.-]*console[\w-]*\.(png|jpe?g|svg|gif)",
    re.IGNORECASE,
)
PATTERNS = [
    "README*.md",
    "docs/**/*.md",
    "**/strings.json",
    "**/translations/*.json",
    "**/services.yaml",
    "blueprints/**/*.yaml",
]
SKIP_PARTS = {"node_modules", ".git", "third_party", "demo"}


def files(paths):
    for p in map(Path, paths):
        if p.is_file():
            yield p
        else:
            for pattern in PATTERNS:
                for f in p.glob(pattern):
                    if not SKIP_PARTS.intersection(f.parts):
                        yield f


def main(paths):
    problems = []
    for f in sorted(set(files(paths))):
        for no, line in enumerate(f.read_text(encoding="utf-8").splitlines(), 1):
            if "wording: allow" in line:
                continue
            rest = ALLOWED.sub("", line)
            if WORD.search(rest):
                problems.append(f"{f}:{no}: {line.strip()[:120]}")
    for p in problems:
        print(p)
    if problems:
        print(
            f'\n{len(problems)} line(s) call the PS5 a "console": write "PS5" instead '
            '("the PS5\'s address", "on the PS5", German "die PS5").'
        )
        return 1
    print("wording: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:] or ["."]))
