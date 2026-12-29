#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression tests for incremental clang-tidy selection."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import tidy_changed as quality


class QualityTests(unittest.TestCase):
    def test_changed_paths_include_index_worktree_and_untracked(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)

            def git(*args):
                subprocess.run(['git', *args], cwd=root, check=True)

            git('init', '-q')
            for name in ('staged.cpp', 'working.h', 'unchanged.cpp'):
                (root / name).touch()
            git('add', '.')
            git('-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid',
                'commit', '--no-gpg-sign', '-qm', 'test: initialize fixture')
            (root / 'staged.cpp').write_text('int staged;')
            git('add', 'staged.cpp')
            (root / 'working.h').write_text('int working;')
            (root / 'new file.cpp').touch()
            with patch.object(quality, 'ROOT', root):
                self.assertEqual(quality.changed_paths(),
                                 {root / name for name in ('staged.cpp', 'working.h', 'new file.cpp')})

    def test_changed_tidy_selects_sources_and_header_consumers(self):
        with tempfile.TemporaryDirectory(prefix='quality spaces ') as tmp:
            root = Path(tmp)
            build = root / 'build'
            build.mkdir()
            header = root / 'shared header.h'
            sources = [root / f'{name}.cpp' for name in ('direct', 'consumer', 'other', 'stale')]
            entries = [{'directory': str(build), 'file': str(path), 'output': path.stem + '.o',
                        'arguments': ['g++', '-mno-direct-extern-access', str(path)]} for path in sources]
            (build / 'compile_commands.json').write_text(json.dumps(entries))
            (build / '.ninja_deps').touch()
            deps = b'''direct.o: #deps 1, deps mtime 1 (VALID)
    ../direct.cpp
consumer.o: #deps 2, deps mtime 1 (VALID)
    ../consumer.cpp
    ../shared header.h
other.o: #deps 1, deps mtime 1 (VALID)
    ../other.cpp
stale.o: #deps 1, deps mtime 1 (STALE)
    ../stale.cpp
'''
            header.touch()
            with patch.object(quality, 'ROOT', root), patch.object(quality, 'owned', side_effect=[sources, [header]]), \
                 patch.object(quality, 'changed_paths', return_value={sources[0], header}), \
                 patch.object(subprocess, 'check_output', return_value=deps), patch.dict(os.environ, JOBS='1'), \
                 patch.object(quality, 'run') as worker, \
                 patch.object(sys, 'argv', ['tidy_changed.py', '--build', str(build)]):
                quality.main()
            self.assertEqual([call.args[2].stem for call in worker.call_args_list], ['consumer', 'direct', 'stale'])
            for call in worker.call_args_list:
                self.assertIn('--warnings-as-errors=*', call.args)
                self.assertNotEqual(call.args[4], build)

    def test_removed_header_runs_full_tidy(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with patch.object(quality, 'ROOT', root), patch.object(quality, 'owned', return_value=[]), \
                 patch.object(quality, 'changed_paths', return_value={root / 'removed.h'}), \
                 patch.object(quality, 'run') as worker, \
                 patch.object(sys, 'argv', ['tidy_changed.py', '--build', str(root)]):
                quality.main()
            worker.assert_called_once_with('python3', root / 'scripts/quality.py', 'tidy', '--build', root)

    def test_changed_tidy_skips_clean_tree_and_rejects_unregistered_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'compile_commands.json').write_text('[]')
            source = root / 'new.cpp'
            with patch.object(quality, 'ROOT', root), patch.object(quality, 'owned', side_effect=[[source], []] * 2), \
                 patch.object(quality, 'changed_paths', side_effect=[set(), {source}]), \
                 patch.object(quality, 'run') as worker, \
                 patch.object(sys, 'argv', ['tidy_changed.py', '--build', str(root)]):
                quality.main()
                with self.assertRaisesRegex(RuntimeError, 'missing from compilation databases'):
                    quality.main()
                worker.assert_not_called()


if __name__ == '__main__':
    unittest.main()
