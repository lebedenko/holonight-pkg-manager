#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""aur-build-workflow REQ-C-012: the documentation of the build workflow.

- apps/helper/README.md names PrepareLocalPlan, the polkit action org.holonight.packages.install-local and states
  "no network access".
- The user guide (README.md) quotes the trust notice exactly as the service sends it (kAurTrustNotice) and speaks of
  the review and the cleanup.
- apps/packages/README.md describes the build flow and the sandbox limits.
- The process-boundary paragraph of AGENTS.md names plan (a), the cleanup, the toolchain plan and plan (b).

Markdown emphasis, quote markers and line breaks are ignored when matching. Run directly or with
`python3 -m unittest tests/policy/test_build_docs.py`.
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


def trust_notice() -> str:
    header = (ROOT / "src/backends/include/holonight_packages_backends/aur_source.h").read_text(encoding="utf-8")
    body = header.split("kAurTrustNotice =", 1)[1].split(";", 1)[0]
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', body))


class BuildDocsTest(unittest.TestCase):
    def test_TheHelperReadmeNamesTheMethodTheActionAndNoNetwork(self):
        text = document("apps/helper/README.md")
        for phrase in ("preparelocalplan", "org.holonight.packages.install-local", "no network access"):
            self.assertIn(phrase, text)

    def test_TheUserGuideQuotesTheNoticeAndNamesReviewAndCleanup(self):
        notice = trust_notice()
        self.assertGreater(len(notice), 100)
        text = document("README.md")
        self.assertIn(normalised(notice), text)
        for word in ("review", "cleanup"):
            self.assertRegex(text, rf"\b{word}\b")
        self.assertIn("building aur packages", text)

    def test_TheGuiReadmeDescribesTheFlowAndTheSandbox(self):
        text = document("apps/packages/README.md")
        for phrase in ("how an aur build runs", "plan (a)", "plan (b)", "systemd-run --user", "protecthome=tmpfs",
                       "memorymax", "never runs unsandboxed"):
            self.assertIn(phrase, text)

    def test_AgentsNamesTheNewHelperRequests(self):
        text = document("AGENTS.md")
        paragraph = text.split("production code in the gui and in holonight-packaged", 1)[1].split(". carve-out", 1)[0]
        for phrase in ("plan (a)", "cleanup", "toolchain plan", "plan (b)", "preparelocalplan"):
            self.assertIn(phrase, paragraph)


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False, verbosity=2).result.wasSuccessful() else 1)
