"""Public CLI and standard SQLite contract tests (synthetic source material)."""
import hashlib
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import unittest


CLI = Path(__file__).with_name('knowledge.py')
HTML = '''<html><table><tbody>
<tr><td><b>Example</b><div>激活所需人数 <b>2</b></div></td></tr>
<tr><td>First +10%<br>Only when active.</td></tr>
<tr><td>盟约所属干员</td></tr>
</tbody></table></html>'''


class SQLiteKnowledgeCLI(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root / 'wiki.html').write_text(HTML, encoding='utf-8')
        activity = {'activity': {'AUTOCHESS': {'act3autochess': {'V3_1': {
            'bondInfoDict': {'exampleShip': {
                'bondId': 'exampleShip', 'name': 'Example', 'activeCount': 2,
                'activeCondition': 'BOARD', 'activeConditionTemplate': 'count_threshold_upward',
                'activeParamList': ['2'], 'desc': 'Condensed source description'}}}}}}}
        (self.root / 'activity.json').write_text(json.dumps(activity), encoding='utf-8')
        self.bundle = {
            'format_version': 1,
            'applicability': {'season': 'act3autochess', 'sequence': 'V3_1', 'client_build': None},
            'coverage': {'scope': 'partial', 'covenant_ids': ['exampleShip']},
            'sources': []}
        for source_id, kind, filename in [('wiki', 'wiki_html', 'wiki.html'),
                                           ('activity', 'activity_json', 'activity.json')]:
            self.bundle['sources'].append({
                'source_id': source_id, 'kind': kind, 'path': filename,
                'url': f'https://example.invalid/{filename}',
                'acquired_at': '2026-11-16T12:00:00Z',
                'sha256': hashlib.sha256((self.root / filename).read_bytes()).hexdigest(),
                'revision': None, 'attribution': 'Synthetic test author',
                'limitations': ['Synthetic material; not game coverage']})
        self.manifest = self.root / 'bundle.json'
        self.save_bundle()
        self.store = self.root / 'store'

    def save_bundle(self):
        self.manifest.write_text(json.dumps(self.bundle), encoding='utf-8')

    def cli(self, *args, success=True):
        command = [sys.executable, '-X', 'utf8', str(CLI), *map(str, args)]
        result = subprocess.run(command,
                                capture_output=True, text=True, encoding='utf-8')
        diagnostic = (f'command: {command!r}\nreturncode: {result.returncode}\n'
                      f'stdout:\n{result.stdout}\nstderr:\n{result.stderr}')
        self.assertEqual(result.returncode, 0 if success else 1, diagnostic)
        try:
            return json.loads(result.stdout)
        except json.JSONDecodeError:
            self.fail(f'CLI did not return valid JSON\n{diagnostic}')

    def build(self, snapshot='sqlite-one', success=True):
        return self.cli('sqlite-build', '--manifest', self.manifest, '--store', self.store,
                        '--snapshot-id', snapshot, success=success)

    def query(self, sql, snapshot='sqlite-one', success=True):
        return self.cli('sql', '--store', self.store, '--snapshot-id', snapshot,
                        '--query', sql, success=success)

    def test_partial_covenant_build_can_be_queried_and_joined_in_standard_sqlite(self):
        self.build()
        result = self.query('SELECT name, activation_count, effect_source_text, source_description FROM covenants')
        self.assertEqual(result['rows'], [['Example', 2, 'First +10%\nOnly when active.',
                                          'Condensed source description']])
        self.assertEqual(result['snapshot_id'], 'sqlite-one')
        self.assertEqual(result['coverage']['scope'], 'partial')
        self.assertIsNone(result['applicability']['client_build'])
        db = self.store / 'sqlite-one' / 'knowledge.sqlite3'
        with closing(sqlite3.connect(f'{db.as_uri()}?mode=ro', uri=True)) as connection:
            row = connection.execute('''SELECT c.name, s.attribution, s.sha256
                FROM covenants c JOIN covenant_sources p USING(covenant_id)
                JOIN sources s USING(source_id) WHERE s.kind='wiki_html' ''').fetchone()
            self.assertEqual(row, ('Example', 'Synthetic test author', self.bundle['sources'][0]['sha256']))
            condition = connection.execute('SELECT activation_condition, activation_template '
                                           'FROM covenant_conditions').fetchone()
            self.assertEqual(condition, ('BOARD', 'count_threshold_upward'))

    def test_sources_preserve_date_precision_without_inventing_acquisition_seconds(self):
        for source in self.bundle['sources']:
            source.update(acquired_at=None, acquired_date='2026-11-15',
                          acquisition_note='Only the research acquisition date is available')
        self.save_bundle()
        self.build()
        result = self.query('SELECT acquired_at, acquired_date, acquisition_note FROM sources')
        self.assertEqual(result['rows'], [[None, '2026-11-15',
            'Only the research acquisition date is available']] * 2)

    def test_queries_reject_mutation_and_leave_all_published_bytes_unchanged(self):
        self.build()
        directory = self.store / 'sqlite-one'
        before = {p.relative_to(directory): p.read_bytes() for p in directory.rglob('*') if p.is_file()}
        forbidden = [
            "UPDATE covenants SET name='Changed'", 'DROP TABLE covenants',
            'CREATE TEMP TABLE scratch(x)', "ATTACH DATABASE ':memory:' AS extra",
            'PRAGMA user_version=5', 'PRAGMA writable_schema=ON',
            'VACUUM', f"VACUUM INTO '{self.root.as_posix()}/copied.sqlite3'",
            "WITH c(x) AS (SELECT 1) DELETE FROM covenants WHERE covenant_id='exampleShip'",
            "SELECT load_extension('untrusted')", 'BEGIN',
            'SELECT 1; DELETE FROM covenants',
        ]
        for sql in forbidden:
            with self.subTest(sql=sql):
                self.assertEqual(self.query(sql, success=False)['code'], 'sql_rejected')
        after = {p.relative_to(directory): p.read_bytes() for p in directory.rglob('*') if p.is_file()}
        self.assertEqual(before, after)
        self.assertFalse((self.root / 'copied.sqlite3').exists())
        aggregate = self.query('WITH chosen AS (SELECT * FROM covenants WHERE activation_count=2) '
                               'SELECT COUNT(*), SUM(activation_count) FROM chosen')
        self.assertEqual(aggregate['rows'], [[1, 2]])

    def test_empty_missing_unsupported_and_invalid_sql_have_distinct_outcomes(self):
        self.build()
        empty = self.query("SELECT name FROM covenants WHERE name='Absent'")
        self.assertEqual((empty['status'], empty['rows']), ('ok', []))
        self.assertEqual(self.query('SELECT * FROM covenants', snapshot='absent', success=False)['code'],
                         'snapshot_missing')
        self.assertEqual(self.query('SELEC name FROM covenants', success=False)['code'], 'sql_rejected')
        path = self.store / 'sqlite-one' / 'manifest.json'
        manifest = json.loads(path.read_text(encoding='utf-8'))
        manifest['metadata']['sql_interface_version'] = 999
        path.write_text(json.dumps(manifest), encoding='utf-8')
        self.assertEqual(self.query('SELECT 1', success=False)['code'], 'interface_unsupported')

    def test_failed_builds_never_publish_or_overwrite_existing_snapshot(self):
        self.build()
        directory = self.store / 'sqlite-one'
        before = {p.relative_to(directory): p.read_bytes() for p in directory.rglob('*') if p.is_file()}
        self.assertIn('already exists', self.build(success=False)['message'])
        self.bundle['sources'][0]['sha256'] = '0' * 64
        self.save_bundle()
        self.assertIn('SHA256 mismatch', self.build('bad-hash', success=False)['message'])
        self.assertFalse((self.store / 'bad-hash').exists())
        self.bundle['sources'][0]['sha256'] = hashlib.sha256((self.root / 'wiki.html').read_bytes()).hexdigest()
        (self.root / 'wiki.html').write_text('<html>No required structure</html>', encoding='utf-8')
        self.bundle['sources'][0]['sha256'] = hashlib.sha256((self.root / 'wiki.html').read_bytes()).hexdigest()
        self.save_bundle()
        self.assertIn('heading', self.build('bad-structure', success=False)['message'])
        self.assertFalse((self.store / 'bad-structure').exists())
        self.assertEqual(before, {p.relative_to(directory): p.read_bytes()
                                  for p in directory.rglob('*') if p.is_file()})
        self.assertEqual(sorted(p.name for p in self.store.iterdir() if not p.name.startswith('.')), ['sqlite-one'])

    def test_valid_database_reads_without_evidence_and_corruption_is_not_empty(self):
        self.build()
        directory = self.store / 'sqlite-one'
        for path in (directory / 'evidence').iterdir():
            path.unlink()
        result = self.query('SELECT COUNT(*) FROM covenants')
        self.assertEqual(result['rows'], [[1]])
        self.assertFalse(result['evidence_available'])
        with (directory / 'knowledge.sqlite3').open('ab') as stream:
            stream.write(b'damage')
        self.assertEqual(self.query('SELECT * FROM covenants', success=False)['code'], 'snapshot_invalid')


if __name__ == '__main__':
    unittest.main()
