#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""aur-build-workflow (DESIGN 10.4): repository-wide checks of the build workflow that are not single-line rules.

- REQ-C-001: no new find_package or pkg_check_modules entry since Phase 4a, and no libgit2.
- REQ-C-011: every SPEC requirement has a row with a test in the DESIGN 10.4 table, and every row names a SPEC id.
- REQ-F-006, REQ-F-010, REQ-F-022, REQ-F-027, REQ-F-061, REQ-NF-001: greps of the GUI, the QML, the planner and the
  build code (the line rules of scripts/check-layering.py cover the rest).

Run directly or with `python3 -m unittest tests/policy/test_build_policy.py`.
"""
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
SDD = ROOT / "docs/sdd/aur-build-workflow"
BATCH_SDD = ROOT / "docs/sdd/aur-bulk-update"

# The dependency entries at the Phase 4a commit (8b32425); the build workflow adds none (REQ-C-001).
BASELINE_PACKAGES = {
    "find_package(AppStreamQt 1.0 REQUIRED)",
    "find_package(GTest 1.14 CONFIG REQUIRED)",
    "find_package(HoloNightConfig REQUIRED)",
    "find_package(HolonightImages REQUIRED)",
    "find_package(HolonightQt REQUIRED COMPONENTS Controls)",
    "find_package(ICU REQUIRED COMPONENTS uc)",
    "find_package(PkgConfig REQUIRED)",
    "find_package(Python3 REQUIRED COMPONENTS Interpreter)",
    "find_package(Qt6 ${Qt6_VERSION} EXACT REQUIRED COMPONENTS QmlPrivate)",
    "find_package(Qt6 6.11 REQUIRED COMPONENTS Core Gui Concurrent)",
    "find_package(Qt6 6.11 REQUIRED COMPONENTS Core Gui Quick Qml Network Sql DBus Concurrent)",
    "find_package(Qt6 REQUIRED COMPONENTS DBus)",
    "find_package(Qt6 REQUIRED COMPONENTS Test)",
    "pkg_check_modules(Alpm REQUIRED IMPORTED_TARGET libalpm)",
    "pkg_check_modules(Archive REQUIRED IMPORTED_TARGET libarchive)",
}

SOURCE_SUFFIXES = {".h", ".hpp", ".cpp", ".cc", ".qml", ".in"}


# The project's own files: the container check copies the tree without .git, so the tree is walked. Build trees, hidden
# directories and the umbrella's sibling checkouts are skipped.
OWNED_TOP = ("apps", "src", "tests", "qml", "cmake", "CMakeLists.txt")


def tracked_files() -> list[Path]:
    found = []
    for top in OWNED_TOP:
        base = ROOT / top
        if base.is_file():
            found.append(base)
            continue
        for path in base.rglob("*"):
            parts = path.relative_to(ROOT).parts
            if path.is_file() and not any(part.startswith(".") or part == "__pycache__" for part in parts):
                found.append(path)
    return found


def sources(*prefixes: str) -> list[Path]:
    return [path for path in tracked_files()
            if path.suffix in SOURCE_SUFFIXES and any(path.relative_to(ROOT).as_posix().startswith(p) for p in prefixes)]


def traceability(sdd: Path) -> tuple[set[str], dict[str, str]]:
    """The SPEC's requirement ids and the DESIGN 10.4 rows (id -> test column)."""
    spec = (sdd / "SPEC.md").read_text(encoding="utf-8")
    required = set(re.findall(r"^### REQ-((?:F|NF|C)-\d{3}):", spec, re.M))
    design = (sdd / "DESIGN.md").read_text(encoding="utf-8")
    section = design.split("### 10.4 Traceability", 1)[1].split("\n### ", 1)[0]
    rows = {}
    for line in section.splitlines():
        row = re.match(r"\|\s*((?:F|NF|C)-\d{3})\s*\|([^|]*)\|(.*)\|\s*$", line)
        if row:
            rows[row.group(1)] = row.group(3).strip()
    return required, rows


