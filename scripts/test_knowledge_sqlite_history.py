"""Immutable rebuild and independently retained publication manifest contracts."""
import hashlib
from contextlib import closing
import json
import subprocess
import sqlite3
import sys
import time
import unittest

import test_knowledge_sqlite as fixtures
import test_knowledge_sqlite_operators as operator_fixtures
import test_knowledge_sqlite_complete as complete_fixtures


class SQLiteKnowledgeHistory(unittest.TestCase):
    setUp = fixtures.SQLiteKnowledgeCLI.setUp
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build
    query = fixtures.SQLiteKnowledgeCLI.query
    def manifest_for(self, snapshot):
        return json.loads((self.store / snapshot / 'manifest.json').read_text(encoding='utf-8'))

    def test_windows_alias_ids_are_rejected_before_touching_existing_publications(self):
        self.build('release')
        before = {p.relative_to(self.store): p.read_bytes()
                  for p in self.store.rglob('*') if p.is_file()}
        for identity in ['release.', 'release..', 'release ', 'CON', 'con.txt', 'PrN.json',
                         'AUX', 'nul.any', 'COM1', 'com9.ext', 'LPT1', 'Lpt9.txt']:
            with self.subTest(identity=identity):
                result = self.build(identity, success=False)
                self.assertEqual(result['code'], 'build_rejected')
                self.assertIn('invalid snapshot_id', result['message'])
                after = {p.relative_to(self.store): p.read_bytes()
                         for p in self.store.rglob('*') if p.is_file()}
                self.assertEqual(after, before)
        self.assertEqual(self.query('SELECT 1', 'release')['rows'], [[1]])
        self.build('COM10.valid-v1')
        self.assertEqual(self.query('SELECT 1', 'COM10.valid-v1')['rows'], [[1]])

    def test_windows_alias_ids_are_rejected_by_reader_comparison_and_pinned_selection(self):
        self.build('release')
        self.assertIn('invalid snapshot_id', self.query('SELECT 1', 'release.', success=False)['message'])
        compared = self.cli('compare', '--store', self.store, '--from-snapshot-id', 'release.',
                            '--to-snapshot-id', 'release', success=False)
        self.assertIn('invalid comparison snapshot_id', compared['message'])
        selected = self.cli('select', '--store', self.store, '--snapshot-id', 'release')
        token = selected['selection']
        token['snapshot_id'] = 'release.'
        pinned = self.root / 'pinned.json'
        pinned.write_text(json.dumps(token), encoding='utf-8')
        result = self.cli('select', '--store', self.store, '--selection', pinned, success=False)
        self.assertIn('invalid pinned snapshot_id', result['message'])

    def test_contradictory_partial_coverage_is_rejected_before_publication_and_id_can_be_retried(self):
        self.bundle['coverage']['operators_complete'] = 1
        self.save_bundle()
        result = self.build('coverage-conflict', success=False)
        self.assertIn('coverage', result['message'])
        self.assertFalse((self.store / 'coverage-conflict').exists())
        self.bundle['coverage']['operators_complete'] = 0
        self.save_bundle()
        built = self.build('coverage-conflict')
        queried = self.query('SELECT 1', 'coverage-conflict')
        self.assertEqual(built['coverage']['operators_complete'], 0)
        self.assertEqual(built['coverage'], self.manifest_for('coverage-conflict')['coverage'])
        self.assertEqual(queried['coverage']['operators_complete'], 0)

    def test_default_discovery_skips_unrepresentable_retained_snapshot_identity(self):
        self.build('old')
        self.build('new')
        renamed = self.store / 'bad+name'
        (self.store / 'new').rename(renamed)
        manifest_path = renamed / 'manifest.json'
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        manifest['metadata']['snapshot_id'] = 'bad+name'
        manifest['metadata']['content_version'] = 'bad+name'
        manifest_path.write_text(json.dumps(manifest, sort_keys=True), encoding='utf-8')
        result = self.cli('select', '--store', self.store, '--season', 'act3autochess',
                          '--sequence', 'V3_1')
        self.assertEqual(result['actual_snapshot_id'], 'old')

    def test_complete_build_does_not_overwrite_a_contradictory_declared_flag(self):
        complete = complete_fixtures.CompleteKnowledgeCLI()
        complete.setUp()
        self.addCleanup(complete.doCleanups)
        complete.bundle['coverage']['members_complete'] = 0
        complete.save_bundle()
        result = complete.build('complete-conflict', success=False)
        self.assertIn('members_complete', result['message'])
        self.assertFalse((complete.store / 'complete-conflict').exists())
        del complete.bundle['coverage']['members_complete']
        complete.save_bundle()
        built = complete.build('complete-conflict')
        self.assertEqual(built['coverage']['members_complete'], 1)
        self.assertEqual(complete.query('SELECT 1', 'complete-conflict')['rows'], [[1]])

    def test_publication_order_and_business_digests_are_independent_of_snapshot_identity(self):
        self.build('older')
        self.build('identical')
        old, same = self.manifest_for('older'), self.manifest_for('identical')
        self.assertEqual((old['publication_order'], same['publication_order']), (1, 2))
        self.assertEqual(old['record_digests'], same['record_digests'])
        path = self.root / 'activity.json'
        data = json.loads(path.read_text(encoding='utf-8'))
        bond = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']
        bond['desc'] = 'Changed rule with unchanged name'
        path.write_text(json.dumps(data), encoding='utf-8')
        self.bundle['sources'][1]['sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.save_bundle()
        self.build('newer')
        new = self.manifest_for('newer')
        self.assertNotEqual(old['record_digests']['entities']['covenant'],
                            new['record_digests']['entities']['covenant'])
        self.assertEqual(self.query('SELECT source_description FROM covenants', 'older')['rows'],
                         [['Condensed source description']])
        self.assertEqual(self.query('SELECT source_description FROM covenants', 'newer')['rows'],
                         [['Changed rule with unchanged name']])
        (self.store / 'older' / 'knowledge.sqlite3').unlink()
        self.assertEqual(self.manifest_for('older'), old)

    def test_malformed_nonpublication_manifests_do_not_block_publish_or_change_history(self):
        self.build('one')
        previous_database = (self.store / 'one' / 'knowledge.sqlite3').read_bytes()
        previous_manifest = (self.store / 'one' / 'manifest.json').read_bytes()
        unfinished = self.store / 'unfinished'
        unfinished.mkdir()
        (unfinished / 'manifest.json').write_text('[]', encoding='utf-8')
        malformed = self.store / 'unsupported'
        malformed.mkdir()
        (malformed / 'manifest.json').write_text(
            json.dumps({'publication_order': {'nested': []}}), encoding='utf-8')

        self.build('two')

        self.assertEqual(self.manifest_for('one')['publication_order'], 1)
        self.assertEqual(self.manifest_for('two')['publication_order'], 2)
        self.assertEqual((self.store / 'one' / 'knowledge.sqlite3').read_bytes(), previous_database)
        self.assertEqual((self.store / 'one' / 'manifest.json').read_bytes(), previous_manifest)

    def test_missing_raw_evidence_warns_without_reparsing_sources_or_refusing_valid_database(self):
        self.build()
        wiki = next(source for source in self.manifest_for('sqlite-one')['sources']
                    if source['kind'] == 'wiki_html')
        (self.store / 'sqlite-one' / wiki['evidence_path']).unlink()
        result = self.query('SELECT COUNT(*) FROM covenants')
        self.assertEqual(result['rows'], [[1]])
        self.assertIn('evidence_unavailable', [warning['code'] for warning in result['warnings']])

    def test_concurrent_same_id_publishers_leave_one_complete_snapshot(self):
        self.build('old')
        command = [sys.executable, '-X', 'utf8', str(fixtures.CLI), 'sqlite-build',
                   '--manifest', str(self.manifest), '--store', str(self.store), '--snapshot-id', 'race']
        processes = [subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                      text=True, encoding='utf-8') for _ in range(2)]
        results = [process.communicate(timeout=30) for process in processes]
        self.assertEqual(sorted(process.returncode for process in processes), [0, 1], results)
        self.assertEqual(self.query('SELECT name FROM covenants', 'race')['rows'], [['Example']])
        self.assertEqual(self.query('SELECT name FROM covenants', 'old')['rows'], [['Example']])
        self.assertEqual(self.manifest_for('race')['publication_order'], 2)

    def test_real_process_termination_never_publishes_pending_content_and_retry_succeeds(self):
        self.build('old')
        path = self.root / 'wiki.html'
        original = path.read_bytes()
        path.write_bytes(original + b'<!--' + b' ' * (32 * 1024 * 1024) + b'-->')
        self.bundle['sources'][0]['sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()
        self.save_bundle()
        command = [sys.executable, '-X', 'utf8', str(fixtures.CLI), 'sqlite-build',
                   '--manifest', str(self.manifest), '--store', str(self.store), '--snapshot-id', 'interrupted']
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   text=True, encoding='utf-8')
        observed = False
        try:
            deadline = time.monotonic() + 15
            while process.poll() is None and time.monotonic() < deadline:
                if list(self.store.glob('.pending-sqlite-*')):
                    observed = True
                    process.terminate()
                    break
                time.sleep(0.001)
            output = process.communicate(timeout=30)
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
        self.assertTrue(observed, output)
        self.assertFalse((self.store / 'interrupted').exists())
        self.assertEqual(self.query('SELECT COUNT(*) FROM covenants', 'old')['rows'], [[1]])
        self.assertEqual(self.query('SELECT 1', 'interrupted', success=False)['code'], 'snapshot_missing')
        path.write_bytes(original)
        self.bundle['sources'][0]['sha256'] = hashlib.sha256(original).hexdigest()
        self.save_bundle()
        self.build('interrupted')
        self.assertEqual(self.manifest_for('interrupted')['publication_order'], 2)

    def test_rebuild_adds_and_removes_records_without_mixing_historical_content(self):
        path = self.root / 'wiki.html'
        original = path.read_text(encoding='utf-8')
        path.write_text(original + original.replace('Example', 'Removed'), encoding='utf-8')
        activity_path = self.root / 'activity.json'
        data = json.loads(activity_path.read_text(encoding='utf-8'))
        bonds = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']
        bonds['removedShip'] = dict(bonds['exampleShip'], bondId='removedShip', name='Removed')
        self.bundle['coverage']['covenant_ids'] = ['exampleShip', 'removedShip']
        for source, source_path in zip(self.bundle['sources'], [path, activity_path]):
            if source_path == activity_path:
                source_path.write_text(json.dumps(data), encoding='utf-8')
            source['sha256'] = hashlib.sha256(source_path.read_bytes()).hexdigest()
        self.save_bundle()
        self.build('old')
        path.write_text(original + original.replace('Example', 'Added'), encoding='utf-8')
        del bonds['removedShip']
        bonds['exampleShip']['desc'] = 'Modified existing rule'
        bonds['addedShip'] = dict(bonds['exampleShip'], bondId='addedShip', name='Added')
        activity_path.write_text(json.dumps(data), encoding='utf-8')
        self.bundle['coverage']['covenant_ids'] = ['exampleShip', 'addedShip']
        for source, source_path in zip(self.bundle['sources'], [path, activity_path]):
            source['sha256'] = hashlib.sha256(source_path.read_bytes()).hexdigest()
        self.save_bundle()
        self.build('new')
        self.assertEqual(self.query('SELECT name FROM covenants ORDER BY name', 'old')['rows'],
                         [['Example'], ['Removed']])
        self.assertEqual(self.query('SELECT name FROM covenants ORDER BY name', 'new')['rows'],
                         [['Added'], ['Example']])
        old, new = self.manifest_for('old')['record_digests'], self.manifest_for('new')['record_digests']
        self.assertEqual(set(old['entities']['covenant']), {'exampleShip', 'removedShip'})
        self.assertEqual(set(new['entities']['covenant']), {'exampleShip', 'addedShip'})
        self.assertNotEqual(old['entities']['covenant']['exampleShip'], new['entities']['covenant']['exampleShip'])

    def test_open_rejects_missing_public_schema_even_when_sqlite_integrity_is_ok(self):
        self.build()
        db = self.store / 'sqlite-one' / 'knowledge.sqlite3'
        with closing(sqlite3.connect(db)) as connection, connection:
            connection.execute('DROP TABLE covenant_conditions')
        manifest_path = self.store / 'sqlite-one' / 'manifest.json'
        manifest = self.manifest_for('sqlite-one')
        manifest['database_sha256'] = hashlib.sha256(db.read_bytes()).hexdigest()
        manifest_path.write_text(json.dumps(manifest), encoding='utf-8')
        self.assertEqual(self.query('SELECT 1', success=False)['code'], 'snapshot_invalid')


