#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""aur-bulk-update REQ-C-010 (T-050): the documentation of the batch update of AUR packages.

- apps/packages/README.md names "Update all AUR packages", the skip and cancel controls, "Uncheck the named packages"
  and the batch refusal and end texts, exactly as build_reasons.cpp writes them (DESIGN 8).
- apps/helper/README.md states protocol version 5, the batch's several files in one plan and "no network access".
- The user guide (README.md) has the batch section and names the batch records' state directory.
- The process-boundary paragraph of AGENTS.md names the batch plans.

Markdown emphasis, quote markers and line breaks are ignored when matching. Run directly or with
`python3 -m unittest tests/policy/test_batch_docs.py`.
"""
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]


def normalised(text: str) -> str:
    text = re.sub(r"^\s*>\s?", "", text, flags=re.M)
    return re.sub(r"\s+", " ", re.sub(r"[`*_]", "", text)).lower()


def document(relative: str) -> str:
    return normalised((ROOT / relative).read_text(encoding="utf-8"))


def reason_text(code: str) -> str:
    """The fixed text of a BuildReason in build_reasons.cpp (the first string after its case label)."""
    source = (ROOT / "src/build/src/build_reasons.cpp").read_text(encoding="utf-8")
    body = source.split(f"case BuildReason::{code}:", 1)[1]
    return re.search(r'"((?:[^"\\]|\\.)*)"', body).group(1)


# Batch texts with no name in them: the README quotes them as the service sends them.
FIXED_REASONS = ("BatchRunning", "SkippedByUser", "BatchCancelled", "DroppedByUser", "ReviewTimedOut",
                 "ToolchainDeclined", "DependenciesDeclined", "NoApprovedMembers", "NothingToDo", "NothingBuilt",
                 "UndecidedMembers", "ArtifactWaiting")


class BatchDocsTest(unittest.TestCase):
    def test_TheGuiReadmeNamesTheActionTheControlsAndTheReasons(self):
        text = document("apps/packages/README.md")
        for phrase in ("how a batch update of aur packages runs", "update all aur packages", "skip this package",
                       "cancel batch", "uncheck the named packages", "update the package helper to install batches",
                       "org.holonight.packages1.batches", "1 of 3", "a batch holds at most 16 package files"):
            self.assertIn(phrase, text)
        for code in FIXED_REASONS:
            self.assertIn(normalised(reason_text(code)), text, code)

    def test_TheHelperReadmeStatesVersion5AndNoNetwork(self):
        text = document("apps/helper/README.md")
        # install-provider-choice moved the current version to 6; version 5 is still described.
        for phrase in ("protocolversion 5", "(now 6)", "the batch update of aur packages", "no network access"):
            self.assertIn(phrase, text)

    def test_TheUserGuideHasTheBatchSectionAndItsState(self):
        text = document("README.md")
        for phrase in ("updating all aur packages", "update all aur packages", "skip this package", "cancel batch",
                       "uncheck the named packages", "batches/", "no download size"):
            self.assertIn(phrase, text)

    def test_AgentsNamesTheBatchPlans(self):
        text = document("AGENTS.md")
        paragraph = text.split("production code in the gui and in holonight-packaged", 1)[1].split(". carve-out", 1)[0]
        for phrase in ("batch update of aur packages", "one toolchain plan", "one plan (a)", "one plan (b)",
                       "one cleanup plan", "batches interface"):
            self.assertIn(phrase, paragraph)


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False, verbosity=2).result.wasSuccessful() else 1)
