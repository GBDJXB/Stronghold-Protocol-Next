"""Check the acceptance gate and preserve subprocess failure diagnostics."""
from contextlib import redirect_stdout, redirect_stderr
import io
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import check_knowledge
import test_knowledge
import test_knowledge_sqlite


class KnowledgeCheckGate(unittest.TestCase):
    def run_gate(self, returncode=0, mutate=False):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'scripts').mkdir()
            source = root / 'scripts' / 'source.py'
            source.write_text('value = 1\n', encoding='utf-8')
            report = root / 'report.json'

            def run(*args, **kwargs):
                if mutate:
                    source.write_text('value = 2\n', encoding='utf-8')
                return subprocess.CompletedProcess(args[0], returncode)

            with patch.object(check_knowledge, 'ROOT', root), \
                    patch('sys.argv', ['check_knowledge.py', '--report', str(report)]), \
                    patch.object(check_knowledge.subprocess, 'run', side_effect=run), \
                    redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                status = check_knowledge.main()
            return status, json.loads(report.read_text(encoding='utf-8'))

    def test_stable_success_is_accepted(self):
        status, report = self.run_gate()
        self.assertEqual(status, 0)
        self.assertTrue(report['accepted'])
        self.assertEqual(report['before'], report['after'])

    def test_source_mutation_invalidates_successful_tests(self):
        status, report = self.run_gate(mutate=True)
        self.assertEqual(status, 1)
        self.assertTrue(report['checks_passed'])
        self.assertFalse(report['source_unchanged'])
        self.assertFalse(report['accepted'])

    def test_failed_tests_are_rejected_with_stable_sources(self):
        status, report = self.run_gate(returncode=1)
        self.assertEqual(status, 1)
        self.assertTrue(report['source_unchanged'])
        self.assertFalse(report['accepted'])

    def test_new_source_files_change_fingerprint(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'scripts').mkdir()
            before = check_knowledge.fingerprint(root)
            (root / 'scripts' / 'new.py').write_text('pass\n', encoding='utf-8')
            self.assertNotEqual(before, check_knowledge.fingerprint(root))

    def test_fixture_change_addition_and_deletion_change_fingerprint(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fixtures = root / 'scripts/fixtures/knowledge-fixed'
            fixtures.mkdir(parents=True)
            archived = fixtures / 'effect.html'
            archived.write_bytes(b'<td>original</td>')
            original = check_knowledge.fingerprint(root)
            check_knowledge.static_checks(root, original)
            archived.write_bytes(b'<td>changed</td>')
            self.assertNotEqual(original, check_knowledge.fingerprint(root))
            archived.write_bytes(b'<td>original</td>')
            added = fixtures / 'expected.json'
            added.write_text('{}', encoding='utf-8')
            self.assertNotEqual(original, check_knowledge.fingerprint(root))
            added.unlink()
            archived.unlink()
            self.assertNotEqual(original, check_knowledge.fingerprint(root))

    def test_empty_error_output_reports_command_status_and_stderr(self):
        for module, case in [(test_knowledge, test_knowledge.KnowledgeCLI),
                             (test_knowledge_sqlite, test_knowledge_sqlite.SQLiteKnowledgeCLI)]:
            with self.subTest(module=module.__name__):
                result = subprocess.CompletedProcess(['cli'], 1, '', 'native crash details')
                with patch.object(module.subprocess, 'run', return_value=result):
                    with self.assertRaises(AssertionError) as failure:
                        case().cli('sql', success=False)
                for expected in ['command:', 'returncode: 1', 'stdout:',
                                 'stderr:', 'native crash details', 'valid JSON']:
                    self.assertIn(expected, str(failure.exception))