class SQLiteRelationshipHistory(unittest.TestCase):
    setUp = operator_fixtures.OperatorKnowledgeCLI.setUp
    cli = fixtures.SQLiteKnowledgeCLI.cli
    build = fixtures.SQLiteKnowledgeCLI.build
    query = fixtures.SQLiteKnowledgeCLI.query
    save_bundle = fixtures.SQLiteKnowledgeCLI.save_bundle
    add_source = operator_fixtures.OperatorKnowledgeCLI.add_source
    write_source = operator_fixtures.OperatorKnowledgeCLI.write_source
    refresh_hashes = operator_fixtures.OperatorKnowledgeCLI.refresh_hashes
    manifest_for = SQLiteKnowledgeHistory.manifest_for

    def test_case_distinct_source_ids_preserve_each_sources_bytes(self):
        self.bundle['sources'][1]['source_id'] = 'Game'
        self.bundle['sources'][2]['source_id'] = 'game'
        self.save_bundle()
        self.build('case-distinct')
        published = self.manifest_for('case-distinct')
        paths = [source['evidence_path'] for source in published['sources']]
        self.assertEqual(len(paths), len({path.casefold() for path in paths}))
        for source in published['sources']:
            actual = (self.store / 'case-distinct' / source['evidence_path']).read_bytes()
            self.assertEqual(hashlib.sha256(actual).hexdigest(), source['sha256'])
        self.assertTrue(self.query('SELECT 1', 'case-distinct')['evidence_available'])

    def test_trait_parameter_change_affects_owning_form_operator_and_target_covenant(self):
        self.build('before')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        trait = data['activity']['AUTOCHESS']['act3autochess']['V3_1']['garrisonDataDict']['trait_a']
        trait['blackboard'][2]['value'] = 3
        self.write_source('activity', data)
        self.refresh_hashes()
        self.build('after')
        before, after = [self.manifest_for(snapshot)['record_digests']['entities']
                         for snapshot in ('before', 'after')]
        for kind, identity in [('form', 'ordinary'), ('operator', 'char_example'),
                               ('covenant', 'exampleShip')]:
            with self.subTest(kind=kind):
                self.assertNotEqual(before[kind][identity], after[kind][identity])
        self.assertEqual(before['form']['elite'], after['form']['elite'])

    def test_covenant_activation_rule_change_affects_member_operator_and_forms(self):
        self.build('before')
        data = json.loads((self.root / 'activity.json').read_text('utf-8'))
        data['activity']['AUTOCHESS']['act3autochess']['V3_1']['bondInfoDict']['exampleShip']['activeCondition'] = 'RESERVE'
        self.write_source('activity', data)
        self.refresh_hashes()
        self.build('after')
        before, after = [self.manifest_for(snapshot)['record_digests']['entities']
                         for snapshot in ('before', 'after')]
        self.assertNotEqual(before['operator']['char_example'], after['operator']['char_example'])
        self.assertNotEqual(before['form']['ordinary'], after['form']['ordinary'])


if __name__ == '__main__':
    unittest.main()
