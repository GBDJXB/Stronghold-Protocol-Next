"""Operator relations through the offline CLI and public SQLite contract."""
import hashlib
import json
import sqlite3
import unittest
from contextlib import closing

import test_knowledge_sqlite as fixtures


class OperatorKnowledgeCLI(unittest.TestCase):
    roster_file = 'wiki.html'
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build
    query = fixtures.SQLiteKnowledgeCLI.query
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    def setUp(self):
        fixtures.SQLiteKnowledgeCLI.setUp(self)
        self.bundle['coverage']['operator_ids'] = ['char_example']
        path = self.root / 'wiki.html'
        html = path.read_text('utf-8').replace('盟约所属干员</td>', '盟约所属干员<a title="Operator">Operator</a></td>')
        html += '''<h2>干员数据库</h2><table class="wikitable mw-collapsible mw-collapsed"><tbody>
        <tr><th>预设/原型干员</th><th>盟约</th><th>特质</th></tr>
        <tr><td><a title="Operator">Operator</a></td><td>Example</td>
        <td><div style="position:absolute">持续叠加</div>Conditional +1
        <i class="mdi-arrow-right"></i>Conditional +2</td></tr></tbody></table>'''
        path.write_text(html, encoding='utf-8')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['bondInfoDict']['exampleShip']['chessIdList'] = ['ordinary', 'elite']
        season['charShopChessDatas'] = {'ordinary': {'chessId': 'ordinary', 'charId': 'char_example', 'tmplId': None}}
        season['charChessDataDict'] = {
            'ordinary': {'chessId': 'ordinary', 'isGolden': False, 'upgradeChessId': 'elite',
                         'bondIds': ['exampleShip'], 'garrisonIds': ['trait_a'], 'desc': 'Conditional +1'},
            'elite': {'chessId': 'elite', 'isGolden': True, 'upgradeChessId': None,
                      'bondIds': ['exampleShip'], 'garrisonIds': ['trait_b'], 'desc': 'Conditional +2'}}
        season['garrisonDataDict'] = {id: {'garrisonDesc': f'Conditional +{count}',
            'description': f'Conditional +{count}', 'eventType': 'IN_BATTLE', 'effectType': 'ADD_BOND',
            'blackboard': [{'key': 'bond_type', 'value': 0, 'valueStr': 'bond_by_id'},
                           {'key': 'bond_id', 'value': 0, 'valueStr': 'exampleShip'},
                           {'key': 'bond_add_count', 'value': count, 'valueStr': None}]}
            for id, count in [('trait_a', 1), ('trait_b', 2)]}
        self.write_source('activity', data)
        self.add_source('characters', 'character_json', {'char_example': {'name': 'Operator'}})
        self.refresh_hashes()

    def add_source(self, source_id, kind, value):
        self.bundle['sources'].append(dict(self.bundle['sources'][1], source_id=source_id, kind=kind,
                                           path=f'{source_id}.json'))
        self.write_source(source_id, value)

    def write_source(self, source_id, value):
        source = next(s for s in self.bundle['sources'] if s['source_id'] == source_id)
        (self.root / source['path']).write_text(json.dumps(value), encoding='utf-8')

    def refresh_hashes(self):
        for source in self.bundle['sources']:
            source['sha256'] = hashlib.sha256((self.root / source['path']).read_bytes()).hexdigest()
        self.save_bundle()

    def test_name_query_exposes_both_forms_with_memberships_traits_and_parameters(self):
        self.build()
        result = self.query('''SELECT f.name, f.form_state, c.name, t.description, p.source_value
            FROM operator_forms f JOIN form_memberships m USING(form_id)
            JOIN covenants c USING(covenant_id) JOIN form_traits ft USING(form_id)
            JOIN traits t USING(trait_id) JOIN trait_parameters p USING(trait_id)
            WHERE f.name='Operator' AND p.parameter_key='bond_add_count' ORDER BY f.form_state''')
        self.assertEqual(result['rows'], [['Operator', 'elite', 'Example', 'Conditional +2', 2.0],
                                          ['Operator', 'ordinary', 'Example', 'Conditional +1', 1.0]])
        with closing(sqlite3.connect(f"{(self.store / 'sqlite-one' / 'knowledge.sqlite3').as_uri()}?mode=ro", uri=True)) as db:
            self.assertEqual(db.execute('SELECT COUNT(DISTINCT operator_id), COUNT(*) FROM operator_forms').fetchone(), (1, 2))
        self.assertEqual(self.query("SELECT COUNT(*) FROM operator_forms WHERE name='Missing'")['rows'], [[0]])

    def test_wiki_trait_records_exclude_hidden_annotations(self):
        path = self.root / self.roster_file
        path.write_text(path.read_text('utf-8').replace(
            'Conditional +1', 'Conditional +1<span hidden>Hidden tip</span>'), encoding='utf-8')
        self.refresh_hashes()
        self.build()
        result = self.query('''SELECT type_source_text, source_text FROM operator_wiki_traits
            WHERE operator_id='char_example' ORDER BY segment_index''')
        self.assertEqual(result['rows'], [['持续叠加', 'Conditional +1'],
                                          ['持续叠加', 'Conditional +2']])

    def test_gains_keep_explicit_targets_conditions_and_unknown_numeric_semantics_separate(self):
        self.build()
        result = self.query("""SELECT f.form_state, g.target_rule, g.mapping_status, c.name,
            g.condition_source_text, p.semantic_status, p.unit FROM operator_forms f
            JOIN form_covenant_gains g USING(form_id) JOIN gain_targets gt USING(form_id,trait_id)
            JOIN covenants c USING(covenant_id) JOIN trait_parameters p USING(trait_id)
            WHERE p.parameter_key='bond_add_count' ORDER BY f.form_state""")
        self.assertEqual(result['rows'], [
            ['elite', 'bond_by_id', 'explicit_targets', 'Example', 'Conditional +2', 'unknown', None],
            ['ordinary', 'bond_by_id', 'explicit_targets', 'Example', 'Conditional +1', 'unknown', None]])
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        trait = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['garrisonDataDict']['trait_a']
        trait['blackboard'] = [{'key': 'bond_type', 'value': 0, 'valueStr': 'bond_self'}]
        self.write_source('activity', data)
        self.refresh_hashes()
        self.build('self-rule')
        self.assertEqual(self.query("SELECT target_rule, mapping_status FROM form_covenant_gains WHERE form_id='ordinary'",
                                    snapshot='self-rule')['rows'], [['bond_self', 'rule_target']])
        self.assertEqual(self.query("SELECT COUNT(*) FROM gain_targets WHERE form_id='ordinary'", snapshot='self-rule')['rows'], [[0]])

    def test_duplicate_raw_source_identity_is_rejected_without_damaging_publication(self):
        self.build()
        before = (self.store / 'sqlite-one' / 'knowledge.sqlite3').read_bytes()
        path = self.root / 'activity.json'
        raw = path.read_text('utf-8')
        path.write_text(raw.replace('"trait_a": {', '"trait_a": {}, "trait_a": {', 1), encoding='utf-8')
        self.refresh_hashes()
        result = self.build('duplicate', success=False)
        self.assertIn('duplicate JSON key', result['message'])
        self.assertFalse((self.store / 'duplicate').exists())
        self.assertEqual(before, (self.store / 'sqlite-one' / 'knowledge.sqlite3').read_bytes())

    def test_conflicting_elite_membership_is_rejected(self):
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['charChessDataDict']['elite']['bondIds'] = []
        self.write_source('activity', data)
        self.refresh_hashes()
        result = self.build('bad-elite', success=False)
        self.assertIn('membership conflict', result['message'])
        self.assertFalse((self.store / 'bad-elite').exists())

    def test_conflicting_explicit_upgrade_sources_are_rejected(self):
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['charShopChessDatas']['ordinary']['goldenChessId'] = 'other'
        self.write_source('activity', data)
        self.refresh_hashes()
        self.assertIn('upgrade identity conflict', self.build('bad-upgrade', success=False)['message'])

    def test_duplicate_forms_broken_identity_and_wiki_membership_conflict_do_not_publish(self):
        baseline = json.loads((self.root / 'activity.json').read_text('utf-8'))
        import copy
        for failure in ['duplicate', 'broken', 'wiki']:
            data = copy.deepcopy(baseline)
            season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
            if failure == 'duplicate':
                season['charShopChessDatas']['second'] = dict(season['charShopChessDatas']['ordinary'], chessId='second')
                season['charChessDataDict']['second'] = dict(season['charChessDataDict']['ordinary'], chessId='second')
            elif failure == 'broken':
                season['charChessDataDict']['ordinary']['upgradeChessId'] = 'missing'
            else:
                path = self.root / self.roster_file
                path.write_text(path.read_text('utf-8').replace('<td>Example</td>', '<td>Other</td>'), encoding='utf-8')
            self.write_source('activity', data)
            self.refresh_hashes()
            with self.subTest(failure=failure):
                self.assertEqual(self.build(f'bad-{failure}', success=False)['code'], 'build_rejected')
                self.assertFalse((self.store / f'bad-{failure}').exists())


if __name__ == '__main__':
    import unittest
    unittest.main()