def matches(paths: list[Path], pattern: str) -> list[str]:
    found = []
    expression = re.compile(pattern)
    for path in paths:
        for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if expression.search(line):
                found.append(f"{path.relative_to(ROOT)}:{number}: {line.strip()}")
    return found


class BuildPolicyTest(unittest.TestCase):
    def test_NoNewFindPackageComponentAndNoLibgit2(self):
        cmake = [path for path in tracked_files() if path.name == "CMakeLists.txt" or path.suffix == ".cmake"]
        entries = set()
        for path in cmake:
            text = path.read_text(encoding="utf-8")
            for entry in re.findall(r"(?:find_package|pkg_check_modules)\([^)]*\)", text):
                entries.add(re.sub(r"\s+", " ", entry))
        self.assertEqual(entries - BASELINE_PACKAGES, set(), "new dependency entries")
        code = cmake + sources("src", "apps", "tests")
        self.assertEqual(matches(code, r"\b(?:lib)?git2\b"), [])

    def test_EveryRequirementHasATestInTheDesign(self):
        required, rows = traceability(SDD)
        self.assertGreater(len(required), 80)
        self.assertEqual(sorted(required - rows.keys()), [], "requirements without a row")
        self.assertEqual(sorted(rows.keys() - required), [], "rows without a requirement")
        self.assertEqual(sorted(key for key, test in rows.items() if not test), [], "rows without a test")

    # REQ-F-006: the GUI side runs no process, git, makepkg or systemd-run (also rule B-001 and the binary ctest).
    def test_TheGuiHasNoProcessOrGitCode(self):
        gui = sources("apps/packages", "src/application", "qml")
        self.assertEqual(matches(gui, r"\bQProcess\b|\bmakepkg\b|systemd-run|\"(?:/usr/bin/)?git\""), [])

    # REQ-F-010: the dependency planner asks the AUR nothing; the engine asks once for the package and once for all
    # dependencies.
    def test_NoRecursiveAurCallInThePlanner(self):
        planner = [ROOT / "src/build/src/dependency_planning.cpp"]
        self.assertEqual(matches(planner, r"\blookup\s*\("), [])
        engine = [ROOT / "src/build_runner/src/build_engine.cpp"]
        self.assertEqual(len(matches(engine, r"->lookup\s*\(")), 2)

    # REQ-F-022: the trust notice comes from the source descriptor, never from the QML.
    def test_NoNoticeTextInQml(self):
        self.assertEqual(matches(sources("qml"), r"(?i)not reviewed by arch"), [])

    # REQ-F-027: the build code names no privilege tool.
    def test_NoSudoPkexecInTheBuildCode(self):
        build = sources("src/build", "src/build_runner", "apps/packaged/Build")
        self.assertEqual(matches(build, r"\"(?:/usr/bin/)?(?:sudo|pkexec|doas|su|run0)\""), [])

    # REQ-F-061: build and review text is plain (also rule B-007).
    def test_NoRichTextInBuildQml(self):
        self.assertEqual(matches(sources("qml/builds"), r"\b(?:Text|TextEdit)\.(?:RichText|StyledText)\b"), [])

    # REQ-NF-001: the Builds client never blocks the GUI thread.
    def test_NoBlockingBuildsCallInTheGui(self):
        client = [ROOT / "apps/packages/app/DBusBuildsClient.cpp", ROOT / "apps/packages/app/DBusBuildsClient.h"]
        self.assertEqual(matches(client, r"\.call\s*\(|QDBus::Block|waitForFinished|callWithArgumentList"), [])
        self.assertTrue(matches(client, r"\basyncCall\s*\("), "the client must call asynchronously")

    # aur-bulk-update REQ-C-010 (T-049): every requirement of the batch SPEC has a DESIGN 10.4 row that names a test.
    def test_EveryBatchRequirementHasATestInTheDesign(self):
        required, rows = traceability(BATCH_SDD)
        self.assertGreaterEqual(len(required), 61)
        self.assertEqual(sorted(required - rows.keys()), [], "requirements without a row")
        self.assertEqual(sorted(rows.keys() - required), [], "rows without a requirement")
        self.assertEqual(sorted(key for key, test in rows.items() if not re.search(r"`[^`]+`", test)), [],
                         "rows without a named test")
        # Every `Suite.Name` (or `.Name` after a suite in the same row) is a test that exists.
        defined = set()
        for path in sources("tests") + [p for p in tracked_files() if p.suffix == ".py" and "tests" in p.parts]:
            text = path.read_text(encoding="utf-8", errors="replace")
            defined.update(re.findall(r"TEST(?:_F|_P)?\(\s*\w+\s*,\s*(\w+)\s*\)", text))
            defined.update(re.findall(r"def test_(\w+)\(", text))
        missing = []
        for key, test in rows.items():
            for token in re.findall(r"`(\w*)\.(\w+)`", test):
                if token[1] not in defined:
                    missing.append(f"{key} {token[0]}.{token[1]}")
        self.assertEqual(missing, [], "named tests that do not exist")


