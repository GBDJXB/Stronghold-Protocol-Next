"""SKI04 review regressions at the public CLI and audit seams."""
import copy
import json
import unittest

import test_knowledge_sqlite_complete as complete


class SemanticRegressions(unittest.TestCase):
    def setUp(self):
        self.f = complete.CompleteKnowledgeCLI()
        self.f.setUp()
        self.addCleanup(self.f.doCleanups)

    def effect(self, summary, visible):
        self.f.set_effect(summary, visible.replace('<', '&lt;').replace('>', '&gt;'))

    def manifest(self, name, change):
        path = self.f.store/name/'manifest.json'
        data = json.loads(path.read_text('utf-8'))
        change(data)
        path.write_text(json.dumps(data), encoding='utf-8')

    def compare(self):
        return self.f.cli('compare', '--store', self.f.store, '--from-snapshot-id', 'old',
                          '--to-snapshot-id', 'new')

    def test_v4_and_v5_summary_semantics_are_not_compared_as_same(self):
        self.f.build('old')
        self.f.build('new')
        self.manifest(
            'new',
            lambda manifest: manifest['record_digests'].update(
                schema='public-relational-records-v4'),
        )
        self.assertEqual(self.compare()['comparison_status'], 'unknown')

    def test_parallel_trigger_objects_and_connectors_are_preserved(self):
        original = (self.f.root/'wiki.html').read_text('utf-8')
        cases = [
            ('地面干员或远程干员被击倒时且所有干员部署时技力+5',
             '远程干员被击倒时且所有干员部署时技力+5'),
            ('地面干员和远程干员被击倒时且所有干员部署时技力+5',
             '地面干员被击倒时且所有干员部署时技力+5'),
        ]
        for index, (summary, visible) in enumerate(cases):
            with self.subTest(index=index):
                (self.f.root/'wiki.html').write_text(original, encoding='utf-8')
                self.effect(summary, visible)
                result = self.f.build('semantic-object-'+str(index), success=False)
                self.assertEqual(result['code'], 'build_rejected')
                self.assertFalse((self.f.store/('semantic-object-'+str(index))).exists())

    def test_spaced_damage_values_and_effect_directions_are_compared(self):
        original = (self.f.root/'wiki.html').read_text('utf-8')
        cases = [
            ('额外造成20 %物理伤害', '额外造成20%法术伤害'),
            ('造成的物理伤害提高20%', '受到的物理伤害提高20%'),
            ('造成 20 % 真实伤害', '受到 20 % 真实伤害'),
            ('造成物理伤害时且所有干员部署时技力+5',
             '造成法术伤害时且所有干员部署时技力+5'),
        ]
        for index, (summary, visible) in enumerate(cases):
            with self.subTest(index=index):
                (self.f.root/'wiki.html').write_text(original, encoding='utf-8')
                self.effect(summary, visible)
                result = self.f.build('semantic-damage-'+str(index), success=False)
                self.assertEqual(result['code'], 'build_rejected')
                self.assertFalse((self.f.store/('semantic-damage-'+str(index))).exists())

    def test_trigger_damage_direction_does_not_override_effect_direction(self):
        effect = '受到伤害时反弹5000点物理伤害'
        self.effect(effect, effect)
        self.f.build()
        rows = self.f.query(
            'SELECT attribute,numeric_value,condition_source_text FROM effect_parameters')['rows']
        self.assertEqual(rows, [['physical_damage', 5000.0, effect]])

    def test_rule_only_change_does_not_pollute_enumerated_covenant(self):
        html = self.f.root/'wiki.html'
        original = html.read_text('utf-8')
        data = json.loads((self.f.root/'activity.json').read_text('utf-8'))
        season = data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['bondInfoDict']['special'] = dict(
            bondId='special', name='Special', activeCount=2,
            activeCondition='BOARD_ALL_CHESS',
            activeConditionTemplate='count_threshold_upward_golden',
            activeParamList=['2'], desc='精锐干员攻击速度+50', chessIdList=[], iconId='special')
        self.f.bundle['coverage']['covenant_ids'].append('special')
        for name, value in [('old', 50), ('new', 75)]:
            text = '精锐干员攻击速度+'+str(value)
            season['bondInfoDict']['special']['desc'] = text
            html.write_text(
                original+'<table><tbody><tr><td><img src="https://example.invalid/s.png">'
                '<b>Special</b><div>激活所需人数 2</div></td></tr><tr><td>'+text+
                '</td></tr></tbody></table>', encoding='utf-8')
            self.f.write_source('activity', data)
            self.f.refresh_hashes()
            self.f.build(name)
        result = self.compare()
        self.assertEqual(result['comparison_status'], 'comparable')
        self.assertEqual(result['entities']['covenant']['exampleShip'], 'same')
        self.assertEqual(result['relations']['form_memberships']['["ordinary","exampleShip"]'], 'same')
        self.assertEqual(result['relations']['form_memberships']['["elite","exampleShip"]'], 'same')
        self.assertEqual(result['entities']['form'], {'ordinary': 'same', 'elite': 'changed'})
        self.assertEqual(result['entities']['operator']['char_example'], 'changed')

    def test_dangling_effect_parameter_without_clause_is_unknown(self):
        for name in ('old', 'new'):
            self.f.build(name)
            def remove_clause(manifest):
                summary = manifest['record_digests']
                summary['relations']['covenant_effect_clauses'].clear()
                summary['identities']['relations']['covenant_effect_clauses'].clear()
            self.manifest(name, remove_clause)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'], 'unknown')

    def test_jointly_missing_effect_relations_are_unknown(self):
        for name in ('old', 'new'):
            self.f.build(name)
            def remove_all(manifest):
                summary = manifest['record_digests']
                for table in ('covenant_effect_clauses', 'effect_parameters'):
                    summary['relations'][table].clear()
                    summary['identities']['relations'][table].clear()
            self.manifest(name, remove_all)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'], 'unknown')

    def test_legitimately_empty_effect_parameters_remain_comparable(self):
        for name in ('old', 'new'):
            self.f.build(name)
            def remove_optional_rows(manifest):
                summary = manifest['record_digests']
                summary['relations']['effect_parameters'].clear()
                summary['identities']['relations']['effect_parameters'].clear()
            self.manifest(name, remove_optional_rows)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'], 'comparable')

    def test_complete_roster_requires_approved_header_inside_database_section(self):
        path = self.f.root/'wiki.html'
        original = path.read_text('utf-8')
        path.write_text(original.replace(
            '<th>预设/原型干员</th><th>盟约</th><th>特质</th>',
            '<th>说明</th><th>盟约</th><th>特质</th>'), encoding='utf-8')
        self.f.refresh_hashes()
        result = self.f.build('bad-roster', success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertIn('roster', result['message'])
        self.assertFalse((self.f.store/'bad-roster').exists())


class PublicationRegressions(unittest.TestCase):
    def setUp(self):
        self.f = complete.CompleteKnowledgeCLI()
        self.f.setUp()
        self.addCleanup(self.f.doCleanups)

    def manifest(self, name, change):
        path = self.f.store/name/'manifest.json'
        data = json.loads(path.read_text('utf-8'))
        change(data)
        path.write_text(json.dumps(data), encoding='utf-8')

    def test_missing_catalog_and_retained_orders_without_databases_fail_closed(self):
        self.f.build('first')
        self.f.build('old')
        detached = self.f.store/'.detached-test'
        detached.mkdir()
        for name in ('first', 'old'):
            (self.f.store/name/'knowledge.sqlite3').replace(detached/name)
        (self.f.store/'.publication.sqlite3').unlink()
        result = self.f.build('new', success=False)
        self.assertEqual(result['code'], 'build_rejected')
        self.assertIn('publication sequence unavailable', result['message'])
        self.assertFalse((self.f.store/'new').exists())

    def test_missing_catalog_recovers_from_unique_contiguous_valid_publications(self):
        self.f.build('first')
        self.f.build('second')
        (self.f.store/'.publication.sqlite3').unlink()
        self.f.build('third')
        manifest = json.loads((self.f.store/'third'/'manifest.json').read_text('utf-8'))
        self.assertEqual(manifest['publication_order'], 3)

    def test_database_backed_outlier_order_cannot_win_default_selection(self):
        self.f.build('old')
        self.f.build('new')
        self.manifest('old', lambda manifest: manifest.update(publication_order=50))
        selected = self.f.cli(
            'select', '--store', self.f.store, '--season', 'act3autochess', '--sequence', 'V3_1')
        self.assertEqual(selected['actual_snapshot_id'], 'new')

    def test_legacy_order_outlier_cannot_win_but_explicit_read_remains(self):
        import hashlib
        import sqlite3
        from contextlib import closing
        self.f.build('old'); self.f.build('new')
        path=self.f.store/'old'/'knowledge.sqlite3'
        with closing(sqlite3.connect(path)) as db:
            db.execute('DROP TABLE publication_receipt'); db.commit()
        self.manifest('old',lambda m:m.update(importer_content_version='7',publication_order=50,
                                             database_sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
        result=self.f.cli('select','--store',self.f.store,'--season','act3autochess','--sequence','V3_1')
        self.assertEqual(result['actual_snapshot_id'],'new')
        explicit=self.f.cli('select','--store',self.f.store,'--snapshot-id','old')
        self.assertEqual(explicit['actual_snapshot_id'],'old')
        (self.f.store/'.publication.sqlite3').unlink()
        result=self.f.cli('select','--store',self.f.store,'--season','act3autochess','--sequence','V3_1')
        self.assertEqual(result['actual_snapshot_id'],'new')


if __name__ == '__main__':
    unittest.main()
