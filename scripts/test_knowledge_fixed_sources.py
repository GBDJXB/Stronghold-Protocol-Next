"""Public CLI checks against archived rows and independently transcribed facts."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import test_knowledge_sqlite


FIXTURES = Path(__file__).with_name('fixtures') / 'knowledge-fixed'


class FixedSourceKnowledgeCLI(unittest.TestCase):
    build = test_knowledge_sqlite.SQLiteKnowledgeCLI.build
    query = test_knowledge_sqlite.SQLiteKnowledgeCLI.query

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.store = self.root / 'store'
        self.manifest = self.root / 'bundle.json'
        self.expected = json.loads((FIXTURES / 'expected.json').read_text('utf-8'))
        bonds = json.loads((FIXTURES / 'activity-bonds.json').read_text('utf-8'))
        tables = []
        for key, bond in bonds.items():
            heading = ('<table><tbody><tr><td><b>' + bond['name'] + '</b>'
                       '<div>激活所需人数 ' + str(bond['activeCount']) + '</div></td></tr>')
            # Only the effect row is original source markup. The fixture's
            # partial scope intentionally does not assert an operator roster.
            tables.append(heading.encode('utf-8') + (FIXTURES / (key + '.effect.html')).read_bytes()
                          + '<tr><td>盟约所属干员</td></tr></tbody></table>'.encode('utf-8'))
        (self.root / 'wiki.html').write_bytes(b'<html>' + b''.join(tables) + b'</html>')
        activity = {'activity': {'AUTOCHESS': {'act3autochess': {'V3_1': {'bondInfoDict': bonds}}}}}
        (self.root / 'activity.json').write_text(json.dumps(activity, ensure_ascii=False), encoding='utf-8')
        provenance = json.loads((FIXTURES / 'provenance.json').read_text('utf-8'))
        sources = []
        for kind, filename, origin in zip(('wiki_html', 'activity_json'),
                                          ('wiki.html', 'activity.json'), provenance['sources']):
            sources.append(dict(source_id=kind, kind=kind, path=filename, url=origin['url'],
                                acquired_at=None, acquired_date='2026-11-17',
                                acquisition_note='Synthetic fixture envelope date only; original acquisition date and time are not asserted',
                                sha256=hashlib.sha256((self.root / filename).read_bytes()).hexdigest(),
                                revision=None, attribution='PRTS; Arknights game data by Hypergryph',
                                limitations=['Partial excerpts in a synthetic test envelope; upstream revision and original hashes in fixture provenance']))
        self.manifest.write_text(json.dumps(dict(format_version=1,
            applicability=dict(season='act3autochess', sequence='V3_1', client_build=None),
            coverage=dict(scope='partial', covenant_ids=list(bonds)), sources=sources),
            ensure_ascii=False), encoding='utf-8')
        self.build()

    def cli(self, *args, success=True):
        mutant = os.environ.get('KNOWLEDGE_FIXED_MUTANT')
        if not mutant or args[0] != 'sqlite-build':
            return test_knowledge_sqlite.SQLiteKnowledgeCLI.cli(self, *args, success=success)
        self.assertIn(mutant, ('hidden', 'parameters'))
        injection = ("from knowledge import text_with_breaks; c.visible_effect_text=text_with_breaks"
                     if mutant == 'hidden' else "c.explicit_parameters=lambda text: []")
        code = ("import sys; import knowledge; import knowledge_sqlite_content as c; "
                + injection + "; sys.exit(knowledge.main())")
        command = [sys.executable, '-B', '-X', 'utf8', '-c', code, *map(str, args)]
        result = subprocess.run(command, cwd=Path(__file__).parent,
                                capture_output=True, text=True, encoding='utf-8')
        diagnostic = f'{command!r}\nreturncode={result.returncode}\n{result.stdout}\n{result.stderr}'
        self.assertEqual(result.returncode, 0 if success else 1, diagnostic)
        try:
            return json.loads(result.stdout)
        except json.JSONDecodeError:
            self.fail(diagnostic)

    def test_visible_rules_match_manual_transcription(self):
        rows = self.query('SELECT covenant_id,effect_source_text FROM covenants')['rows']
        self.assertEqual(dict(rows), {key: item['effect_source_text'] for key, item in self.expected.items()})
        for key, expected in self.expected.items():
            with self.subTest(covenant=key):
                rows = self.query("SELECT source_text FROM covenant_effect_clauses WHERE covenant_id='"
                                  + key + "' ORDER BY clause_index")['rows']
                self.assertEqual([row[0] for row in rows], expected['effect_source_text'].splitlines())

    def test_labelled_parameters_and_conditions_match_manual_facts(self):
        for key, expected in self.expected.items():
            with self.subTest(covenant=key):
                rows = self.query("SELECT attribute,numeric_value,expression,unit,condition_source_text "
                    "FROM effect_parameters WHERE covenant_id='" + key + "' AND unit IN "
                    "('fund','skill_point','covenant_layer') ORDER BY clause_index,parameter_index")['rows']
                self.assertEqual(rows, [parameter + [expected['effect_source_text']]
                                        for parameter in expected['parameters']])

    def test_raw_evidence_preserves_original_rows_and_hidden_annotations(self):
        evidence = (self.store / 'sqlite-one' / 'evidence' / 'source-0000.html').read_bytes()
        for fragment in FIXTURES.glob('*.effect.html'):
            with self.subTest(fragment=fragment.name):
                self.assertIn(fragment.read_bytes(), evidence)
        self.assertIn('术语: 迟钝'.encode('utf-8'), evidence)
        self.assertIn('术语: 隐匿'.encode('utf-8'), evidence)

    def test_fixture_payloads_match_recorded_hashes(self):
        provenance = json.loads((FIXTURES / 'provenance.json').read_text('utf-8'))
        payloads = {path.name for path in FIXTURES.iterdir()
                    if path.is_file() and path.name not in {'README.md', 'provenance.json'}}
        self.assertEqual(set(provenance['files']), payloads)
        self.assertEqual(set(self.expected), set(json.loads((FIXTURES / 'activity-bonds.json').read_text('utf-8'))))
        for filename, expected_hash in provenance['files'].items():
            with self.subTest(filename=filename):
                self.assertEqual(hashlib.sha256((FIXTURES / filename).read_bytes()).hexdigest(), expected_hash)


if __name__ == '__main__':
    unittest.main()