def batch_gui() -> list[Path]:
    return [path for path in sources("qml/builds", "apps/packages/app", "src/application")
            if path.name.startswith(("Batch", "batch_"))]


# aur-bulk-update DESIGN 10.3, 10.4: repository greps of the batch workflow (the line rules B-010 to B-013 cover the
# rest).
class BatchPolicyTest(unittest.TestCase):
    # REQ-F-004: the batch GUI counts packages and files and shows no size.
    def test_NoSizeEstimateInTheBatchGui(self):
        self.assertGreater(len(batch_gui()), 10)
        self.assertEqual(matches(batch_gui(), r"\bbytes\b|\b[KMG]iB\b|formatSize|downloadSize|sizeText|totalSize"), [])

    # REQ-F-007: members are made only from the candidate rows: one place adds a member, from the rows of candidates().
    def test_MembersComeOnlyFromTheCandidateList(self):
        engine = [ROOT / "src/build_runner/src/batch_engine.cpp"]
        self.assertEqual(len(matches(engine, r"record\.members\.(?:push_back|emplace_back|insert)\s*\(")), 1)
        self.assertEqual(len(matches(engine, r"const auto rows = candidates\(\);")), 1)
        self.assertEqual(len(matches(engine, r"for \(const Candidate& row : selected\)")), 1)

    # REQ-F-016: the batch review offers no skip, bypass or no-review control (also rule B-008).
    def test_NoSkipControlInTheBatchReview(self):
        review = [ROOT / "qml/builds/BatchReviewPage.qml"]
        self.assertEqual(matches(review, r"(?i)skip|bypass|no.?review"), [])
        self.assertTrue(matches(review, r"root\.controller\.approve\(\)"), "the review approves through the controller")

    # REQ-F-023: the trust notice comes from the source descriptor, never from the batch QML.
    def test_NoNoticeTextInTheBatchQml(self):
        qml = [path for path in sources("qml/builds") if path.name.startswith("Batch")]
        self.assertEqual(matches(qml, r"(?i)not reviewed by arch|user-written|install runs as root"), [])
        self.assertTrue(matches(qml, r"controller\.trustNotice"), "the notice is the controller's")

    # REQ-NF-001: the Batches client never blocks the GUI thread.
    def test_NoBlockingBatchCallInTheGui(self):
        client = [ROOT / "apps/packages/app/DBusBatchesClient.cpp", ROOT / "apps/packages/app/DBusBatchesClient.h"]
        self.assertEqual(matches(client, r"\.call\s*\(|QDBus::Block|waitForFinished|callWithArgumentList"), [])
        self.assertTrue(matches(client, r"\basyncCall\s*\("), "the client must call asynchronously")


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False, verbosity=2).result.wasSuccessful() else 1)
