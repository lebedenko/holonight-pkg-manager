#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Standalone regressions for the independently usable quality helper."""
from contextlib import ExitStack
import importlib.util
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
from threading import Barrier
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('quality', Path(__file__).with_name('quality.py'))
quality = importlib.util.module_from_spec(spec)
spec.loader.exec_module(quality)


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
                 patch.object(sys, 'argv', ['quality.py', 'tidy-changed', '--build', str(build)]):
                quality.main()
            self.assertEqual([call.args[2].stem for call in worker.call_args_list], ['consumer', 'direct', 'stale'])
            for call in worker.call_args_list:
                self.assertIn('--warnings-as-errors=*', call.args)
                self.assertNotEqual(call.args[4], build)

    def test_changed_tidy_skips_clean_tree_and_rejects_unregistered_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'compile_commands.json').write_text('[]')
            source = root / 'new.cpp'
            with patch.object(quality, 'ROOT', root), patch.object(quality, 'owned', side_effect=[[source], []] * 2), \
                 patch.object(quality, 'changed_paths', side_effect=[set(), {source}]), \
                 patch.object(quality, 'run') as worker, \
                 patch.object(sys, 'argv', ['quality.py', 'tidy-changed', '--build', str(root)]):
                quality.main()
                with self.assertRaisesRegex(RuntimeError, 'missing from compilation databases'):
                    quality.main()
                worker.assert_not_called()

    def test_owned_includes_nested_build_sources(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            subprocess.run(['git', 'init', '-q', tmp], check=True)
            sources = ['src/build/source.cpp', 'tests/build/test.cpp', 'build/generated.cpp']
            for name in sources:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            subprocess.run(['git', 'add', *sources], cwd=root, check=True)
            with patch.object(quality, 'ROOT', root):
                self.assertEqual(quality.owned({'.cpp'}), [root / name for name in sources[:2]])

    def test_translation_and_identity(self):
        with tempfile.TemporaryDirectory(prefix='quality spaces ') as tmp:
            root = Path(tmp)
            for field in ('command', 'arguments'):
                database = root / field / 'compile_commands.json'
                database.parent.mkdir()
                tokens = ['g++', '-Irelative include', '-DNAME=a b', '-mno-direct-extern-access',
                          '-DKEEP=-mno-direct-extern-access', '-mno-direct-extern-access-suffix', '@relative.rsp', '-o', 'relative.o', 'a file.cpp']
                entry = {'directory': '../work dir', 'file': 'a file.cpp', 'output': 'relative.o',
                         field: tokens if field == 'arguments' else shlex.join(tokens)}
                unchanged = {'directory': '../other dir', 'file': 'other.cpp',
                             'arguments': ['g++', '-Irelative', 'other.cpp']}
                database.write_text(json.dumps([entry, unchanged]))
                original = database.read_bytes()
                with ExitStack() as stack:
                    translated = quality.analysis_database(database, stack)
                    self.assertNotEqual(translated, database)
                    results = json.loads(translated.read_text())
                    result = results[0]
                    self.assertEqual(results[1]['arguments'], unchanged['arguments'])
                    self.assertEqual(Path(results[1]['directory']).resolve(), (root / 'other dir').resolve())
                    actual = result.get('arguments') or shlex.split(result['command'])
                    expected = tokens.copy()
                    expected[3] = '-fno-direct-access-external-data'
                    self.assertEqual(actual, expected)
                    self.assertEqual(Path(result['directory']).resolve(), (root / 'work dir').resolve())
                    self.assertEqual(Path(result['file']), (root / 'work dir/a file.cpp').resolve())
                    self.assertEqual(result['output'], entry['output'])
                self.assertFalse(translated.exists())
                self.assertEqual(database.read_bytes(), original)
                entry[field] = ['g++', '-unrelated-invalid'] if field == 'arguments' else 'g++ -unrelated-invalid'
                database.write_text(json.dumps([entry]))
                with ExitStack() as stack:
                    self.assertEqual(quality.analysis_database(database, stack), database)

    def test_nested_workers_and_failure_cleanup(self):
        for fail in (False, True):
            with self.subTest(fail=fail), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                source = root / 'source.cpp'
                source.touch()
                build = root / 'build'
                databases = [build / 'compile_commands.json', build / 'consumer/compile_commands.json']
                originals = []
                for db in databases:
                    db.parent.mkdir(parents=True, exist_ok=True)
                    db.write_text(json.dumps([{'directory': str(root), 'file': source.name,
                                               'arguments': ['g++', '-mno-direct-extern-access', source.name]}]))
                    originals.append(db.read_bytes())
                seen = []
                barrier = Barrier(2)

                def worker(*args):
                    db = Path(args[args.index('-p') + 1]) / 'compile_commands.json'
                    self.assertTrue(db.exists())
                    seen.append(db)
                    barrier.wait(timeout=10)
                    if fail:
                        raise subprocess.CalledProcessError(7, args)

                with patch.object(quality, 'ROOT', root), patch.object(quality, 'owned', return_value=[source]), \
                     patch.object(quality, 'run', side_effect=worker), patch.dict(os.environ, JOBS='2'), \
                     patch.object(sys, 'argv', ['quality.py', 'tidy', '--build', str(build)]):
                    if fail:
                        with self.assertRaises(subprocess.CalledProcessError):
                            quality.main()
                    else:
                        quality.main()
                self.assertEqual(len(set(seen)), 2)
                self.assertTrue(all(not db.exists() for db in seen))
                self.assertEqual([db.read_bytes() for db in databases], originals)


if __name__ == '__main__':
    unittest.main()
