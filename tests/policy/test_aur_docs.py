#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""external-sources-aur REQ-C-012: the user documentation states the AUR disclosure and its limits.

Checks README.md for the five statements and that the opt-out snippet `enabled = false` sits in an `[aur]` table of a
TOML block. Markdown emphasis and line breaks are ignored when matching.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]

STATEMENTS = {
    "foreign package names are sent to aur.archlinux.org by default":
        r"aur support is on by default\..*names of all foreign packages.*to aur\.archlinux\.org",
    "how to disable AUR support": r"to disable aur support",
    "AUR packages are not reviewed by Arch Linux": r"aur packages .{0,80}not reviewed by arch linux",
    # aur-build-workflow: AUR packages are installed only through a reviewed build.
    "AUR packages are installed only through a reviewed build": r"installs aur packages only through a reviewed build",
    "AUR data can be stale after a failed lookup": r"aur data can be stale after a failed lookup",
}


def normalised(text: str) -> str:
    return re.sub(r"\s+", " ", re.sub(r"[`*_]", "", text)).lower()


def opt_out_in_aur_table(text: str) -> bool:
    for block in re.findall(r"```toml\n(.*?)```", text, re.S):
        table = None
        for line in block.splitlines():
            header = re.match(r"\s*\[([^\]]+)\]", line)
            if header:
                table = header.group(1).strip()
            elif table == "aur" and re.match(r"\s*enabled\s*=\s*false\b", line):
                return True
    return False


def main() -> int:
    text = (ROOT / "README.md").read_text(encoding="utf-8")
    flat = normalised(text)
    failures = [name for name, pattern in STATEMENTS.items() if not re.search(pattern, flat, re.S)]
    if not opt_out_in_aur_table(text):
        failures.append("the snippet `enabled = false` in the [aur] table of a toml block")
    for name in failures:
        print(f"README.md lacks: {name}", file=sys.stderr)
    if failures:
        return 1
    print(f"AUR documentation statements present ({len(STATEMENTS)} statements and the opt-out snippet)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
