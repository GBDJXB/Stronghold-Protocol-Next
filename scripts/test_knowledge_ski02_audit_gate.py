"""Independent provenance completeness and failure-safe acceptance reports."""
from contextlib import redirect_stdout, redirect_stderr
import io
import json
from pathlib import Path
import sqlite3
import tempfile
import unittest
from unittest.mock import patch

from bs4 import BeautifulSoup
import check_knowledge
import validate_knowledge_sqlite_complete as complete_audit


class AuditSourceLinks(unittest.TestCase):
    def setUp(self):
        self.db = sqlite3.connect(':memory:')
        self.addCleanup(self.db.close)
        self.db.execute('CREATE TABLE sources (source_id TEXT, kind TEXT)')
        self.db.executemany('INSERT INTO sources VALUES (?,?)', [
            ('wiki', 'wiki_html'), ('activity', 'activity_json'),
            ('characters', 'character_json'), ('patches', 'char_patch_json')])
        self.season = {'bondInfoDict': {'bond': {'name': 'Example'}},
                       'charShopChessDatas': {
                           'normal': {'charId': 'char_one', 'tmplId': None},
                           'template': {'charId': 'base', 'tmplId': 'char_two'}}}
        self.ops = {'char_one': 'One', 'char_two': 'Two'}
        self.forms = {'normal': ('char_one', 'ordinary', ''),
                      'golden': ('char_one', 'elite', ''),
                      'template': ('char_two', 'ordinary', ''),
                      'golden_template': ('char_two', 'elite', '')}
        self.traits = {'trait': {}}
        self.soup = BeautifulSoup('''<table><tbody>
          <tr><td><b>Example</b></td></tr><tr><td>Effect</td></tr></tbody></table>
          <h2>干员数据库</h2><table class="wikitable mw-collapsible mw-collapsed"><tbody><tr><th>预设/原型干员</th><th>盟约</th><th>特质</th></tr>
          <tr><td><a title="One">One</a></td><td>Example</td><td>Trait</td></tr>
          <tr><td><a title="Two">Two</a></td><td>Example</td><td>Trait</td></tr>
          </tbody></table>''', 'html.parser')
        prefix = 'activity.AUTOCHESS.act3autochess.V3_1'
        self.rows = {
            'covenant_sources': [
                ('bond', 'wiki', 'table[1]/tr[2]/td[1]', 'complete_effect_text'),
                ('bond', 'activity', prefix+'.bondInfoDict.bond', 'identity_and_activation')],
            'operator_sources': [
                ('char_one', 'characters', 'char_one', 'identity_and_name'),
                ('char_one', 'wiki', 'table[2]/tr[2]', 'roster_and_trait_text'),
                ('char_two', 'patches', 'patchChars.char_two', 'identity_and_name'),
                ('char_two', 'wiki', 'table[2]/tr[3]', 'roster_and_trait_text')],
            'form_sources': [(key, 'activity', prefix+'.charChessDataDict.'+key,
                              'form_and_relations') for key in self.forms],
            'trait_sources': [('trait', 'activity', prefix+'.garrisonDataDict.trait',
                               'trait_and_parameters')],
        }
        for table, rows in self.rows.items():
            self.db.execute(f'CREATE TABLE {table} (entity_id TEXT, source_id TEXT, locator TEXT, role TEXT)')
            self.db.executemany(f'INSERT INTO {table} VALUES (?,?,?,?)', rows)
        self.db.commit()

    def verify(self):
        complete_audit.audit_source_links(self.db, self.season, self.soup,
                                         self.ops, self.forms, self.traits)

    def test_visible_trait_cell_excludes_hidden_annotations(self):
        cell = BeautifulSoup(
            '<td>Visible <span style="visibility: hidden !important"><b>hidden note</b></span>trait</td>',
            'html.parser').td
        self.assertEqual(complete_audit.visible_copy(cell).get_text(), 'Visible trait')
        self.assertEqual(cell.get_text(), 'Visible hidden notetrait')

    def test_source_derived_links_include_identity_names_and_template_forms(self):
        self.verify()

    def test_deleting_any_source_relation_is_detected(self):
        for table in self.rows:
            with self.subTest(table=table):
                self.db.execute('SAVEPOINT mutation')
                self.db.execute(f'DELETE FROM {table}')
                with self.assertRaisesRegex(AssertionError, table):
                    self.verify()
                self.db.execute('ROLLBACK TO mutation')
                self.db.execute('RELEASE mutation')

    def test_locator_role_source_and_extra_links_are_detected(self):
        mutations = [
            "UPDATE covenant_sources SET locator='wrong' WHERE source_id='wiki'",
            "UPDATE operator_sources SET role='wrong' WHERE source_id='wiki'",
            "UPDATE form_sources SET source_id='wiki'",
            "INSERT INTO trait_sources VALUES ('unknown','activity','wrong','trait_and_parameters')",
        ]
        for sql in mutations:
            with self.subTest(sql=sql):
                self.db.execute('SAVEPOINT mutation')
                self.db.execute(sql)
                with self.assertRaises(AssertionError):
                    self.verify()
                self.db.execute('ROLLBACK TO mutation')
                self.db.execute('RELEASE mutation')


class FailureSafeGate(unittest.TestCase):
    def test_scan_failures_replace_prior_success_report(self):
        for phase in ('before', 'after'):
            with self.subTest(phase=phase), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                report = root/'report.json'
                report.write_text('{"accepted": true, "stale": true}', encoding='utf-8')
                scans = ([FileNotFoundError('disappeared during first scan'), {}]
                         if phase == 'before' else [{}, FileNotFoundError('disappeared during final scan')])
                with patch.object(check_knowledge, 'ROOT', root), \
                        patch.object(check_knowledge, 'fingerprint', side_effect=scans), \
                        patch('sys.argv', ['check_knowledge.py', '--static-only', '--report', str(report)]), \
                        redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
                    status = check_knowledge.main()
                actual = json.loads(report.read_text('utf-8'))
                self.assertEqual(status, 1)
                self.assertFalse(actual['accepted'])
                self.assertFalse(actual['source_unchanged'])
                self.assertNotIn('stale', actual)
                self.assertIn('scan', actual['error'])


if __name__ == '__main__':
    unittest.main()
