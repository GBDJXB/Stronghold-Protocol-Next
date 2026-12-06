"""Record reuse evidence at the approved CLI and public SQL seams."""
import json
import copy
import unittest

import test_knowledge_sqlite_operators as fixtures
import test_knowledge_sqlite_complete as complete_fixtures
import test_knowledge_sqlite_selection as selection_fixtures


class SQLiteKnowledgeComparison(unittest.TestCase):
    setUp = fixtures.OperatorKnowledgeCLI.setUp
    cli = fixtures.OperatorKnowledgeCLI.cli
    build = fixtures.OperatorKnowledgeCLI.build
    query = fixtures.OperatorKnowledgeCLI.query
    save_bundle = fixtures.OperatorKnowledgeCLI.save_bundle
    write_source = fixtures.OperatorKnowledgeCLI.write_source
    add_source = fixtures.OperatorKnowledgeCLI.add_source
    refresh_hashes = fixtures.OperatorKnowledgeCLI.refresh_hashes
    build_context = selection_fixtures.SQLiteKnowledgeSelection.build_context

    def compare(self, older='old', newer='new'):
        return self.cli('compare', '--store', self.store, '--from-snapshot-id', older,
                        '--to-snapshot-id', newer)

    def edit_manifest(self, identity, edit):
        path = self.store / identity / 'manifest.json'
        manifest = json.loads(path.read_text('utf-8'))
        edit(manifest)
        path.write_text(json.dumps(manifest), encoding='utf-8')

    def test_unknown_evidence_never_reports_same_or_guesses_cross_context(self):
        self.build('old')
        self.build('new')
        path = self.store / 'old' / 'manifest.json'
        original = path.read_bytes()
        mutations = [
            lambda m: m.pop('record_digests'),
            lambda m: m['record_digests'].update(schema='public-relational-records-v1'),
            lambda m: m['record_digests'].update(tables=[]),
            lambda m: m['record_digests']['entities'].update(form=[]),
            lambda m: m['record_digests']['entities']['form'].update(ordinary='not-a-hash'),
            lambda m: m['metadata'].update(season='another-season'),
            lambda m: m['metadata'].update(sql_interface_version=999),
            lambda m: m['metadata'].update(snapshot_id='somebody-else'),
        ]
        for edit in mutations:
            path.write_bytes(original)
            self.edit_manifest('old', edit)
            result = self.compare()
            self.assertEqual(result['comparison_status'], 'unknown')
            self.assertTrue(result['unknown_reasons'])
            self.assertNotIn('same', str(result['entities']))
            self.assertNotIn('same', str(result['relations']))
        path.unlink()
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'unknown')
        self.assertTrue(result['unknown_reasons'])
        self.assertEqual(self.query('SELECT name FROM covenants', 'new')['rows'], [['Example']])

    def test_namespace_identity_mismatch_is_unknown_for_matching_id(self):
        self.build('old')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['charShopChessDatas']['ordinary'].update(charId='base-character', tmplId='char_example')
        self.write_source('activity', data)
        self.add_source('patches', 'char_patch_json', {'patchChars': {'char_example': {'name': 'Operator'}}})
        self.refresh_hashes()
        self.build('new')
        result = self.compare()
        self.assertEqual(result['entities']['operator']['char_example'], 'unknown')
        self.assertEqual(result['entities']['form']['ordinary'], 'unknown')
        self.assertEqual(result['entities']['form']['elite'], 'unknown')
        self.assertEqual(result['relations']['form_memberships']['["ordinary","exampleShip"]'], 'unknown')
        self.assertTrue(result['unknown_reasons'])

    def test_identically_malformed_identity_proof_is_unknown_instead_of_same(self):
        self.build('old')
        self.build('new')
        for identity in ('old', 'new'):
            self.edit_manifest(identity, lambda m: m['record_digests']['identities']['entities']['form'].update(
                ordinary={'junk': None}))
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'unknown')
        self.assertTrue(result['unknown_reasons'])
        self.assertNotIn('same', str(result['entities']))

    def test_member_form_and_operator_follow_changed_covenant_resource(self):
        complete_fixtures.CompleteKnowledgeCLI.setUp(self)
        self.build('old')
        path = self.root / 'wiki.html'
        path.write_text(path.read_text('utf-8').replace('/icon.png', '/revised-icon.png'), encoding='utf-8')
        self.refresh_hashes()
        self.build('new')
        result = self.compare()
        self.assertEqual(result['entities']['covenant']['exampleShip'], 'changed')
        self.assertEqual(result['entities']['form'], {'ordinary': 'changed', 'elite': 'changed'})
        self.assertEqual(result['entities']['operator']['char_example'], 'changed')
        self.assertEqual(result['relations']['resources']['["covenant:exampleShip"]'], 'changed')

    def test_other_members_portrait_does_not_change_unrelated_form_or_operator(self):
        complete_fixtures.CompleteKnowledgeCLI.setUp(self)
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['charShopChessDatas']['ordinary2'] = dict(season['charShopChessDatas']['ordinary'],
            chessId='ordinary2', charId='char_other')
        forms = season['charChessDataDict']
        forms['ordinary2'] = dict(forms['ordinary'], chessId='ordinary2', upgradeChessId='elite2')
        forms['elite2'] = dict(forms['elite'], chessId='elite2')
        season['bondInfoDict']['exampleShip']['chessIdList'] += ['ordinary2', 'elite2']
        self.write_source('activity', data)
        self.write_source('characters', {'char_example': {'name': 'Operator'}, 'char_other': {'name': 'Other'}})
        self.bundle['coverage']['operator_ids'].append('char_other')
        path = self.root / 'wiki.html'
        html = path.read_text('utf-8').replace('盟约所属干员', '盟约所属干员<a title="Other">Other</a>')
        html += '''<h2>干员数据库</h2><table class="wikitable mw-collapsible mw-collapsed"><tbody>
        <tr><th>预设/原型干员</th><th>盟约</th><th>特质</th></tr>
        <tr><td><a title="Other"><img id="charicon" src="https://example.invalid/other.png">Other</a></td>
        <td>Example</td><td><div style="position:absolute">持续叠加</div>Conditional +1
        <i class="mdi-arrow-right"></i>Conditional +2</td></tr></tbody></table>'''
        path.write_text(html, encoding='utf-8')
        self.refresh_hashes()
        self.build('old')
        path.write_text(html.replace('/other.png', '/other-revised.png'), encoding='utf-8')
        self.refresh_hashes()
        self.build('new')
        result = self.compare()
        self.assertEqual(result['entities']['operator'], {'char_example': 'same', 'char_other': 'changed'})
        self.assertEqual(result['entities']['form']['ordinary'], 'same')
        self.assertEqual(result['entities']['form']['elite'], 'same')

    def test_provenance_labels_and_locators_do_not_masquerade_as_rule_changes(self):
        complete_fixtures.CompleteKnowledgeCLI.setUp(self)
        self.build('old')
        self.bundle['sources'][0]['source_id'] = 'wiki-new-label'
        path = self.root / 'wiki.html'
        path.write_text('<table><tbody><tr><td>Unrelated table</td></tr></tbody></table>' +
                        path.read_text('utf-8'), encoding='utf-8')
        self.refresh_hashes()
        self.build('new')
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'comparable')
        for group in ('entities', 'relations'):
            for records in result[group].values():
                self.assertTrue(all(state == 'same' for state in records.values()), records)
        self.assertNotEqual(result['snapshots']['from']['sources'], result['snapshots']['to']['sources'])

    def test_text_conditions_traits_and_relationship_changes_are_local_record_evidence(self):
        self.build('old')
        before = (self.store / 'old' / 'knowledge.sqlite3').read_bytes()
        baseline = json.loads((self.root / 'activity.json').read_text('utf-8'))
        wiki = (self.root / 'wiki.html').read_text('utf-8')
        for change in ('text', 'conditions', 'trait', 'relationship'):
            with self.subTest(change=change):
                data = copy.deepcopy(baseline)
                season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
                html = wiki
                if change == 'text':
                    html = html.replace('First +10%', 'First +12%')
                elif change == 'conditions':
                    season['bondInfoDict']['exampleShip'].update(activeCondition='RESERVE', activeParamList=['3'])
                elif change == 'trait':
                    trait = season['garrisonDataDict']['trait_a']
                    trait.update(description='Conditional +3', garrisonDesc='Conditional +3')
                    trait['blackboard'][2]['value'] = 3
                else:
                    season['bondInfoDict']['exampleShip']['chessIdList'] = ['ordinary']
                    season['charChessDataDict']['elite']['bondIds'] = []
                (self.root / 'wiki.html').write_text(html, encoding='utf-8')
                self.write_source('activity', data)
                self.refresh_hashes()
                self.build(change)
                result = self.compare('old', change)
                self.assertEqual(result['entities']['covenant']['exampleShip'], 'changed')
                self.assertEqual(result['entities']['operator']['char_example'], 'changed')
                if change == 'text':
                    self.assertEqual(result['relations']['covenant_effect_clauses']['["exampleShip",0]'], 'changed')
                    self.assertEqual(result['relations']['effect_parameters']['["exampleShip",0,0]'], 'changed')
                    self.assertEqual(result['entities']['form'], {'ordinary': 'changed', 'elite': 'changed'})
                elif change == 'conditions':
                    self.assertEqual(result['relations']['covenant_conditions']['["exampleShip"]'], 'changed')
                    self.assertEqual(result['relations']['covenant_condition_parameters']['["exampleShip",0]'], 'changed')
                    self.assertEqual(result['entities']['form'], {'ordinary': 'changed', 'elite': 'changed'})
                elif change == 'trait':
                    self.assertEqual(result['relations']['traits']['["trait_a"]'], 'changed')
                    self.assertEqual(result['relations']['trait_parameters']['["trait_a",2]'], 'changed')
                    self.assertEqual(result['entities']['form'], {'ordinary': 'changed', 'elite': 'same'})
                else:
                    self.assertEqual(result['relations']['form_memberships']['["elite","exampleShip"]'], 'missing')
                    self.assertEqual(result['relations']['form_memberships']['["ordinary","exampleShip"]'], 'same')
                    self.assertEqual(result['entities']['form'], {'ordinary': 'same', 'elite': 'changed'})
        self.assertEqual((self.store / 'old' / 'knowledge.sqlite3').read_bytes(), before)

    def test_added_and_missing_traits_identify_dependencies_without_rebuilding_deleted_text(self):
        self.build('old')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['garrisonDataDict']['trait_c'] = season['garrisonDataDict'].pop('trait_a')
        season['charChessDataDict']['ordinary']['garrisonIds'] = ['trait_c']
        self.write_source('activity', data)
        self.refresh_hashes()
        self.build('new')
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        result = self.compare()
        self.assertEqual(result['relations']['traits'], {
            '["trait_a"]': 'missing', '["trait_b"]': 'same', '["trait_c"]': 'added'})
        self.assertEqual(result['relations']['form_traits']['["ordinary","trait_a"]'], 'missing')
        self.assertEqual(result['relations']['form_traits']['["ordinary","trait_c"]'], 'added')
        self.assertEqual(result['entities']['form'], {'ordinary': 'changed', 'elite': 'same'})
        self.assertNotIn('Conditional +1', json.dumps(result))

    def test_added_and_missing_entities_keep_unchanged_records_reusable(self):
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        bonds = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']
        path = self.root / 'wiki.html'
        original = path.read_text('utf-8')
        for snapshot, name, identifier in [('old', 'Removed', 'removedShip'), ('new', 'Added', 'addedShip')]:
            bonds.pop('removedShip', None)
            bonds[identifier] = dict(bonds['exampleShip'], name=name, bondId=identifier, chessIdList=[])
            path.write_text(original + f'''<table><tbody>
                <tr><td><b>{name}</b><div>激活所需人数 2</div></td></tr>
                <tr><td>Independent rule</td></tr><tr><td>盟约所属干员</td></tr>
                </tbody></table>''', encoding='utf-8')
            self.bundle['coverage']['covenant_ids'] = ['exampleShip', identifier]
            self.write_source('activity', data)
            self.refresh_hashes()
            self.build(snapshot)
        result = self.compare()
        self.assertEqual(result['entities']['covenant'], {
            'exampleShip': 'same', 'removedShip': 'missing', 'addedShip': 'added'})
        self.assertEqual(result['entities']['operator'], {'char_example': 'same'})

    def test_replacement_exposes_unknown_summary_without_hiding_successful_query(self):
        self.build('old')
        self.build('new')
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        self.edit_manifest('old', lambda m: m.pop('record_digests'))
        result = self.query('SELECT name FROM covenants', 'old')
        self.assertEqual((result['requested_snapshot_id'], result['actual_snapshot_id']), ('old', 'new'))
        self.assertEqual(result['rows'], [['Example']])
        self.assertEqual(result['comparison']['comparison_status'], 'unknown')
        self.assertTrue(result['comparison']['unknown_reasons'])
        (self.store / 'old' / 'manifest.json').unlink()
        comparison = self.compare()
        self.assertEqual(comparison['comparison_status'], 'unknown')
        unavailable = self.query('SELECT name FROM covenants', 'old', success=False)
        self.assertEqual(unavailable['availability'], 'unavailable')
        self.assertNotIn('rows', unavailable)

    def test_real_cross_season_builds_are_unknown_even_with_same_names_and_ids(self):
        self.build('old')
        self.build_context('new', 'another-season', 'V3_1')
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'unknown')
        self.assertEqual(result['entities'], {})
        self.assertTrue(result['unknown_reasons'])

    def test_identical_publications_have_record_evidence_without_reading_old_database(self):
        self.build('old')
        self.build('new')
        before = (self.store / 'new' / 'knowledge.sqlite3').read_bytes()
        (self.store / 'old' / 'knowledge.sqlite3').unlink()
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'comparable')
        self.assertEqual((result['from_snapshot_id'], result['to_snapshot_id']), ('old', 'new'))
        self.assertEqual(result['entities']['covenant']['exampleShip'], 'same')
        self.assertEqual(result['entities']['form'], {'ordinary': 'same', 'elite': 'same'})
        self.assertEqual(result['relations']['form_memberships']['["ordinary","exampleShip"]'], 'same')
        selected = self.cli('select', '--store', self.store, '--snapshot-id', 'old')
        self.assertEqual(selected['comparison'], result)
        empty = self.query('SELECT name FROM covenants WHERE 0', 'old')
        self.assertEqual(empty['rows'], [])
        self.assertEqual(empty['comparison']['comparison_status'], 'comparable')
        self.assertEqual((self.store / 'new' / 'knowledge.sqlite3').read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
