"""Latest SKI review: semantic conflicts, retained evidence and audit scope."""
from contextlib import closing
import copy
import hashlib
import json
import sqlite3
import unittest

import test_knowledge_sqlite_complete as complete
import test_knowledge_ski02_audit_gate as audit_fixture
import test_knowledge_sqlite_operators as operator_fixture
import validate_knowledge_sqlite_complete as auditor


class SKI03(unittest.TestCase):
    def setUp(self):
        self.f = complete.CompleteKnowledgeCLI()
        self.f.setUp()
        self.addCleanup(self.f.doCleanups)

    def effect(self, summary, visible):
        self.f.set_effect(summary, visible.replace('<','&lt;').replace('>','&gt;'))

    def manifest(self, name, change):
        path = self.f.store/name/'manifest.json'
        data = json.loads(path.read_text('utf-8'))
        change(data)
        path.write_text(json.dumps(data), encoding='utf-8')

    def compare(self):
        return self.f.cli('compare','--store',self.f.store,'--from-snapshot-id','old',
                          '--to-snapshot-id','new')

    def test_multiple_trigger_chain_retains_each_object_and_order(self):
        pairs = [
            ('地面干员或远程干员被击倒时且所有干员部署时技力+5',
             '远程干员被击倒时且所有干员部署时技力+5'),
            ('地面干员被击倒时且所有干员部署时使所有干员技力+5',
             '所有干员被击倒时且所有干员部署时使所有干员技力+5'),
            ('所有干员部署时且地面干员被击倒时技力+5',
             '地面干员被击倒时且所有干员部署时技力+5'),
            ('地面干员被击倒时且所有干员部署时技力+5',
             '地面干员被击倒时或所有干员部署时技力+5')]
        original=(self.f.root/'wiki.html').read_text('utf-8')
        for i,(summary,effect) in enumerate(pairs):
            with self.subTest(i=i):
                (self.f.root/'wiki.html').write_text(original,encoding='utf-8')
                self.effect(summary,effect)
                self.assertEqual(self.f.build('bad'+str(i),success=False)['code'],'build_rejected')
                self.assertFalse((self.f.store/('bad'+str(i))).exists())

    def test_damage_type_and_direction_are_not_interchangeable(self):
        original=(self.f.root/'wiki.html').read_text('utf-8')
        for i,(a,b) in enumerate([('额外造成20 %物理伤害','额外造成20%法术伤害'),
                                 ('造成的物理伤害提高20%','受到的物理伤害提高20%'),
                                 ('造成物理伤害时且受到法术伤害时技力+5',
                                  '造成法术伤害时且受到法术伤害时技力+5'),
                                 ('造成5000点物理伤害','受到5000点物理伤害'),
                                 ('造成 5000 点物理伤害','受到 5000 点物理伤害'),
                                 ('额外造成 20% 真实伤害','额外受到 20% 真实伤害')]):
            with self.subTest(i=i):
                (self.f.root/'wiki.html').write_text(original,encoding='utf-8')
                self.effect(a,b)
                self.assertEqual(self.f.build('bad'+str(i),success=False)['code'],'build_rejected')

    def test_received_damage_is_labelled_as_received_with_context(self):
        effect='地面干员受到 5000 点物理伤害'
        self.effect(effect,effect);self.f.build()
        rows=self.f.query("SELECT attribute,numeric_value,condition_source_text FROM effect_parameters")['rows']
        self.assertEqual(rows,[['physical_damage_taken',5000.0,effect]])

    def test_reflected_damage_is_not_misread_as_received_by_trigger(self):
        effect='受到伤害时反弹5000点物理伤害'
        self.effect(effect,effect);self.f.build()
        rows=self.f.query(
            "SELECT attribute,numeric_value,condition_source_text FROM effect_parameters")['rows']
        self.assertEqual(rows,[['physical_damage',5000.0,effect]])

    def test_partial_invalid_member_types_cannot_claim_rule_applicability(self):
        path=self.f.root/'activity.json'
        original=json.loads(path.read_text('utf-8'))
        self.f.bundle['coverage']['scope']='partial'
        for i,value in enumerate([None,{},False,'']):
            with self.subTest(value=value):
                data=copy.deepcopy(original)
                data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip'].update(
                    activeCondition='BOARD_ALL_CHESS',activeConditionTemplate='count_threshold_upward_golden',
                    chessIdList=value)
                self.f.write_source('activity',data);self.f.refresh_hashes()
                self.assertEqual(self.f.build('bad'+str(i),success=False)['code'],'build_rejected')

    def test_jointly_deleted_mandatory_rows_are_unknown_without_databases(self):
        for name in ('old','new'):
            self.f.build(name)
            def remove(m):
                m['record_digests']['relations']['covenant_conditions'].clear()
                m['record_digests']['identities']['relations']['covenant_conditions'].clear()
            self.manifest(name,remove)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'],'unknown')

    def test_jointly_deleted_operator_relations_are_unknown_without_databases(self):
        self.f = operator_fixture.OperatorKnowledgeCLI()
        self.f.setUp()
        self.addCleanup(self.f.doCleanups)
        baseline = {}
        for name in ('old', 'new'):
            self.f.build(name)
            directory = self.f.store / name
            baseline[name] = json.loads((directory / 'manifest.json').read_text('utf-8'))
            (directory / 'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'], 'comparable')

        for table, form in [('form_traits', None), ('form_traits', 'ordinary'),
                            ('operator_wiki_traits', None), ('operator_form_records', None)]:
            with self.subTest(table=table, form=form):
                for name, original in baseline.items():
                    manifest = copy.deepcopy(original)
                    summary = manifest['record_digests']
                    for group in (summary, summary['identities']):
                        relations = group['relations']
                        if form:
                            del relations[table]['["ordinary","trait_a"]']
                        elif table == 'operator_form_records':
                            group['entities']['form'].clear()
                            for related in ('operator_form_records', 'form_traits', 'form_memberships',
                                            'form_covenant_gains', 'gain_targets'):
                                relations[related].clear()
                        else:
                            relations[table].clear()
                    path = self.f.store / name / 'manifest.json'
                    path.write_text(json.dumps(manifest), encoding='utf-8')
                result = self.compare()
                self.assertEqual(result['comparison_status'], 'unknown')
                self.assertEqual(result['unknown_reasons'], [f'missing mandatory {table} records'])

    def test_jointly_missing_effect_clause_inventory_is_unknown(self):
        for name in ('old','new'):
            self.f.build(name)
            def remove(m):
                for group in (m['record_digests']['relations'],
                              m['record_digests']['identities']['relations']):
                    group['covenant_effect_clauses'].clear()
                    group['effect_parameters'].clear()
            self.manifest(name,remove)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'],'unknown')

    def test_effect_parameter_cannot_dangle_after_clause_removal(self):
        for name in ('old','new'):
            self.f.build(name)
            def remove(m):
                for group in (m['record_digests']['relations'],
                              m['record_digests']['identities']['relations']):
                    group['covenant_effect_clauses'].clear()
            self.manifest(name,remove)
            (self.f.store/name/'knowledge.sqlite3').unlink()
        self.assertEqual(self.compare()['comparison_status'],'unknown')

    def test_retained_manifest_without_database_cannot_exhaust_sequence(self):
        self.f.build('one');self.f.build('two');self.f.build('old')
        (self.f.store/'old'/'knowledge.sqlite3').unlink()
        self.manifest('old',lambda m:m.update(publication_order=2**63-2))
        self.f.build('new')
        data=json.loads((self.f.store/'new'/'manifest.json').read_text('utf-8'))
        self.assertEqual(data['publication_order'],4)

    def test_outlier_order_with_database_cannot_jump_existing_counter(self):
        self.f.build('old')
        self.manifest('old',lambda m:m.update(publication_order=2**63-2))
        self.f.build('new')
        data=json.loads((self.f.store/'new'/'manifest.json').read_text('utf-8'))
        self.assertEqual(data['publication_order'],2)

    def test_counter_rollback_recovers_published_order_after_database_removal(self):
        self.f.build('first');self.f.build('old')
        with closing(sqlite3.connect(self.f.store/'.publication.sqlite3')) as db:
            db.execute('UPDATE publication_sequence SET value=1');db.commit()
        (self.f.store/'old'/'knowledge.sqlite3').unlink()
        self.f.build('new')
        data=json.loads((self.f.store/'new'/'manifest.json').read_text('utf-8'))
        self.assertEqual(data['publication_order'],3)

    def test_publication_receipt_is_excluded_from_business_comparison(self):
        self.f.build('old');self.f.build('new')
        with closing(sqlite3.connect(self.f.store/'old'/'knowledge.sqlite3')) as old, \
                closing(sqlite3.connect(self.f.store/'new'/'knowledge.sqlite3')) as new:
            self.assertEqual(auditor.business(old),auditor.business(new))

    def test_missing_counter_with_only_detached_manifests_fails_closed(self):
        self.f.build('first');self.f.build('old')
        for name in ('first','old'):
            (self.f.store/name/'knowledge.sqlite3').unlink()
        (self.f.store/'.publication.sqlite3').unlink()
        result=self.f.build('new',success=False)
        self.assertEqual(result['code'],'build_rejected')
        self.assertFalse((self.f.store/'new').exists())

    def test_recovery_accepts_verified_contiguous_uncommitted_publication(self):
        self.f.build('one');self.f.build('two')
        with closing(sqlite3.connect(self.f.store/'.publication.sqlite3')) as db:
            db.execute('UPDATE publication_sequence SET value=1');db.commit()
        self.f.build('three')
        data=json.loads((self.f.store/'three'/'manifest.json').read_text('utf-8'))
        self.assertEqual(data['publication_order'],3)

    def test_historical_timestamp_metadata_remains_explicit_and_pinned(self):
        for i,fields in enumerate([{'acquisition_note':''},{'acquired_date':'20261117'}]):
            with self.subTest(fields=fields):
                name='legacy'+str(i);self.f.build(name)
                directory=self.f.store/name
                manifest=json.loads((directory/'manifest.json').read_text('utf-8'))
                source=manifest['sources'][0]
                source.update(acquired_at='2026-11-17T12:00:00Z',**fields)
                with closing(sqlite3.connect(directory/'knowledge.sqlite3')) as db:
                    db.execute('UPDATE sources SET acquired_at=?,acquired_date=?,acquisition_note=? WHERE source_id=?',
                               (source['acquired_at'],source.get('acquired_date'),source.get('acquisition_note'),source['source_id']))
                    db.commit()
                manifest['importer_content_version']='6'
                manifest['database_sha256']=hashlib.sha256((directory/'knowledge.sqlite3').read_bytes()).hexdigest()
                (directory/'manifest.json').write_text(json.dumps(manifest),encoding='utf-8')
                token={'format_version':1,'snapshot_id':name,'database_sha256':manifest['database_sha256'],
                       'season':'act3autochess','sequence':'V3_1','sql_interface_version':1}
                tokenpath=self.f.root/'token.json';tokenpath.write_text(json.dumps(token),encoding='utf-8')
                explicit=self.f.cli('select','--store',self.f.store,'--snapshot-id',name)
                self.assertEqual(explicit['actual_snapshot_id'],name)
                pinned=self.f.cli('select','--store',self.f.store,'--selection',tokenpath)
                self.assertEqual(pinned['actual_snapshot_id'],name)

    def test_roster_header_change_cannot_silently_build_complete(self):
        path=self.f.root/'wiki.html'
        path.write_text(path.read_text('utf-8').replace(
            '<th>预设/原型干员</th>','<th>说明</th>'),encoding='utf-8')
        self.f.refresh_hashes()
        result=self.f.build('bad-roster-header',success=False)
        self.assertEqual(result['code'],'build_rejected')
        self.assertFalse((self.f.store/'bad-roster-header').exists())

    def test_rule_only_changes_propagate_to_eligible_forms(self):
        html=self.f.root/'wiki.html'
        original=html.read_text('utf-8')
        data=json.loads((self.f.root/'activity.json').read_text('utf-8'))
        season=data['activity']['AUTOCHESS']['act3autochess']['V3_1']
        season['bondInfoDict']['special']=dict(bondId='special',name='Special',activeCount=2,
            activeCondition='BOARD_ALL_CHESS',activeConditionTemplate='count_threshold_upward_golden',
            activeParamList=['2'],desc='精锐干员攻击速度+50',chessIdList=[],iconId='special')
        self.f.bundle['coverage']['covenant_ids'].append('special')
        for name,value in [('old',50),('new',75)]:
            text='精锐干员攻击速度+'+str(value)
            season['bondInfoDict']['special']['desc']=text
            html.write_text(original+'<table><tbody><tr><td><img src="https://example.invalid/s.png"><b>Special</b>'
                '<div>激活所需人数 2</div></td></tr><tr><td>'+text+'</td></tr></tbody></table>',encoding='utf-8')
            self.f.write_source('activity',data);self.f.refresh_hashes();self.f.build(name)
        compared=self.compare()
        self.assertEqual(compared['entities']['form'],{'ordinary':'same','elite':'changed'})
        self.assertEqual(compared['entities']['operator']['char_example'],'changed')
        self.assertEqual(compared['entities']['covenant']['exampleShip'],'same')
        self.assertEqual(compared['entities']['covenant']['special'],'changed')

    def test_relation_key_spacing_is_canonical_and_alias_duplicates_are_rejected(self):
        self.f.build('old');self.f.build('new')
        def rekey(m):
            summary=m['record_digests']
            for group in (summary['relations'],summary['identities']['relations']):
                rows=group['effect_parameters']
                for key in list(rows):
                    rows[json.dumps(json.loads(key))]=rows.pop(key)
        self.manifest('new',rekey)
        compared=self.compare()
        self.assertEqual(compared['comparison_status'],'comparable')
        self.assertTrue(all(x=='same' for x in compared['relations']['effect_parameters'].values()))
        def alias(m):
            summary=m['record_digests']
            for group in (summary['relations'],summary['identities']['relations']):
                rows=group['effect_parameters'];key=next(iter(rows))
                rows[json.dumps(json.loads(key),separators=(',',':'))]=rows[key]
        self.manifest('new',alias)
        self.assertEqual(self.compare()['comparison_status'],'unknown')


class AuditRosterScope(unittest.TestCase):
    def test_explanatory_table_does_not_steal_roster_identity(self):
        f=audit_fixture.AuditSourceLinks();f.setUp();self.addCleanup(f.doCleanups)
        f.soup.append(__import__('bs4').BeautifulSoup('<table><tbody><tr><td><a title="One">One</a>'
            '</td><td>Example</td><td>Explanation</td></tr></tbody></table>','html.parser'))
        f.verify()

    def test_roster_header_requires_fixed_source_column_identity(self):
        f=audit_fixture.AuditSourceLinks();f.setUp();self.addCleanup(f.doCleanups)
        html=str(f.soup).replace('<th>预设/原型干员</th>','<th>说明</th>')
        f.soup=__import__('bs4').BeautifulSoup(html,'html.parser')
        with self.assertRaises(AssertionError):
            f.verify()


if __name__=='__main__':
    unittest.main()
