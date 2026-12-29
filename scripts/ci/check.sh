#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
python3 scripts/test-quality.py
python3 scripts/test-tidy-changed.py
task test
task format-check
task tidy
task qml-lint
task qml-import-check
task qmltypes-check
task layering-check
reuse lint
bash scripts/ci/product-checks.sh
